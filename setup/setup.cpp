// Everything Preview installer / uninstaller.
// Per-user install (no admin): files go to %LOCALAPPDATA%\Programs\EverythingPreview,
// registration goes to HKCU. Existing preview handlers are backed up and restored.
//   EverythingPreviewSetup.exe             interactive
//   EverythingPreviewSetup.exe /S          silent install
//   EverythingPreviewSetup.exe /uninstall  [/S]
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <tlhelp32.h>
#include <string>
#include <vector>
#include "../src/filetypes.h"

static const wchar_t* kBackupKey = L"Software\\EverythingPreview\\Backup";
static const wchar_t* kAppKey = L"Software\\EverythingPreview";
static const wchar_t* kUninstallKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\EverythingPreview";
static const wchar_t* kPrevHostAppId = L"{6d2b5079-2f0b-48dd-ab7f-97cec514d30b}";
static bool g_silent = false;

enum { RES_DLL = 101, RES_LOADER, RES_INDEX, RES_APPJS, RES_APPCSS, RES_VENDOR, RES_LICENSES, RES_FOLDERJS, RES_COMPANION };

// ------------------------------------------------------------------ helpers
static std::wstring KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr; SHGetKnownFolderPath(id, 0, nullptr, &p);
    std::wstring s = p ? p : L""; CoTaskMemFree(p); return s;
}
static std::wstring InstallDir() { return KnownFolder(FOLDERID_LocalAppData) + L"\\Programs\\EverythingPreview"; }
static std::wstring DataDir() { return KnownFolder(FOLDERID_LocalAppData) + L"\\EverythingPreview"; }
static std::wstring DataDirLow() { return KnownFolder(FOLDERID_LocalAppDataLow) + L"\\EverythingPreview"; }
static std::wstring SelfPath() { wchar_t p[MAX_PATH * 2]; GetModuleFileNameW(nullptr, p, ARRAYSIZE(p)); return p; }

static bool RegGetStr(HKEY root, const std::wstring& key, const wchar_t* name, std::wstring& out) {
    wchar_t buf[1024]; DWORD sz = sizeof(buf);
    if (RegGetValueW(root, key.c_str(), name, RRF_RT_REG_SZ, nullptr, buf, &sz) != ERROR_SUCCESS) return false;
    out = buf; return true;
}
static bool RegSetStr(HKEY root, const std::wstring& key, const wchar_t* name, const std::wstring& v) {
    return RegSetKeyValueW(root, key.c_str(), name, REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
static void RegSetDword(HKEY root, const std::wstring& key, const wchar_t* name, DWORD v) {
    RegSetKeyValueW(root, key.c_str(), name, REG_DWORD, &v, sizeof(v));
}

static bool WriteResource(int id, const std::wstring& path) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
    if (!r) return false;
    HGLOBAL g = LoadResource(nullptr, r);
    const void* data = LockResource(g); DWORD size = SizeofResource(nullptr, r);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        // In use (e.g. loaded by a running Everything): move it aside, then write the new one.
        std::wstring aside = path + L"." + std::to_wstring(GetTickCount64()) + L".old";
        if (!MoveFileExW(path.c_str(), aside.c_str(), MOVEFILE_REPLACE_EXISTING)) return false;
        h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
    }
    DWORD w = 0; BOOL ok = WriteFile(h, data, size, &w, nullptr);
    CloseHandle(h);
    return ok && w == size;
}

static void DeleteOldFiles(const std::wstring& dir) {
    WIN32_FIND_DATAW fd; HANDLE f = FindFirstFileW((dir + L"\\*.old").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    do DeleteFileW((dir + L"\\" + fd.cFileName).c_str()); while (FindNextFileW(f, &fd));
    FindClose(f);
}

static bool EverythingRunning() {
    bool found = false;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe{sizeof(pe)};
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe))
        if (_wcsicmp(pe.szExeFile, L"Everything.exe") == 0) found = true;
    CloseHandle(s);
    return found;
}

static bool Installed() {
    std::wstring v; return RegGetStr(HKEY_CURRENT_USER, kUninstallKey, L"DisplayVersion", v);
}

static std::wstring OurClsidValue(const std::wstring& key) {
    std::wstring v; RegGetStr(HKEY_CURRENT_USER, key, nullptr, v); return v;
}

// Back up the current HKCU value of `key` (once) and point it at our handler.
static void TakeOver(const std::wstring& key) {
    std::wstring backupName = key, cur, existing;
    if (!RegGetStr(HKEY_CURRENT_USER, kBackupKey, backupName.c_str(), existing)) {
        bool had = RegGetStr(HKEY_CURRENT_USER, key, nullptr, cur) && _wcsicmp(cur.c_str(), EP_CLSID_STR) != 0;
        RegSetStr(HKEY_CURRENT_USER, kBackupKey, backupName.c_str(), had ? L"v:" + cur : L"-");
    }
    RegSetStr(HKEY_CURRENT_USER, key, nullptr, EP_CLSID_STR);
}

static void RestoreAll() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kBackupKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    std::vector<std::pair<std::wstring, std::wstring>> items;
    for (DWORD i = 0;; i++) {
        wchar_t name[1024], val[1024]; DWORD nl = 1024, vl = sizeof(val), type = 0;
        if (RegEnumValueW(k, i, name, &nl, nullptr, &type, (BYTE*)val, &vl) != ERROR_SUCCESS) break;
        if (type == REG_SZ) items.push_back({name, val});
    }
    RegCloseKey(k);
    for (auto& [key, val] : items) {
        // Only touch keys that still point at us (the user may have installed something else since).
        if (_wcsicmp(OurClsidValue(key).c_str(), EP_CLSID_STR) != 0) continue;
        if (val.rfind(L"v:", 0) == 0) RegSetStr(HKEY_CURRENT_USER, key, nullptr, val.substr(2));
        else {
            RegDeleteKeyW(HKEY_CURRENT_USER, key.c_str());
            // Remove now-empty parents we may have created (…\shellex, …\.ext)
            std::wstring parent = key;
            for (int i = 0; i < 2; i++) {
                parent = parent.substr(0, parent.rfind(L'\\'));
                if (RegDeleteKeyW(HKEY_CURRENT_USER, parent.c_str()) != ERROR_SUCCESS) break;  // fails if not empty
            }
        }
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, kBackupKey);
}

// ------------------------------------------------------------------ Everything.ini
// Everything 1.4 only uses Windows preview handlers when this ini setting is on.
static std::wstring EverythingIni() { return KnownFolder(FOLDERID_RoamingAppData) + L"\\Everything\\Everything.ini"; }

// Settings Everything Preview needs. The status bar format must end with the full path ($f):
// the companion follows the selection through it to preview folders and extensionless files.
static const wchar_t* kStatusFormat = L"Size: $s | Date Modified: $m | $f";
struct IniSetting { const wchar_t* key; const wchar_t* value; };
static const IniSetting kIniSettings[] = {
    {L"show_preview_handlers_in_preview_pane", L"1"},
    {L"show_selected_item_in_statusbar", L"1"},
    {L"statusbar_selected_item_format", kStatusFormat},
};
static const wchar_t* kIniBackupKey = L"Software\\EverythingPreview\\EverythingIni";
static const wchar_t* kMissing = L"\x01missing";

static std::wstring IniGet(const wchar_t* key) {
    wchar_t v[1024];
    GetPrivateProfileStringW(L"Everything", key, kMissing, v, ARRAYSIZE(v), EverythingIni().c_str());
    return v;
}
static bool EverythingNeedsConfig() {
    if (!PathFileExistsW(EverythingIni().c_str())) return false;
    for (auto& k : kIniSettings) if (IniGet(k.key) != k.value) return true;
    return false;
}
static bool EverythingHandlersEnabled() { return !EverythingNeedsConfig(); }

static std::wstring EverythingExe() {
    std::wstring exe;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe{sizeof(pe)};
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe)) {
        if (_wcsicmp(pe.szExeFile, L"Everything.exe") != 0) continue;
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!p) continue;
        wchar_t buf[MAX_PATH * 2]; DWORD n = ARRAYSIZE(buf);
        if (QueryFullProcessImageNameW(p, 0, buf, &n)) exe = buf;
        CloseHandle(p);
        if (!exe.empty()) break;
    }
    CloseHandle(s);
    if (exe.empty()) {
        std::wstring pf = KnownFolder(FOLDERID_ProgramFiles) + L"\\Everything\\Everything.exe";
        if (PathFileExistsW(pf.c_str())) exe = pf;
    }
    return exe;
}

static bool RunWait(const std::wstring& exe, const std::wstring& args, DWORD timeout) {
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, timeout);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return true;
}

template <class F> static void WithEverythingClosed(F edit) {
    std::wstring exe = EverythingExe();
    bool wasRunning = EverythingRunning();
    if (wasRunning && !exe.empty()) {
        RunWait(exe, L"-exit", 5000);
        for (int i = 0; i < 50 && EverythingRunning(); i++) Sleep(100);
    }
    edit();
    if (wasRunning && !exe.empty()) {
        std::wstring cmd = L"\"" + exe + L"\" -startup";
        STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        }
    }
}

// Applies kIniSettings (backing up the user's values once). Everything rewrites its ini on exit,
// so it is closed first and restarted after.
static void EnableEverythingHandlers() {
    if (!EverythingNeedsConfig()) return;
    WithEverythingClosed([] {
        std::wstring ini = EverythingIni();
        bool firstTime = false;
        for (auto& k : kIniSettings) {
            std::wstring old = IniGet(k.key), saved;
            if (!RegGetStr(HKEY_CURRENT_USER, kIniBackupKey, k.key, saved)) { RegSetStr(HKEY_CURRENT_USER, kIniBackupKey, k.key, old); firstTime = true; }
            WritePrivateProfileStringW(L"Everything", k.key, k.value, ini.c_str());
        }
        if (firstTime) WritePrivateProfileStringW(L"Everything", L"preview_visible", L"1", ini.c_str());
    });
}

// Puts back the user's original values (only where they still hold ours).
static void RestoreEverythingIni() {
    bool any = false;
    for (auto& k : kIniSettings) { std::wstring saved; if (RegGetStr(HKEY_CURRENT_USER, kIniBackupKey, k.key, saved) && IniGet(k.key) == k.value) any = true; }
    if (any) WithEverythingClosed([] {
        for (auto& k : kIniSettings) {
            std::wstring saved;
            if (!RegGetStr(HKEY_CURRENT_USER, kIniBackupKey, k.key, saved) || IniGet(k.key) != k.value) continue;
            WritePrivateProfileStringW(L"Everything", k.key, saved == kMissing ? nullptr : saved.c_str(), EverythingIni().c_str());
        }
    });
    RegDeleteTreeW(HKEY_CURRENT_USER, kIniBackupKey);
}

// ------------------------------------------------------------------ companion
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static void StopCompanion() {
    for (int tries = 0; tries < 3; tries++) {
        HWND c = FindWindowW(L"EverythingPreviewCompanion", nullptr);
        if (!c) return;
        DWORD pid = 0; GetWindowThreadProcessId(c, &pid);
        HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
        PostMessageW(c, WM_CLOSE, 0, 0);
        if (p) { WaitForSingleObject(p, 3000); CloseHandle(p); }
    }
}
static void StartCompanion(const std::wstring& dir) {
    std::wstring cmd = L"\"" + dir + L"\\EverythingPreviewCompanion.exe\"";
    STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
}

// ------------------------------------------------------------------ install / uninstall
static std::wstring Install(bool& restartNeeded) {
    std::wstring dir = InstallDir();
    SHCreateDirectoryExW(nullptr, (dir + L"\\viewer").c_str(), nullptr);
    StopCompanion();
    DeleteOldFiles(dir);
    bool dllExisted = PathFileExistsW((dir + L"\\EverythingPreview.dll").c_str());
    struct { int id; const wchar_t* name; } files[] = {
        {RES_DLL, L"EverythingPreview.dll"}, {RES_LOADER, L"WebView2Loader.dll"},
        {RES_INDEX, L"viewer\\index.html"}, {RES_APPJS, L"viewer\\app.js"}, {RES_APPCSS, L"viewer\\app.css"},
        {RES_VENDOR, L"viewer\\vendor.js"}, {RES_LICENSES, L"viewer\\LICENSES.txt"}, {RES_FOLDERJS, L"viewer\\folder.js"},
        {RES_COMPANION, L"EverythingPreviewCompanion.exe"},
    };
    for (auto& f : files)
        if (!WriteResource(f.id, dir + L"\\" + f.name)) return std::wstring(L"Could not write ") + f.name;
    std::wstring setupCopy = dir + L"\\EverythingPreviewSetup.exe";
    if (_wcsicmp(SelfPath().c_str(), setupCopy.c_str()) != 0) CopyFileW(SelfPath().c_str(), setupCopy.c_str(), FALSE);
    restartNeeded = dllExisted && EverythingRunning();

    // COM registration
    std::wstring clsid = L"Software\\Classes\\CLSID\\" EP_CLSID_STR;
    RegSetStr(HKEY_CURRENT_USER, clsid, nullptr, EP_PRODUCT);
    RegSetStr(HKEY_CURRENT_USER, clsid, L"DisplayName", EP_PRODUCT);
    RegSetStr(HKEY_CURRENT_USER, clsid, L"AppID", kPrevHostAppId);
    RegSetDword(HKEY_CURRENT_USER, clsid, L"DisableLowILProcessIsolation", 1);
    RegSetStr(HKEY_CURRENT_USER, clsid + L"\\InprocServer32", nullptr, dir + L"\\EverythingPreview.dll");
    RegSetStr(HKEY_CURRENT_USER, clsid + L"\\InprocServer32", L"ThreadingModel", L"Apartment");
    RegSetStr(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers", EP_CLSID_STR, EP_PRODUCT);

    // Extension associations
    for (const auto& t : kFileTypes)
        TakeOver(std::wstring(L"Software\\Classes\\.") + t.ext + L"\\shellex\\" EP_PREVIEW_SHELLEX);
    // Folders and drives get the Everything-style browser.
    TakeOver(L"Software\\Classes\\Directory\\shellex\\" EP_PREVIEW_SHELLEX);
    TakeOver(L"Software\\Classes\\Drive\\shellex\\" EP_PREVIEW_SHELLEX);
    // Some types carry their handler on the ProgID (which wins over the extension key): take those too.
    for (const auto& t : kFileTypes) {
        std::wstring ext = std::wstring(L".") + t.ext;
        wchar_t out[128]; DWORD n = ARRAYSIZE(out);
        if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_SHELLEXTENSION, ext.c_str(), EP_PREVIEW_SHELLEX, out, &n)) &&
            _wcsicmp(out, EP_CLSID_STR) == 0) continue;
        n = ARRAYSIZE(out);
        if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_PROGID, ext.c_str(), nullptr, out, &n)) && out[0] && out[0] != L'.')
            TakeOver(std::wstring(L"Software\\Classes\\") + out + L"\\shellex\\" EP_PREVIEW_SHELLEX);
    }

    // Apps & Features entry
    RegSetStr(HKEY_CURRENT_USER, kUninstallKey, L"DisplayName", EP_PRODUCT);
    RegSetStr(HKEY_CURRENT_USER, kUninstallKey, L"DisplayVersion", EP_VERSION);
    RegSetStr(HKEY_CURRENT_USER, kUninstallKey, L"Publisher", L"Everything Preview");
    RegSetStr(HKEY_CURRENT_USER, kUninstallKey, L"DisplayIcon", setupCopy + L",0");
    RegSetStr(HKEY_CURRENT_USER, kUninstallKey, L"InstallLocation", dir);
    RegSetStr(HKEY_CURRENT_USER, kUninstallKey, L"UninstallString", L"\"" + setupCopy + L"\" /uninstall");
    RegSetStr(HKEY_CURRENT_USER, kUninstallKey, L"QuietUninstallString", L"\"" + setupCopy + L"\" /uninstall /S");
    RegSetDword(HKEY_CURRENT_USER, kUninstallKey, L"NoModify", 1);
    RegSetDword(HKEY_CURRENT_USER, kUninstallKey, L"NoRepair", 1);
    RegSetDword(HKEY_CURRENT_USER, kUninstallKey, L"EstimatedSize", 1400);
    RegSetStr(HKEY_CURRENT_USER, kAppKey, L"Version", EP_VERSION);
    RegSetStr(HKEY_CURRENT_USER, kRunKey, L"EverythingPreviewCompanion", L"\"" + dir + L"\\EverythingPreviewCompanion.exe\"");
    StartCompanion(dir);

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return L"";
}

static void DeleteLater(const std::wstring& dirs) {
    // Remove folders after this process exits (we may be running from inside one of them).
    std::wstring cmd = L"cmd.exe /d /c ping 127.0.0.1 -n 3 >nul & " + dirs;
    STARTUPINFOW si{sizeof(si)}; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
}

static void Uninstall() {
    StopCompanion();
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, L"EverythingPreviewCompanion");
    RestoreEverythingIni();
    RestoreAll();
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\" EP_CLSID_STR);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers", EP_CLSID_STR);
    RegDeleteTreeW(HKEY_CURRENT_USER, kUninstallKey);
    RegDeleteTreeW(HKEY_CURRENT_USER, kAppKey);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    std::wstring dir = InstallDir();
    // A running Everything may still have the DLL loaded: move it out of the way so the folder can go.
    std::wstring tmp = KnownFolder(FOLDERID_LocalAppData) + L"\\Temp\\EverythingPreview-" + std::to_wstring(GetTickCount64()) + L".dll";
    MoveFileExW((dir + L"\\EverythingPreview.dll").c_str(), tmp.c_str(), MOVEFILE_REPLACE_EXISTING);
    DeleteLater(L"rd /s /q \"" + dir + L"\" & rd /s /q \"" + DataDir() + L"\" & rd /s /q \"" + DataDirLow() + L"\"");
}

// ------------------------------------------------------------------ UI
static int Dialog(const wchar_t* instruction, const std::wstring& content, std::vector<TASKDIALOG_BUTTON> buttons,
                  PCWSTR icon, const wchar_t* footer = nullptr, const wchar_t* verify = nullptr, BOOL* verified = nullptr,
                  bool commandLinks = true) {
    TASKDIALOGCONFIG c{sizeof(c)};
    c.hInstance = GetModuleHandleW(nullptr);
    c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SIZE_TO_CONTENT |
                (commandLinks ? TDF_USE_COMMAND_LINKS : 0) | (verified && *verified ? TDF_VERIFICATION_FLAG_CHECKED : 0);
    c.pszWindowTitle = EP_PRODUCT;
    c.pszMainIcon = icon;
    c.pszMainInstruction = instruction;
    c.pszContent = content.c_str();
    c.cButtons = (UINT)buttons.size();
    c.pButtons = buttons.data();
    c.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    c.pszFooter = footer;
    c.pszFooterIcon = footer ? TD_INFORMATION_ICON : nullptr;
    c.pszVerificationText = verify;
    int pressed = 0;
    TaskDialogIndirect(&c, &pressed, nullptr, verified);
    return pressed;
}

static void Done(bool restartNeeded) {
    if (g_silent) return;
    std::wstring msg = L"Select any file in Everything and open the preview pane with Alt+P (View → Preview).\n"
                       L"Previews also work in File Explorer's preview pane.";
    if (restartNeeded) msg += L"\n\nEverything has the previous version loaded. Restart Everything to use the update.";
    Dialog(L"Everything Preview is installed", msg, {}, MAKEINTRESOURCEW(1), nullptr, nullptr, nullptr, false);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR cmd, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES}; InitCommonControlsEx(&icc);
    bool uninstall = false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; i++) {
        if (!_wcsicmp(argv[i], L"/S") || !_wcsicmp(argv[i], L"/silent") || !_wcsicmp(argv[i], L"/quiet")) g_silent = true;
        if (!_wcsicmp(argv[i], L"/uninstall") || !_wcsicmp(argv[i], L"/u")) uninstall = true;
    }
    LocalFree(argv);
    (void)cmd;

    if (uninstall) {
        if (!g_silent && Dialog(L"Uninstall Everything Preview?",
                                L"Your previous preview handlers will be restored.",
                                {{100, L"Uninstall\nRemove the preview handler and its files"}}, TD_WARNING_ICON) != 100)
            return 1;
        Uninstall();
        if (!g_silent) Dialog(L"Everything Preview was removed", L"Your previous preview handlers have been restored.",
                              {}, TD_INFORMATION_ICON, nullptr, nullptr, nullptr, false);
        return 0;
    }

    bool needEverythingSetting = EverythingNeedsConfig() && !EverythingExe().empty();
    BOOL enableSetting = TRUE;
    if (!g_silent) {
        std::wstring content =
            L"Instant, good-looking previews for 300+ file types in Everything's preview pane and in File Explorer: "
            L"code with syntax highlighting, Markdown, JSON, CSV, images (incl. HEIC, TIFF, RAW), video, audio, PDF, "
            L"fonts, archives and executables.\n\n"
            L"Installs for your account only; no administrator rights needed.";
        const wchar_t* footer = L"Existing preview handlers are backed up and restored if you uninstall.";
        const wchar_t* verify = needEverythingSetting ? L"Set up Everything for previews, including folders (restarts Everything)" : nullptr;
        int r;
        if (Installed()) {
            r = Dialog(L"Everything Preview is already installed", content,
                       {{100, L"Reinstall / update\nInstall version " EP_VERSION},
                        {101, L"Uninstall\nRemove it and restore previous handlers"}},
                       MAKEINTRESOURCEW(1), footer, verify, needEverythingSetting ? &enableSetting : nullptr);
            if (r == 101) {
                Uninstall();
                Dialog(L"Everything Preview was removed", L"Your previous preview handlers have been restored.",
                       {}, TD_INFORMATION_ICON, nullptr, nullptr, nullptr, false);
                return 0;
            }
        } else {
            r = Dialog(L"Install Everything Preview", content,
                       {{100, L"Install\nTakes a second"}},
                       MAKEINTRESOURCEW(1), footer, verify,
                       needEverythingSetting ? &enableSetting : nullptr);
        }
        if (r != 100) return 1;
    }
    bool restart = false;
    std::wstring err = Install(restart);
    if (!err.empty()) {
        if (!g_silent) Dialog(L"Installation failed", err, {}, TD_ERROR_ICON, nullptr, nullptr, nullptr, false);
        return 2;
    }
    if (needEverythingSetting && enableSetting) { EnableEverythingHandlers(); restart = false; }
    Done(restart);
    return 0;
}
