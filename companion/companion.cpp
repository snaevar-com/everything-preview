// Everything Preview companion.
// Everything 1.4 only asks preview handlers about items that have a file extension, so it never
// previews folders (or extensionless files like Makefile). This tiny background process follows
// Everything's selection through its status bar (the installer sets the selected-item format to end
// with the full path, "$f") and docks the Everything Preview handler into Everything's preview pane
// whenever such an item is selected. The handler runs in-process here, so the pooled WebView keeps
// folder switching instant.
//
// It also keeps the installation healthy: other programs take our file types back (PowerToys does
// on every update) or delete our startup entry, so every few minutes it puts both back, and it
// logs why it stops so a missing companion can be explained (see src/selfheal.h).
#include <windows.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <string>
#include <map>
#include "../src/filetypes.h"
#include "../src/everything.h"
#include "../src/selfheal.h"

static const wchar_t* kWndClass = L"EverythingPreviewCompanion";
static IClassFactory* g_factory = nullptr;

struct Overlay {
    IPreviewHandler* ph = nullptr;
    HWND host = nullptr;
    std::wstring path, lastText;
    RECT rc{};
    void Close() {
        if (ph) { ph->Unload(); ph->Release(); ph = nullptr; }
        host = nullptr; path.clear();
    }
};
static std::map<HWND, Overlay> g_overlays;   // per Everything window

static std::wstring ExtractPath(const std::wstring& text) {
    size_t pos = text.rfind(L" | ");
    std::wstring s = pos == std::wstring::npos ? text : text.substr(pos + 3);
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t')) s.pop_back();
    while (!s.empty() && s.front() == L' ') s.erase(0, 1);
    bool drive = s.size() >= 3 && iswalpha(s[0]) && s[1] == L':' && s[2] == L'\\';
    bool unc = s.size() >= 3 && s[0] == L'\\' && s[1] == L'\\';
    if (s.size() == 2 && iswalpha(s[0]) && s[1] == L':') { s += L'\\'; drive = true; }   // "C:" = a drive
    return drive || unc ? s : L"";
}

// Folders, drives and extensionless files: the things Everything never asks preview handlers about.
static bool WantOverlay(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD a = GetFileAttributesW(path.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return false;
    if (a & FILE_ATTRIBUTE_DIRECTORY) return true;
    const wchar_t* ext = PathFindExtensionW(path.c_str());
    return !ext || !*ext;
}

static COLORREF HostBackground(HWND everything) {
    // Sample Everything's result list background so light/dark matches the window.
    HWND list = FindWindowExW(everything, nullptr, L"SysListView32", nullptr);
    if (!list) return GetSysColor(COLOR_WINDOW);
    RECT r; GetClientRect(list, &r);
    HDC dc = GetDC(list);
    COLORREF c = GetPixel(dc, r.right - 4, r.bottom - 4);
    ReleaseDC(list, dc);
    return c == CLR_INVALID ? GetSysColor(COLOR_WINDOW) : c;
}

static void Open(Overlay& o, HWND everything, HWND pane, const std::wstring& path) {
    o.Close();
    IPreviewHandler* ph = nullptr;
    if (!g_factory || FAILED(g_factory->CreateInstance(nullptr, IID_IPreviewHandler, (void**)&ph))) return;
    IInitializeWithFile* iwf = nullptr;
    if (FAILED(ph->QueryInterface(IID_IInitializeWithFile, (void**)&iwf))) { ph->Release(); return; }
    iwf->Initialize(path.c_str(), STGM_READ);
    iwf->Release();
    IPreviewHandlerVisuals* vis = nullptr;
    if (SUCCEEDED(ph->QueryInterface(IID_IPreviewHandlerVisuals, (void**)&vis))) {
        vis->SetBackgroundColor(HostBackground(everything));
        vis->Release();
    }
    RECT rc; GetClientRect(pane, &rc);
    ph->SetWindow(pane, &rc);
    if (FAILED(ph->DoPreview())) { ph->Unload(); ph->Release(); return; }
    IOleWindow* ow = nullptr;
    if (SUCCEEDED(ph->QueryInterface(IID_IOleWindow, (void**)&ow))) { ow->GetWindow(&o.host); ow->Release(); }
    if (o.host) SetWindowPos(o.host, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    o.ph = ph; o.path = path; o.rc = rc;
}

static void Tick() {
    // Forget windows that are gone.
    for (auto it = g_overlays.begin(); it != g_overlays.end();) {
        if (!IsWindow(it->first)) { it->second.Close(); it = g_overlays.erase(it); } else ++it;
    }
    // Every Everything search window, of any version and instance (see src/everything.h).
    for (HWND w : EvFindWindows(L"EVERYTHING")) {
        Overlay& o = g_overlays[w];
        HWND pane = EvFindChild(w, L"EVERYTHING_PREVIEW");
        HWND sb = FindWindowExW(w, nullptr, L"msctls_statusbar32", nullptr);
        RECT rc{};
        if (pane) GetClientRect(pane, &rc);
        if (!pane || !sb || !IsWindowVisible(pane) || IsIconic(w) || rc.right < 40 || rc.bottom < 40) { o.Close(); o.lastText.clear(); continue; }

        wchar_t buf[2048] = L"";
        DWORD_PTR res = 0;
        if (!SendMessageTimeoutW(sb, WM_GETTEXT, ARRAYSIZE(buf), (LPARAM)buf, SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &res)) continue;
        std::wstring text = buf;
        if (text != o.lastText) {
            o.lastText = text;
            std::wstring path = ExtractPath(text);
            if (WantOverlay(path)) { if (path != o.path) Open(o, w, pane, path); }
            else o.Close();
        }
        if (o.ph) {
            if (memcmp(&rc, &o.rc, sizeof(rc)) != 0) { o.rc = rc; o.ph->SetRect(&rc); }
            // Everything may add its own child windows to the pane; stay on top of them.
            if (o.host && GetWindow(pane, GW_CHILD) != o.host)
                SetWindowPos(o.host, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }
}

// Re-apply what other software may have undone: our file type registrations and our startup entry.
static std::wstring g_dir;
static void Heal() {
    if (!EpSelfHealEnabled()) return;
    std::wstring first;
    int n = EpClaimFileTypes(&first);
    if (n) EpLog(L"selfheal: reclaimed " + std::to_wstring(n) + L" preview registration(s), e.g. " + first);
    if (EpEnsureRunEntry(g_dir)) EpLog(L"selfheal: restored the companion's startup entry");
}

static LONG WINAPI OnCrash(EXCEPTION_POINTERS* e) {
    EpLog(L"companion crashed, exception " + EpHex(e->ExceptionRecord->ExceptionCode));
    return EXCEPTION_CONTINUE_SEARCH;
}

enum { kTickTimer = 1, kHealTimer = 2 };
static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_TIMER: if (w == kHealTimer) Heal(); else Tick(); return 0;
    case WM_CLOSE: EpLog(L"companion asked to close"); DestroyWindow(h); return 0;
    case WM_ENDSESSION: if (w) EpLog(L"companion stopping: sign-out or shutdown"); return 0;
    case WM_DESTROY:
        for (auto& kv : g_overlays) kv.second.Close();
        g_overlays.clear();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, kEpCompanionMutex);
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    SetUnhandledExceptionFilter(OnCrash);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    wchar_t dir[MAX_PATH * 2]; GetModuleFileNameW(nullptr, dir, ARRAYSIZE(dir)); PathRemoveFileSpecW(dir);
    g_dir = dir;
    HMODULE dll = LoadLibraryW((g_dir + L"\\EverythingPreview.dll").c_str());
    if (!dll) { EpLog(L"companion exiting: cannot load EverythingPreview.dll, err=" + std::to_wstring(GetLastError())); return 1; }
    auto get = (HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**))GetProcAddress(dll, "DllGetClassObject");
    HRESULT hr = get ? get(CLSID_EverythingPreview, IID_IClassFactory, (void**)&g_factory) : E_NOINTERFACE;
    if (FAILED(hr)) { EpLog(L"companion exiting: the preview handler is unavailable, hr=" + EpHex((unsigned long)hr)); return 1; }
    EpLog(L"companion started");
    Heal();

    WNDCLASSW wc{}; wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = kWndClass;
    RegisterClassW(&wc);
    // A hidden top-level window (not message-only) so the installer can find and close us.
    HWND h = CreateWindowExW(WS_EX_TOOLWINDOW, kWndClass, L"Everything Preview Companion", WS_POPUP, 0, 0, 0, 0,
                             nullptr, nullptr, inst, nullptr);
    SetTimer(h, kTickTimer, 120, nullptr);
    SetTimer(h, kHealTimer, 5 * 60 * 1000, nullptr);   // other software can undo the registration at any time
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    EpLog(L"companion stopped");
    if (g_factory) g_factory->Release();
    CoUninitialize();
    ReleaseMutex(mutex);
    return 0;
}
