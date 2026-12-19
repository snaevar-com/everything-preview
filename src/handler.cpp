// Everything Preview - a Windows preview handler (IPreviewHandler) that renders
// files with a single, pooled WebView2 instance so previews after the first one
// are near-instant. Works in Everything's preview pane and in File Explorer.
#include <windows.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <string>
#include <functional>
#include <vector>
#include "WebView2.h"
#include "filetypes.h"
#include "util.h"
#include "content.h"
#include "fileserver.h"
#include "folder.h"
#include "selfheal.h"

static HINSTANCE g_hinst;
static LONG g_objects = 0, g_locks = 0;
static bool g_pinned = false;

// ------------------------------------------------------------------ COM callback helper
template <class I, class... A>
class Cb : public I {
public:
    Cb(const IID& iid, std::function<HRESULT(A...)> f) : iid_(iid), f_(std::move(f)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** p) override {
        if (r == IID_IUnknown || r == iid_) { *p = this; AddRef(); return S_OK; }
        *p = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref_); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = InterlockedDecrement(&ref_); if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE Invoke(A... a) override { return f_ ? f_(a...) : S_OK; }
private:
    virtual ~Cb() = default;
    LONG ref_ = 1; const IID& iid_; std::function<HRESULT(A...)> f_;
};
template <class I, class... A, class F> I* MakeCb(const IID& iid, F f) { return new Cb<I, A...>(iid, f); }

template <class T> void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

static std::wstring ModuleDir() {
    wchar_t p[MAX_PATH * 2]; GetModuleFileNameW(g_hinst, p, ARRAYSIZE(p));
    PathRemoveFileSpecW(p); return p;
}

static bool SystemDark() {
    DWORD v = 1, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return v == 0;
}

static std::wstring DataDir() { return EpDataDir(); }
// The handler's own diagnostics name every previewed file, so they are OFF by default.
// Turn them on with HKCU\\Software\\EverythingPreview, DWORD "Log" = 1 (or the environment variable
// EVERYTHING_PREVIEW_LOG=1), then restart the host. Self-healing and companion events (EpLog) hold
// no file paths and are always written.
static bool LogEnabled() {
    static int on = -1;
    if (on < 0) {
        DWORD v = 0, sz = sizeof(v);
        RegGetValueW(HKEY_CURRENT_USER, kEpAppKey, L"Log", RRF_RT_REG_DWORD, nullptr, &v, &sz);
        wchar_t e[8] = L"";
        bool env = GetEnvironmentVariableW(L"EVERYTHING_PREVIEW_LOG", e, 8) > 0 && e[0] != L'0';
        on = (v != 0 || env) ? 1 : 0;
    }
    return on == 1;
}
static void Log(const std::wstring& what) { if (LogEnabled()) EpLog(what); }
static void LogPreview(const std::wstring& path) { Log(L"DoPreview " + path); }
static std::wstring GuidStr(REFGUID g) { wchar_t b[64]; StringFromGUID2(g, b, 64); return b; }

static std::wstring DirOf(const std::wstring& path) {
    std::wstring dir = path; PathRemoveFileSpecW(&dir[0]); dir.resize(wcslen(dir.c_str()));
    return dir;
}
// The viewer streams the file from here; the file server resolves it against the file's folder.
static std::wstring FileUrl(const std::wstring& path) {
    static unsigned seq = 0;
    return L"https://file.preview/" + UrlEncodeUtf8(PathFindFileNameW(path.c_str())) + L"?v=" + std::to_wstring(++seq);
}

// ------------------------------------------------------------------ the pooled web view
class PreviewHandler;
static const wchar_t* kHostClass = L"EverythingPreviewHost";
static const wchar_t* kParkClass = L"EverythingPreviewPark";

class Pool {
public:
    static Pool* ForThisThread() {
        static thread_local Pool* p = nullptr;
        if (!p) p = new Pool();
        return p;
    }

    void Attach(PreviewHandler* owner, HWND host, std::wstring message, std::wstring dir, std::wstring path) {
        owner_ = owner; host_ = host;
        pendingMsg_ = std::move(message); pendingDir_ = std::move(dir); pendingPath_ = std::move(path);
        if (!controller_) { EnsureCreated(); return; }
        ShowInHost();
        if (ready_) Flush();
    }

    void Detach(PreviewHandler* owner) {
        if (owner_ != owner) return;
        owner_ = nullptr; host_ = nullptr;
        pendingMsg_.clear();
        if (controller_) {
            if (webview_ && ready_) webview_->PostWebMessageAsJson(L"{\"type\":\"clear\"}");
            controller_->put_IsVisible(FALSE);
            controller_->put_ParentWindow(park_);
        }
    }

    void Resize() {
        if (controller_ && host_) {
            RECT rc; GetClientRect(host_, &rc);
            controller_->put_Bounds(rc);
        }
    }

    void Focus() { if (controller_) controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); }
    bool Attached(PreviewHandler* o) const { return owner_ == o; }

private:
    Pool() {
        WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = g_hinst; wc.lpszClassName = kParkClass;
        RegisterClassW(&wc);
        park_ = CreateWindowExW(WS_EX_TOOLWINDOW, kParkClass, L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, g_hinst, nullptr);
        if (!g_pinned) {   // the pooled web view outlives handler objects; never unload
            HMODULE m; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                          (LPCWSTR)&g_hinst, &m);
            g_pinned = true;
        }
    }

    void Reset() {
        SafeRelease(webview_);
        if (controller_) { controller_->Close(); SafeRelease(controller_); }
        ready_ = false; creating_ = false;
    }

    void EnsureCreated() {
        if (creating_) return;
        creating_ = true;
        if (env_) { CreateController(); return; }
        std::wstring dir = ModuleDir();
        HMODULE loader = LoadLibraryW((dir + L"\\WebView2Loader.dll").c_str());
        using CreateFn = HRESULT(STDAPICALLTYPE*)(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions*,
                                                   ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
        auto create = loader ? (CreateFn)GetProcAddress(loader, "CreateCoreWebView2EnvironmentWithOptions") : nullptr;
        if (!create) { creating_ = false; ShowFatal(L"WebView2Loader.dll is missing. Please reinstall Everything Preview."); return; }
        std::wstring udf = DataDir() + L"\\WebView2";
        wchar_t devUdf[MAX_PATH];   // dev/test override: isolated browser profile
        if (GetEnvironmentVariableW(L"EVERYTHING_PREVIEW_UDF", devUdf, MAX_PATH)) udf = devUdf;
        auto* cb = MakeCb<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT, ICoreWebView2Environment*>(
            IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
            [this](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
                if (FAILED(hr) || !env) {
                    creating_ = false;
                    Log(L"WebView2 environment failed hr=" + EpHex((unsigned long)hr));
                    ShowFatal(L"Microsoft Edge WebView2 Runtime is not available.\nInstall it from https://go.microsoft.com/fwlink/p/?LinkId=2124703");
                    return S_OK;
                }
                env_ = env; env_->AddRef();
                CreateController();
                return S_OK;
            });
        HRESULT hr = create(nullptr, udf.c_str(), nullptr, cb);
        cb->Release();
        if (FAILED(hr)) {
            creating_ = false;
            Log(L"WebView2 environment could not be requested hr=" + EpHex((unsigned long)hr));
            ShowFatal(L"Microsoft Edge WebView2 Runtime is not available.");
        }
    }

    void CreateController() {
        auto* cb = MakeCb<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller*>(
            IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
            [this](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                creating_ = false;
                if (FAILED(hr) || !c) {
                    // Usually another process holds the shared browser profile with a different
                    // WebView2 version (after a runtime update). Dropping the environment makes
                    // the next preview start from scratch.
                    Log(L"WebView2 controller failed hr=" + EpHex((unsigned long)hr));
                    SafeRelease(env_);
                    ShowFatal(L"The preview could not start (WebView2 did not open).\n"
                              L"Select the file again. If this keeps happening, restart Everything or sign out and back in.");
                    return S_OK;
                }
                controller_ = c; controller_->AddRef();
                controller_->get_CoreWebView2(&webview_);
                Configure();
                ShowInHost();
                return S_OK;
            });
        env_->CreateCoreWebView2Controller(park_, cb);
        cb->Release();
    }

    void Configure() {
        ICoreWebView2Controller2* c2 = nullptr;
        if (SUCCEEDED(controller_->QueryInterface(IID_ICoreWebView2Controller2, (void**)&c2))) {
            bool dark = SystemDark();
            COREWEBVIEW2_COLOR bg = dark ? COREWEBVIEW2_COLOR{255, 0x1b, 0x1d, 0x21} : COREWEBVIEW2_COLOR{255, 255, 255, 255};
            c2->put_DefaultBackgroundColor(bg);
            c2->Release();
        }
        ICoreWebView2Settings* s = nullptr;
        if (SUCCEEDED(webview_->get_Settings(&s))) {
            s->put_IsStatusBarEnabled(FALSE);
            s->put_IsZoomControlEnabled(FALSE);
            s->put_IsBuiltInErrorPageEnabled(FALSE);
            s->put_AreDevToolsEnabled(GetEnvironmentVariableW(L"EVERYTHING_PREVIEW_DEVTOOLS", nullptr, 0) > 0);
            s->put_AreDefaultScriptDialogsEnabled(FALSE);
            ICoreWebView2Settings3* s3 = nullptr;
            if (SUCCEEDED(s->QueryInterface(IID_ICoreWebView2Settings3, (void**)&s3))) {
                s3->put_AreBrowserAcceleratorKeysEnabled(FALSE); s3->Release();
            }
            ICoreWebView2Settings5* s5 = nullptr;
            if (SUCCEEDED(s->QueryInterface(IID_ICoreWebView2Settings5, (void**)&s5))) {
                s5->put_IsPinchZoomEnabled(FALSE); s5->Release();
            }
            s->Release();
        }
        ICoreWebView2_3* w3 = nullptr;
        if (SUCCEEDED(webview_->QueryInterface(IID_ICoreWebView2_3, (void**)&w3))) {
            w3->SetVirtualHostNameToFolderMapping(L"app.preview", (ModuleDir() + L"\\viewer").c_str(),
                                                  COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
            w3->Release();
        }
        EventRegistrationToken tok;
        webview_->add_WebMessageReceived(
            MakeCb<ICoreWebView2WebMessageReceivedEventHandler, ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*>(
                IID_ICoreWebView2WebMessageReceivedEventHandler,
                [this](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                    LPWSTR msg = nullptr;
                    if (SUCCEEDED(a->TryGetWebMessageAsString(&msg)) && msg) {
                        std::wstring m = msg; CoTaskMemFree(msg);
                        if (m == L"ready") { ready_ = true; Flush(); }
                        else if (m.rfind(L"open:", 0) == 0) OpenExternal(m.substr(5));
                        else HandleCommand(m);
                    }
                    return S_OK;
                }), &tok);
        // Keep the viewer page in place: links open in the default browser.
        webview_->add_NavigationStarting(
            MakeCb<ICoreWebView2NavigationStartingEventHandler, ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*>(
                IID_ICoreWebView2NavigationStartingEventHandler,
                [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) -> HRESULT {
                    LPWSTR uri = nullptr; a->get_Uri(&uri);
                    std::wstring u = uri ? uri : L""; CoTaskMemFree(uri);
                    if (u.rfind(L"https://app.preview/", 0) != 0 && u.rfind(L"https://file.preview/", 0) != 0) {
                        a->put_Cancel(TRUE);
                        OpenExternal(u);
                    }
                    return S_OK;
                }), &tok);
        webview_->add_NewWindowRequested(
            MakeCb<ICoreWebView2NewWindowRequestedEventHandler, ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs*>(
                IID_ICoreWebView2NewWindowRequestedEventHandler,
                [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT {
                    LPWSTR uri = nullptr; a->get_Uri(&uri);
                    if (uri) { OpenExternal(uri); CoTaskMemFree(uri); }
                    a->put_Handled(TRUE);
                    return S_OK;
                }), &tok);
        webview_->add_ProcessFailed(
            MakeCb<ICoreWebView2ProcessFailedEventHandler, ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs*>(
                IID_ICoreWebView2ProcessFailedEventHandler,
                [this](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* a) -> HRESULT {
                    COREWEBVIEW2_PROCESS_FAILED_KIND k; a->get_ProcessFailedKind(&k);
                    if (k == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) {
                        Reset(); SafeRelease(env_);
                        if (host_) EnsureCreated();
                    } else if (k == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED ||
                               k == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_UNRESPONSIVE) {
                        ready_ = false;
                        if (webview_) webview_->Reload();
                    }
                    return S_OK;
                }), &tok);
        webview_->AddWebResourceRequestedFilter(L"https://file.preview/*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        webview_->add_WebResourceRequested(
            MakeCb<ICoreWebView2WebResourceRequestedEventHandler, ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs*>(
                IID_ICoreWebView2WebResourceRequestedEventHandler,
                [this](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* a) -> HRESULT {
                    if (env_) ServeFile(env_, a, currentDir_);
                    return S_OK;
                }), &tok);
        webview_->Navigate(L"https://app.preview/index.html");
    }

    static void OpenExternal(const std::wstring& u) {
        if (u.rfind(L"https://", 0) == 0 || u.rfind(L"http://", 0) == 0 || u.rfind(L"mailto:", 0) == 0)
            ShellExecuteW(nullptr, L"open", u.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    void ShowInHost() {
        if (!controller_ || !host_) return;
        controller_->put_ParentWindow(host_);
        Resize();
        controller_->put_IsVisible(TRUE);
    }

    void Flush() {
        if (!ready_ || !webview_ || pendingMsg_.empty()) return;
        ICoreWebView2_3* w3 = nullptr;
        if (SUCCEEDED(webview_->QueryInterface(IID_ICoreWebView2_3, (void**)&w3))) {
            w3->Release();
        }
        currentDir_ = pendingDir_;
        currentPath_ = pendingPath_;
        webview_->PostWebMessageAsJson(pendingMsg_.c_str());
        pendingMsg_.clear();
    }

    void Post(const std::wstring& json) { if (webview_ && ready_) webview_->PostWebMessageAsJson(json.c_str()); }

    // Commands from the viewer: "openfile", "openpath	<path>", "list	<path>",
    // "search	<id>	<root>	<query>", "sizes	<path>", "preview	<id>	<path>"
    void HandleCommand(const std::wstring& m) {
        std::vector<std::wstring> a;
        size_t s = 0;
        for (;;) { size_t t = m.find(L'\t', s); a.push_back(m.substr(s, t - s)); if (t == std::wstring::npos) break; s = t + 1; }
        const std::wstring& cmd = a[0];
        if (cmd == L"log" && a.size() > 1) Log(L"js " + a[1]);
        else if (cmd == L"openfile" && !currentPath_.empty()) OpenPath(currentPath_);
        else if (cmd == L"openpath" && a.size() > 1) OpenPath(a[1]);
        else if (cmd == L"preview" && a.size() > 2) {
            // A file clicked inside a folder preview: show it in place. The id lets the viewer
            // drop the reply if the host has selected something else in the meantime.
            const std::wstring& path = a[2];
            std::wstring msg = BuildPreviewMessage(path, FileUrl(path), L"");
            msg.insert(1, L"\"nested\":" + std::to_wstring(_wtoi(a[1].c_str())) + L",");
            currentDir_ = DirOf(path); currentPath_ = path;
            Post(msg);
        }
        else if (cmd == L"ctxmenu" && a.size() > 1 && host_) {
            if (ShowShellContextMenu(host_, a[1])) Post(L"{\"type\":\"refresh\"}");
        }
        else if (cmd == L"list" && a.size() > 1) Post(FolderListingJson(a[1], L"listing"));
        else if (cmd == L"search" && a.size() > 3) {
            std::wstring id = a[1], root = a[2], q = a[3];
            std::wstring rootSlash = root;
            if (!rootSlash.empty() && rootSlash.back() != L'\\') rootSlash += L'\\';
            bool ok = EverythingQuery(L"\"" + rootSlash + L"\" " + q, root, true, 2000, [this, id](std::wstring r) {
                r.insert(1, L"\"type\":\"results\",\"id\":" + id + L",");
                Post(r);
            });
            if (!ok) Post(L"{\"type\":\"results\",\"id\":" + id + L",\"error\":true}");
        } else if (cmd == L"sizes" && a.size() > 1) {
            std::wstring path = a[1];
            EverythingQuery(L"parent:\"" + path + L"\"", path, false, 50000, [this, path](std::wstring r) {
                std::wstring head = L"\"type\":\"sizes\",\"path\":";
                Json::escInto(head, path);
                r.insert(1, head + L",");
                Post(r);
            });
        }
    }

    void ShowFatal(const wchar_t* text) {
        if (host_) { SetPropW(host_, L"EPError", (HANDLE)text); InvalidateRect(host_, nullptr, TRUE); }
    }

    HWND park_ = nullptr, host_ = nullptr;
    PreviewHandler* owner_ = nullptr;
    ICoreWebView2Environment* env_ = nullptr;
    ICoreWebView2Controller* controller_ = nullptr;
    ICoreWebView2* webview_ = nullptr;
    bool ready_ = false, creating_ = false;
    std::wstring pendingMsg_, pendingDir_, currentDir_, pendingPath_, currentPath_;
};

// ------------------------------------------------------------------ the preview handler object
class PreviewHandler : public IPreviewHandler, public IInitializeWithFile, public IInitializeWithItem,
                       public IObjectWithSite, public IOleWindow, public IPreviewHandlerVisuals {
public:
    PreviewHandler() { InterlockedIncrement(&g_objects); }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** p) override {
        if (r == IID_IUnknown || r == IID_IPreviewHandler) *p = static_cast<IPreviewHandler*>(this);
        else if (r == IID_IInitializeWithFile) *p = static_cast<IInitializeWithFile*>(this);
        else if (r == IID_IInitializeWithItem) *p = static_cast<IInitializeWithItem*>(this);
        else if (r == IID_IObjectWithSite) *p = static_cast<IObjectWithSite*>(this);
        else if (r == IID_IOleWindow) *p = static_cast<IOleWindow*>(this);
        else if (r == IID_IPreviewHandlerVisuals) *p = static_cast<IPreviewHandlerVisuals*>(this);
        else { *p = nullptr; return E_NOINTERFACE; }
        AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref_); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = InterlockedDecrement(&ref_); if (!r) delete this; return r; }

    // IInitializeWithFile / IInitializeWithItem
    HRESULT STDMETHODCALLTYPE Initialize(LPCWSTR path, DWORD) override {
        if (!path) return E_INVALIDARG;
        Log(std::wstring(L"InitializeWithFile ") + path);
        path_ = path; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Initialize(IShellItem* item, DWORD) override {
        if (!item) return E_INVALIDARG;
        LPWSTR p = nullptr;
        HRESULT hr = item->GetDisplayName(SIGDN_FILESYSPATH, &p);
        Log(L"InitializeWithItem hr=" + std::to_wstring((long)hr) + L" " + (SUCCEEDED(hr) && p ? p : L""));
        if (FAILED(hr)) return hr;
        path_ = p; CoTaskMemFree(p); return S_OK;
    }

    // IPreviewHandler
    HRESULT STDMETHODCALLTYPE SetWindow(HWND parent, const RECT* rc) override {
        parent_ = parent; if (rc) rect_ = *rc;
        NoteParent();
        Log(L"SetWindow " + std::to_wstring(rect_.right - rect_.left) + L"x" + std::to_wstring(rect_.bottom - rect_.top));
        if (host_) {
            SetParent(host_, parent_);
            MoveWindow(host_, rect_.left, rect_.top, rect_.right - rect_.left, rect_.bottom - rect_.top, TRUE);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetRect(const RECT* rc) override {
        if (!rc) return E_INVALIDARG;
        rect_ = *rc;
        NoteParent();
        Log(L"SetRect " + std::to_wstring(rect_.right - rect_.left) + L"x" + std::to_wstring(rect_.bottom - rect_.top) + (host_ ? L"" : L" (no host yet)"));
        if (host_) MoveWindow(host_, rect_.left, rect_.top, rect_.right - rect_.left, rect_.bottom - rect_.top, TRUE);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DoPreview() override {
        if (path_.empty() || !parent_) { Log(L"DoPreview aborted: no path or window"); return E_FAIL; }
        if (!host_) {
            host_ = CreateWindowExW(0, kHostClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                                    rect_.left, rect_.top, rect_.right - rect_.left, rect_.bottom - rect_.top,
                                    parent_, nullptr, g_hinst, this);
            if (!host_) return HRESULT_FROM_WIN32(GetLastError());
            SetTimer(host_, kFollowTimer, 200, nullptr);
        }
        LogPreview(path_);
        EpEnsureCompanion(ModuleDir());   // self-heal: folders in Everything need the companion
        std::wstring msg = BuildPreviewMessage(path_, FileUrl(path_), Theme());
        Pool::ForThisThread()->Attach(this, host_, std::move(msg), DirOf(path_), path_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Unload() override {
        Pool::ForThisThread()->Detach(this);
        if (host_) { DestroyWindow(host_); host_ = nullptr; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetFocus() override { Pool::ForThisThread()->Focus(); return S_OK; }
    HRESULT STDMETHODCALLTYPE QueryFocus(HWND* h) override { if (!h) return E_INVALIDARG; *h = GetFocus(); return S_OK; }
    HRESULT STDMETHODCALLTYPE TranslateAccelerator(MSG* m) override {
        if (frame_) return frame_->TranslateAccelerator(m);
        return S_FALSE;
    }

    // IObjectWithSite
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* s) override {
        SafeRelease(site_); SafeRelease(frame_);
        site_ = s;
        if (site_) { site_->AddRef(); site_->QueryInterface(IID_IPreviewHandlerFrame, (void**)&frame_); }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetSite(REFIID r, void** p) override {
        if (!site_) { *p = nullptr; return E_FAIL; }
        return site_->QueryInterface(r, p);
    }

    // IOleWindow
    HRESULT STDMETHODCALLTYPE GetWindow(HWND* h) override { if (!h) return E_INVALIDARG; *h = host_ ? host_ : parent_; return S_OK; }
    HRESULT STDMETHODCALLTYPE ContextSensitiveHelp(BOOL) override { return E_NOTIMPL; }

    // IPreviewHandlerVisuals: the host tells us its colours; use them to pick light/dark.
    HRESULT STDMETHODCALLTYPE SetBackgroundColor(COLORREF c) override { bg_ = c; hasBg_ = true; return S_OK; }
    HRESULT STDMETHODCALLTYPE SetFont(const LOGFONTW*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTextColor(COLORREF) override { return S_OK; }

    // Some hosts resize their preview pane without calling SetRect (seen with Everything 1.4 when
    // its window is resized by another program). Watch the pane and keep the same margins inside it.
    static constexpr UINT_PTR kFollowTimer = 1;
    void FollowParent() {
        RECT now;
        if (!host_ || !parent_ || !haveParentRc_ || !GetClientRect(parent_, &now)) return;
        LONG dw = (now.right - now.left) - (parentRc_.right - parentRc_.left);
        LONG dh = (now.bottom - now.top) - (parentRc_.bottom - parentRc_.top);
        if (!dw && !dh) return;
        parentRc_ = now;
        rect_.right = (std::max)(rect_.left, rect_.right + dw);
        rect_.bottom = (std::max)(rect_.top, rect_.bottom + dh);
        Log(L"pane resized without SetRect, now " + std::to_wstring(rect_.right - rect_.left) + L"x" + std::to_wstring(rect_.bottom - rect_.top));
        MoveWindow(host_, rect_.left, rect_.top, rect_.right - rect_.left, rect_.bottom - rect_.top, TRUE);
    }
    void OnHostDestroyed() { Pool::ForThisThread()->Detach(this); host_ = nullptr; }
    bool HostDark() const { return Theme() == L"dark"; }

private:
    ~PreviewHandler() {
        if (host_) { Pool::ForThisThread()->Detach(this); DestroyWindow(host_); }
        SafeRelease(site_); SafeRelease(frame_);
        InterlockedDecrement(&g_objects);
    }
    void NoteParent() { haveParentRc_ = parent_ && GetClientRect(parent_, &parentRc_); }
    std::wstring Theme() const {
        if (hasBg_) {
            int lum = (GetRValue(bg_) * 299 + GetGValue(bg_) * 587 + GetBValue(bg_) * 114) / 1000;
            return lum < 128 ? L"dark" : L"light";
        }
        return SystemDark() ? L"dark" : L"light";
    }

    LONG ref_ = 1;
    std::wstring path_;
    HWND parent_ = nullptr, host_ = nullptr;
    RECT rect_{}, parentRc_{};
    bool haveParentRc_ = false;
    IUnknown* site_ = nullptr;
    IPreviewHandlerFrame* frame_ = nullptr;
    COLORREF bg_ = 0; bool hasBg_ = false;
};

static LRESULT CALLBACK HostProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* self = (PreviewHandler*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
    case WM_NCCREATE:
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
        break;
    case WM_SIZE:
        if (self && Pool::ForThisThread()->Attached(self)) Pool::ForThisThread()->Resize();
        return 0;
    case WM_TIMER:
        if (self && w == PreviewHandler::kFollowTimer) { self->FollowParent(); return 0; }
        break;
    case WM_INITMENUPOPUP: case WM_DRAWITEM: case WM_MEASUREITEM: case WM_MENUCHAR:
        if (g_activeMenu3) {   // "Open with", "Send to" and other owner-drawn shell submenus
            LRESULT r = 0;
            if (SUCCEEDED(g_activeMenu3->HandleMenuMsg2(m, w, l, &r))) return r;
        }
        break;
    case WM_MOUSEACTIVATE:
        // DefWindowProc would forward this to the host's preview pane, which may answer
        // MA_NOACTIVATEANDEAT (Everything does for its thumbnail mode) and swallow every click.
        return MA_ACTIVATE;
    case WM_ERASEBKGND: {
        RECT rc; GetClientRect(h, &rc);
        bool dark = self ? self->HostDark() : SystemDark();
        HBRUSH b = CreateSolidBrush(dark ? RGB(0x1b, 0x1d, 0x21) : RGB(255, 255, 255));
        FillRect((HDC)w, &rc, b); DeleteObject(b);
        if (auto err = (const wchar_t*)GetPropW(h, L"EPError")) {
            SetBkMode((HDC)w, TRANSPARENT);
            SetTextColor((HDC)w, dark ? RGB(220, 220, 220) : RGB(40, 40, 40));
            InflateRect(&rc, -24, -24);
            DrawTextW((HDC)w, err, -1, &rc, DT_CENTER | DT_WORDBREAK);
        }
        return 1;
    }
    case WM_DESTROY:
        // Runs before child windows are destroyed: rescue the pooled web view.
        if (self) self->OnHostDestroyed();
        RemovePropW(h, L"EPError");
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

// ------------------------------------------------------------------ class factory & exports
class Factory : public IClassFactory {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** p) override {
        if (r == IID_IUnknown || r == IID_IClassFactory) { *p = this; AddRef(); return S_OK; }
        *p = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID r, void** p) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        auto* h = new (std::nothrow) PreviewHandler();
        if (!h) return E_OUTOFMEMORY;
        HRESULT hr = h->QueryInterface(r, p);
        h->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        if (lock) InterlockedIncrement(&g_locks); else InterlockedDecrement(&g_locks);
        return S_OK;
    }
};
static Factory g_factory;

extern "C" BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hinst = h;
        DisableThreadLibraryCalls(h);
        WNDCLASSW wc{}; wc.lpfnWndProc = HostProc; wc.hInstance = h; wc.lpszClassName = kHostClass;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        RegisterClassW(&wc);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv) {
    Log(L"DllGetClassObject " + GuidStr(clsid) + L" iid " + GuidStr(riid));
    if (clsid != CLSID_EverythingPreview) return CLASS_E_CLASSNOTAVAILABLE;
    return g_factory.QueryInterface(riid, ppv);
}

STDAPI DllCanUnloadNow() { return (g_objects == 0 && g_locks == 0 && !g_pinned) ? S_OK : S_FALSE; }
