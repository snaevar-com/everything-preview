// Test host: loads EverythingPreview.dll directly (no registration), previews each
// file like Everything/Explorer would, and saves a screenshot per file.
// usage: testhost.exe <dll> <outdir> <width> <height> [dark|light] file...
#include <windows.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <string>
#include <cstdio>
#include "../src/filetypes.h"

static void Pump(DWORD ms) {
    DWORD end = GetTickCount() + ms;
    MSG m;
    while ((int)(end - GetTickCount()) > 0) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
}

static void Save(HWND hwnd, const std::wstring& file) {
    RECT rc; GetClientRect(hwnd, &rc);
    int w = rc.right, h = rc.bottom;
    HDC wdc = GetDC(hwnd), mdc = CreateCompatibleDC(wdc);
    HBITMAP bmp = CreateCompatibleBitmap(wdc, w, h);
    SelectObject(mdc, bmp);
    PrintWindow(hwnd, mdc, PW_CLIENTONLY | 2 /*PW_RENDERFULLCONTENT*/);
    IWICImagingFactory* f = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&f);
    IWICBitmap* wb = nullptr; f->CreateBitmapFromHBITMAP(bmp, nullptr, WICBitmapIgnoreAlpha, &wb);
    IWICStream* s = nullptr; f->CreateStream(&s); s->InitializeFromFilename(file.c_str(), GENERIC_WRITE);
    IWICBitmapEncoder* e = nullptr; f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e); e->Initialize(s, WICBitmapEncoderNoCache);
    IWICBitmapFrameEncode* fr = nullptr; e->CreateNewFrame(&fr, nullptr); fr->Initialize(nullptr);
    fr->WriteSource(wb, nullptr); fr->Commit(); e->Commit();
    fr->Release(); e->Release(); s->Release(); wb->Release(); f->Release();
    DeleteObject(bmp); DeleteDC(mdc); ReleaseDC(hwnd, wdc);
}

struct Visuals : IPreviewHandlerVisuals {};

int wmain(int argc, wchar_t** argv) {
    if (argc < 7) return 1;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HMODULE dll = LoadLibraryW(argv[1]);
    if (!dll) { wprintf(L"cannot load dll\n"); return 2; }
    auto get = (HRESULT(__stdcall*)(REFCLSID, REFIID, void**))GetProcAddress(dll, "DllGetClassObject");
    IClassFactory* cf = nullptr;
    if (FAILED(get(CLSID_EverythingPreview, IID_IClassFactory, (void**)&cf))) return 3;
    int W = _wtoi(argv[3]), H = _wtoi(argv[4]);
    bool dark = wcscmp(argv[5], L"dark") == 0;
    WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"TH";
    wc.hbrBackground = (HBRUSH)GetStockObject(GRAY_BRUSH);
    RegisterClassW(&wc);
    RECT r{0, 0, W, H}; AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND top = CreateWindowW(L"TH", L"Everything Preview test host", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40,
                             r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
    Pump(200);
    bool first = true;
    for (int i = 6; i < argc; i++) {
        DWORD t0 = GetTickCount();
        IPreviewHandler* ph = nullptr;
        if (GetEnvironmentVariableW(L"TH_LOCAL", nullptr, 0)) {
            HRESULT chr = CoCreateInstance(CLSID_EverythingPreview, nullptr, CLSCTX_LOCAL_SERVER, IID_IPreviewHandler, (void**)&ph);
            wprintf(L"CoCreateInstance(LOCAL_SERVER) hr=0x%08lx\n", (unsigned long)chr);
            if (FAILED(chr)) continue;
        } else cf->CreateInstance(nullptr, IID_IPreviewHandler, (void**)&ph);
        IInitializeWithFile* iwf = nullptr;
        HRESULT qhr = ph->QueryInterface(IID_IInitializeWithFile, (void**)&iwf);
        if (SUCCEEDED(qhr)) { iwf->Initialize(argv[i], STGM_READ); iwf->Release(); }
        else {
            IInitializeWithItem* iwi = nullptr; IShellItem* si = nullptr;
            ph->QueryInterface(IID_IInitializeWithItem, (void**)&iwi);
            SHCreateItemFromParsingName(argv[i], nullptr, IID_IShellItem, (void**)&si);
            HRESULT ihr = iwi && si ? iwi->Initialize(si, STGM_READ) : E_FAIL;
            wprintf(L"  file-init qi=0x%08lx, item-init=0x%08lx\n", (unsigned long)qhr, (unsigned long)ihr);
            if (si) si->Release(); if (iwi) iwi->Release();
        }
        IPreviewHandlerVisuals* vis = nullptr;
        if (SUCCEEDED(ph->QueryInterface(IID_IPreviewHandlerVisuals, (void**)&vis))) {
            vis->SetBackgroundColor(dark ? RGB(32, 32, 32) : RGB(255, 255, 255)); vis->Release();
        }
        RECT rc{0, 0, W, H};
        ph->SetWindow(top, &rc);
        HRESULT hr = ph->DoPreview();
        DWORD t1 = GetTickCount();
        Pump(first ? 3500 : 1200);
        first = false;
        std::wstring name = PathFindFileNameW(argv[i]);
        Save(top, std::wstring(argv[2]) + L"\\" + name + L".png");
        wprintf(L"%-28s hr=0x%08lx  DoPreview=%lums\n", name.c_str(), (unsigned long)hr, t1 - t0);
        ph->Unload(); ph->Release();
        Pump(50);
    }
    DestroyWindow(top);
    return 0;
}
