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
#include "../src/selfheal.h"
#include "../src/everything.h"

static const wchar_t* kBackupKey = kEpBackupKey;
static const wchar_t* kAppKey = kEpAppKey;
static const wchar_t* kUninstallKey = kEpUninstallKey;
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

static bool RegGetStr(HKEY root, const std::wstring& key, const wchar_t* name, std::wstring& out) { return EpRegGetStr(root, key, name, out); }
static bool RegSetStr(HKEY root, const std::wstring& key, const wchar_t* name, const std::wstring& v) { return EpRegSetStr(root, key, name, v); }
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
        if (EvIsExeName(pe.szExeFile)) found = true;
    CloseHandle(s);
    return found;
}

static bool Installed() { return EpInstalled(); }

static std::wstring OurClsidValue(const std::wstring& key) {
    std::wstring v; RegGetStr(HKEY_CURRENT_USER, key, nullptr, v); return v;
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

// ------------------------------------------------------------------ Everything's settings
// Everything only uses Windows preview handlers when an ini setting is on. Which ini depends on the
// version and instance (see src/everything.h): Everything.ini for 1.4 and the 1.5 beta,
// Everything-1.5a.ini for the 1.5 alpha, normally in %APPDATA%\Everything and, for a portable copy,
// next to the program. Every one that is found is set up.

// Full paths of the Everything programs that are running (each once).
static std::vector<std::wstring> RunningEverythingExes() {
    std::vector<std::wstring> out;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe{sizeof(pe)};
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe)) {
        if (!EvIsExeName(pe.szExeFile)) continue;
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!p) continue;
        wchar_t buf[MAX_PATH * 2]; DWORD n = ARRAYSIZE(buf);
        if (QueryFullProcessImageNameW(p, 0, buf, &n)) {
            bool seen = false;
            for (auto& e : out) if (_wcsicmp(e.c_str(), buf) == 0) seen = true;
            if (!seen) out.push_back(buf);
        }
        CloseHandle(p);
    }
    CloseHandle(s);
    return out;
}

// Installed copies in their default folders ("Everything 1.5a" is the 1.5 alpha's).
static std::vector<std::wstring> InstalledEverythingExes() {
    std::vector<std::wstring> out;
    std::wstring pf = KnownFolder(FOLDERID_ProgramFiles);
    for (auto rel : {L"\\Everything\\Everything.exe", L"\\Everything\\Everything64.exe",
                     L"\\Everything 1.5a\\Everything64.exe", L"\\Everything 1.5a\\Everything.exe"})
        if (PathFileExistsW((pf + rel).c_str())) out.push_back(pf + rel);
    return out;
}

static std::wstring EverythingExe() {
    auto run = RunningEverythingExes();
    if (!run.empty()) return run[0];
    auto inst = InstalledEverythingExes();
    return inst.empty() ? L"" : inst[0];
}

static std::wstring DefaultIni() { return KnownFolder(FOLDERID_RoamingAppData) + L"\\Everything\\Everything.ini"; }

static bool Writable(const std::wstring& file) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

// Every Everything settings file we can change: %APPDATA%\Everything first, then next to each
// running or installed program (a portable copy keeps its settings there).
static std::vector<std::wstring> EverythingInis() {
    std::vector<std::wstring> dirs{KnownFolder(FOLDERID_RoamingAppData) + L"\\Everything"}, out;
    auto exes = RunningEverythingExes();
    for (auto& e : InstalledEverythingExes()) exes.push_back(e);
    for (auto e : exes) { PathRemoveFileSpecW(&e[0]); dirs.push_back(e.c_str()); }
    for (auto& dir : dirs) {
        WIN32_FIND_DATAW fd; HANDLE f = FindFirstFileW((dir + L"\\Everything*.ini").c_str(), &fd);
        if (f == INVALID_HANDLE_VALUE) continue;
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !EvIsIniName(fd.cFileName)) continue;
            std::wstring ini = dir + L"\\" + fd.cFileName;
            bool seen = false;
            for (auto& o : out) if (_wcsicmp(o.c_str(), ini.c_str()) == 0) seen = true;
            if (!seen && Writable(ini)) out.push_back(ini);
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    return out;
}

// Settings Everything Preview needs. The status bar format must end with the full path ($f):
// the companion follows the selection through it to preview folders and extensionless files.
static const wchar_t* kStatusFormat = L"Size: $s | Date Modified: $m | $f";
struct IniSetting { const wchar_t* key; const wchar_t* value; };
static const IniSetting kIniSettings[] = {
    {L"show_preview_handlers_in_preview_pane", L"1"},
    {L"show_selected_item_in_statusbar", L"1"},
    {L"statusbar_selected_item_format", kStatusFormat},
};
// The user's own values are kept here until uninstall: directly in this key for the default
// %APPDATA%\Everything\Everything.ini, and in a subkey named after the file ('\' written as '/')
// for any other settings file.
static const wchar_t* kIniBackupKey = L"Software\\EverythingPreview\\EverythingIni";
static const wchar_t* kMissing = L"\x01missing";

static std::wstring IniBackupKey(const std::wstring& ini) {
    if (_wcsicmp(ini.c_str(), DefaultIni().c_str()) == 0) return kIniBackupKey;
    std::wstring name = ini;
    for (auto& c : name) if (c == L'\\') c = L'/';
    return std::wstring(kIniBackupKey) + L"\\" + name;
}

static std::wstring IniGet(const std::wstring& ini, const wchar_t* key) {
    wchar_t v[1024];
    GetPrivateProfileStringW(L"Everything", key, kMissing, v, ARRAYSIZE(v), ini.c_str());
    return v;
}
static bool IniNeedsConfig(const std::wstring& ini) {
    for (auto& k : kIniSettings) if (IniGet(ini, k.key) != k.value) return true;
    return false;
}
static bool EverythingNeedsConfig() {
    for (auto& ini : EverythingInis()) if (IniNeedsConfig(ini)) return true;
    return false;
}

static bool RunWait(const std::wstring& exe, const std::wstring& args, DWORD timeout) {
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, timeout);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return true;
}

// Everything rewrites its ini on exit, so every running copy is closed first and restarted after.
template <class F> static void WithEverythingClosed(F edit) {
    auto exes = RunningEverythingExes();
    for (auto& exe : exes) RunWait(exe, L"-exit", 5000);
    for (int i = 0; i < 50 && !exes.empty() && EverythingRunning(); i++) Sleep(100);
    edit();
    for (auto& exe : exes) {
        std::wstring cmd = L"\"" + exe + L"\" -startup";
        STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        }
    }
}

// Applies kIniSettings to every settings file (backing up the user's values once).
static void EnableEverythingHandlers() {
    auto inis = EverythingInis();   // found while Everything still runs, so a portable copy is seen
    bool any = false;
    for (auto& ini : inis) if (IniNeedsConfig(ini)) any = true;
    if (!any) return;
    WithEverythingClosed([&] {
        for (auto& ini : inis) {
            if (!IniNeedsConfig(ini)) continue;
            std::wstring backup = IniBackupKey(ini);
            bool firstTime = false;
            for (auto& k : kIniSettings) {
                std::wstring old = IniGet(ini, k.key), saved;
                if (!RegGetStr(HKEY_CURRENT_USER, backup, k.key, saved)) { RegSetStr(HKEY_CURRENT_USER, backup, k.key, old); firstTime = true; }
                WritePrivateProfileStringW(L"Everything", k.key, k.value, ini.c_str());
            }
            if (firstTime) WritePrivateProfileStringW(L"Everything", L"preview_visible", L"1", ini.c_str());
        }
    });
}

// Puts back the user's original values (only where they still hold ours), in every settings file
// that has a backup.
static void RestoreEverythingIni() {
    std::vector<std::wstring> inis{DefaultIni()};
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kIniBackupKey, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        for (DWORD i = 0;; i++) {
            wchar_t name[1024]; DWORD nl = ARRAYSIZE(name);
            if (RegEnumKeyExW(k, i, name, &nl, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            std::wstring ini = name;
            for (auto& c : ini) if (c == L'/') c = L'\\';
            inis.push_back(ini);
        }
        RegCloseKey(k);
    }
    auto needsRestore = [](const std::wstring& ini, const IniSetting& s, std::wstring& saved) {
        return RegGetStr(HKEY_CURRENT_USER, IniBackupKey(ini), s.key, saved) && IniGet(ini, s.key) == s.value;
    };
    bool any = false;
    for (auto& ini : inis) for (auto& s : kIniSettings) { std::wstring saved; if (needsRestore(ini, s, saved)) any = true; }
    if (any) WithEverythingClosed([&] {
        for (auto& ini : inis) for (auto& s : kIniSettings) {
            std::wstring saved;
            if (!needsRestore(ini, s, saved)) continue;
            WritePrivateProfileStringW(L"Everything", s.key, saved == kMissing ? nullptr : saved.c_str(), ini.c_str());
        }
    });
    RegDeleteTreeW(HKEY_CURRENT_USER, kIniBackupKey);
}

// ------------------------------------------------------------------ companion
static const wchar_t* kRunKey = kEpRunKey;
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
static void StartCompanion(const std::wstring& dir) { EpStartCompanion(dir); }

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

    // File types, folders and drives (the companion re-applies this if another program undoes it).
    EpClaimFileTypes();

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
    EpEnsureRunEntry(dir);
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
    // First, so the self-healing sees "not installed" and does not restart the companion or
    // re-register file types while the rest is being removed.
    RegDeleteTreeW(HKEY_CURRENT_USER, kUninstallKey);
    StopCompanion();
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, kEpRunValue);
    RestoreEverythingIni();
    RestoreAll();
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\" EP_CLSID_STR);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers", EP_CLSID_STR);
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
