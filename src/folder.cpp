// Folder previews: fast directory listing, shell icons per type, and queries
// against Everything's own index over its IPC interface (recursive search,
// folder sizes).
#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <functional>
#include "util.h"
#include "content.h"
#include "folder.h"
#include "everything.h"

// ------------------------------------------------------------------ icons
static std::wstring IconFor(const std::wstring& key) {   // key: "/" = folder, "" = no extension, else ".ext"
    static thread_local std::map<std::wstring, std::wstring> cache;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    SHFILEINFOW sfi{};
    std::wstring probe = key == L"/" ? L"folder" : L"file" + key;
    DWORD attr = key == L"/" ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    std::wstring png;
    if (SHGetFileInfoW(probe.c_str(), attr, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES) && sfi.hIcon) {
        png = HIconToPng(sfi.hIcon);
        DestroyIcon(sfi.hIcon);
    }
    cache[key] = png;
    return png;
}

static std::wstring IconKey(const std::wstring& name, bool dir) {
    if (dir) return L"/";
    const wchar_t* e = PathFindExtensionW(name.c_str());
    std::wstring k = e ? e : L"";
    for (auto& c : k) c = towlower(c);
    return k;
}

static double FileTimeMs(const FILETIME& ft) {
    ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
    if (!u.QuadPart) return 0;
    return (double)((u.QuadPart - 116444736000000000ULL) / 10000ULL);
}

struct Entry { std::wstring name, dir; bool isDir; bool hidden; double size; double mtime; };

static std::wstring EntriesJson(const std::vector<Entry>& items) {
    std::wstring out = L"[";
    std::set<std::wstring> keys;
    for (size_t i = 0; i < items.size(); i++) {
        const Entry& e = items[i];
        if (i) out += L',';
        out += L'[';
        Json::escInto(out, e.name); out += L',';
        Json::escInto(out, e.dir);
        wchar_t b[96];
        swprintf(b, 96, L",%d,%.0f,%.0f,%d]", e.isDir ? 1 : 0, e.size, e.mtime, e.hidden ? 1 : 0);
        out += b;
    }
    return out + L"]";
}

static std::wstring IconsJson(const std::vector<Entry>& items) {
    std::set<std::wstring> keys;
    for (auto& e : items) { keys.insert(IconKey(e.name, e.isDir)); if (keys.size() > 300) break; }
    std::wstring out = L"{";
    bool first = true;
    for (auto& k : keys) {
        std::wstring png = IconFor(k);
        if (png.empty()) continue;
        if (!first) out += L',';
        first = false;
        Json::escInto(out, k); out += L':'; Json::escInto(out, png);
    }
    return out + L"}";
}

// ------------------------------------------------------------------ file system listing
std::wstring FolderListingJson(const std::wstring& path, const wchar_t* type) {
    std::vector<Entry> items;
    std::wstring pattern = path;
    if (!pattern.empty() && pattern.back() != L'\\') pattern += L'\\';
    pattern += L'*';
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    bool denied = f == INVALID_HANDLE_VALUE && GetLastError() == ERROR_ACCESS_DENIED;
    if (f != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            bool dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            double size = dir ? -1 : (double)(((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow);
            items.push_back({fd.cFileName, L"", dir, (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0,
                             size, FileTimeMs(fd.ftLastWriteTime)});
        } while (items.size() < 50000 && FindNextFileW(f, &fd));
        FindClose(f);
    }
    Json j;
    j.str(L"type", type).str(L"path", path).boolean(L"denied", denied).boolean(L"capped", items.size() >= 50000);
    j.raw(L"items", EntriesJson(items)).raw(L"icons", IconsJson(items));
    return j.done();
}

// ------------------------------------------------------------------ Everything IPC
// Protocol from the Everything SDK (everything_ipc.h).
#define EVERYTHING_IPC_WNDCLASS L"EVERYTHING_TASKBAR_NOTIFICATION"
#define EVERYTHING_IPC_COPYDATA_QUERY2W 18
#define EVERYTHING_REQUEST_NAME 0x1
#define EVERYTHING_REQUEST_PATH 0x2
#define EVERYTHING_REQUEST_SIZE 0x10
#define EVERYTHING_REQUEST_DATE_MODIFIED 0x40
#define EVERYTHING_IPC_FOLDER 0x1
#define EVERYTHING_IPC_DRIVE 0x2
#define EVERYTHING_SORT_NAME_ASCENDING 1

#pragma pack(push, 1)
struct IpcQuery2 { DWORD reply_hwnd, reply_copydata_message, search_flags, offset, max_results, request_flags, sort_type; };
struct IpcList2 { DWORD totitems, numitems, offset, request_flags, sort_type; };
struct IpcItem2 { DWORD flags, data_offset; };
#pragma pack(pop)

struct PendingQuery { std::wstring root; bool relative; std::function<void(std::wstring)> done; };
static std::map<DWORD, PendingQuery>& Pending() { static thread_local std::map<DWORD, PendingQuery> p; return p; }

static LRESULT CALLBACK ReplyProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COPYDATA) {
        auto* cds = (COPYDATASTRUCT*)l;
        auto it = Pending().find((DWORD)cds->dwData);
        if (it == Pending().end() || cds->cbData < sizeof(IpcList2)) return TRUE;
        PendingQuery q = std::move(it->second);
        Pending().erase(it);
        const uint8_t* base = (const uint8_t*)cds->lpData;
        const uint8_t* end = base + cds->cbData;
        auto* list = (const IpcList2*)base;
        auto* items = (const IpcItem2*)(base + sizeof(IpcList2));
        std::vector<Entry> out;
        out.reserve(list->numitems);
        std::wstring rootSlash = q.root;
        if (!rootSlash.empty() && rootSlash.back() != L'\\') rootSlash += L'\\';
        for (DWORD i = 0; i < list->numitems; i++) {
            if ((const uint8_t*)&items[i + 1] > end) break;
            const uint8_t* p = base + items[i].data_offset;
            auto readStr = [&](std::wstring& s) {
                if (p + 4 > end) return false;
                DWORD len = *(const DWORD*)p; p += 4;
                if (p + (len + 1) * 2 > end) return false;
                s.assign((const wchar_t*)p, len); p += (len + 1) * 2;
                return true;
            };
            Entry e{}; std::wstring dir;
            if (!readStr(e.name) || !readStr(dir) || p + 16 > end) break;
            e.size = (double)*(const int64_t*)p; p += 8;
            e.mtime = FileTimeMs(*(const FILETIME*)p); p += 8;
            e.isDir = (items[i].flags & (EVERYTHING_IPC_FOLDER | EVERYTHING_IPC_DRIVE)) != 0;
            if (e.size < 0 || e.size >= 9.2e18) e.size = -1;
            // Show paths relative to the previewed folder.
            if (q.relative) {
                std::wstring full = dir + L"\\";
                if (_wcsnicmp(full.c_str(), rootSlash.c_str(), rootSlash.size()) == 0) e.dir = full.substr(rootSlash.size());
                else e.dir = full;
                if (!e.dir.empty() && e.dir.back() == L'\\') e.dir.pop_back();
            }
            out.push_back(std::move(e));
        }
        Json j;
        j.num(L"total", list->totitems).raw(L"items", EntriesJson(out)).raw(L"icons", IconsJson(out));
        q.done(j.done());
        return TRUE;
    }
    return DefWindowProcW(h, m, w, l);
}

static HWND ReplyWindow() {
    static thread_local HWND h = nullptr;
    if (!h) {
        WNDCLASSW wc{}; wc.lpfnWndProc = ReplyProc; wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"EverythingPreviewIpcReply";
        RegisterClassW(&wc);
        h = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    }
    return h;
}

// The window that answers IPC queries. Each Everything instance has one (a named instance, such as
// the 1.5 alpha's "1.5a", appends its name to the class). Prefer the instance that hosts this
// preview, then the default unnamed one, then any other.
static HWND IpcWindow() {
    HWND plain = nullptr, named = nullptr;
    for (HWND h : EvFindWindows(EVERYTHING_IPC_WNDCLASS)) {
        DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
        if (pid == GetCurrentProcessId()) return h;
        wchar_t cls[128] = L""; GetClassNameW(h, cls, ARRAYSIZE(cls));
        HWND& slot = _wcsicmp(cls, EVERYTHING_IPC_WNDCLASS) == 0 ? plain : named;
        if (!slot) slot = h;
    }
    return plain ? plain : named;
}

bool EverythingAvailable() { return IpcWindow() != nullptr; }

// Runs an Everything search. `done` receives {"total":N,"items":[...],"icons":{...}} (possibly synchronously).
bool EverythingQuery(const std::wstring& search, const std::wstring& root, bool relative, DWORD maxResults,
                     std::function<void(std::wstring)> done) {
    HWND ev = IpcWindow();
    HWND reply = ReplyWindow();
    if (!ev || !reply) return false;
    static DWORD nextId = 0x45500000;
    DWORD id = ++nextId;
    Pending()[id] = {root, relative, std::move(done)};
    std::vector<uint8_t> buf(sizeof(IpcQuery2) + (search.size() + 1) * sizeof(wchar_t));
    auto* q = (IpcQuery2*)buf.data();
    q->reply_hwnd = (DWORD)(DWORD_PTR)reply;
    q->reply_copydata_message = id;
    q->search_flags = 0;
    q->offset = 0;
    q->max_results = maxResults;
    q->request_flags = EVERYTHING_REQUEST_NAME | EVERYTHING_REQUEST_PATH | EVERYTHING_REQUEST_SIZE | EVERYTHING_REQUEST_DATE_MODIFIED;
    q->sort_type = EVERYTHING_SORT_NAME_ASCENDING;
    memcpy(buf.data() + sizeof(IpcQuery2), search.c_str(), (search.size() + 1) * sizeof(wchar_t));
    COPYDATASTRUCT cds{EVERYTHING_IPC_COPYDATA_QUERY2W, (DWORD)buf.size(), buf.data()};
    DWORD_PTR res = 0;
    if (!SendMessageTimeoutW(ev, WM_COPYDATA, (WPARAM)reply, (LPARAM)&cds, SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, &res) || !res) {
        Pending().erase(id);
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ shell context menu
#include <shobjidl.h>
#include <shlobj.h>
IContextMenu3* g_activeMenu3 = nullptr;   // lets the owner window forward submenu messages

bool ShowShellContextMenu(HWND owner, const std::wstring& path) {
    IShellItem* si = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_IShellItem, (void**)&si))) return false;
    IContextMenu* cm = nullptr;
    HRESULT hr = si->BindToHandler(nullptr, BHID_SFUIObject, IID_IContextMenu, (void**)&cm);
    si->Release();
    if (FAILED(hr) || !cm) return false;
    HMENU menu = CreatePopupMenu();
    bool invoked = false;
    if (SUCCEEDED(cm->QueryContextMenu(menu, 0, 1, 0x7FFF, CMF_NORMAL | ((GetKeyState(VK_SHIFT) & 0x8000) ? CMF_EXTENDEDVERBS : 0)))) {
        cm->QueryInterface(IID_IContextMenu3, (void**)&g_activeMenu3);
        POINT pt; GetCursorPos(&pt);
        int cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, owner, nullptr);
        if (g_activeMenu3) { g_activeMenu3->Release(); g_activeMenu3 = nullptr; }
        if (cmd > 0) {
            CMINVOKECOMMANDINFOEX ici{};
            ici.cbSize = sizeof(ici);
            ici.fMask = CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE |
                        ((GetKeyState(VK_CONTROL) & 0x8000) ? CMIC_MASK_CONTROL_DOWN : 0) |
                        ((GetKeyState(VK_SHIFT) & 0x8000) ? CMIC_MASK_SHIFT_DOWN : 0);
            ici.hwnd = owner;
            ici.lpVerb = MAKEINTRESOURCEA(cmd - 1);
            ici.lpVerbW = MAKEINTRESOURCEW(cmd - 1);
            ici.nShow = SW_SHOWNORMAL;
            ici.ptInvoke = pt;
            invoked = SUCCEEDED(cm->InvokeCommand((CMINVOKECOMMANDINFO*)&ici));
        }
    }
    DestroyMenu(menu);
    cm->Release();
    return invoked;
}

void OpenPath(const std::wstring& path) {
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
