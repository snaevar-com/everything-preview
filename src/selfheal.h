// Shared by the handler DLL, the companion and the installer: the diagnostic log, the per-user
// registration (which file types point at our handler, the companion's startup entry) and the
// checks that put that registration back when another program removes it.
//
// Other software does undo it: PowerToys re-registers its own previewers over ours when it
// updates, and startup cleaners delete the companion's Run entry. So the companion re-applies
// the registration while it runs, and the handler starts the companion when it is not running.
// Set HKCU\Software\EverythingPreview\NoSelfHeal (DWORD) to 1 to turn all of that off.
#pragma once
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <knownfolders.h>
#include <string>
#include "filetypes.h"

static const wchar_t* const kEpAppKey = L"Software\\EverythingPreview";
static const wchar_t* const kEpBackupKey = L"Software\\EverythingPreview\\Backup";
static const wchar_t* const kEpUninstallKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\EverythingPreview";
static const wchar_t* const kEpRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* const kEpRunValue = L"EverythingPreviewCompanion";
static const wchar_t* const kEpCompanionExe = L"EverythingPreviewCompanion.exe";
static const wchar_t* const kEpCompanionMutex = L"Local\\EverythingPreviewCompanion";

// ------------------------------------------------------------------ diagnostic log
// Per-user data folder: %USERPROFILE%\AppData\LocalLow\EverythingPreview.
// File Explorer hosts preview handlers at LOW integrity, which cannot write to AppData\Local;
// LocalLow is writable at both low and medium integrity (Everything's host runs at medium).
inline std::wstring EpDataDir() {
    PWSTR p = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppDataLow, KF_FLAG_CREATE, nullptr, &p)) && p) dir = p;
    CoTaskMemFree(p);
    if (dir.empty()) { wchar_t t[MAX_PATH] = L""; GetTempPathW(MAX_PATH, t); dir = t; }
    dir += L"\\EverythingPreview";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

// Appends "<time> <process>[pid]  <what>" to <EpDataDir>\preview.log (capped at 256 KB).
// Falls back to %TEMP%, then the Public folder, noting the error of each location that failed.
inline void EpLog(const std::wstring& what) {
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t ts[64]; swprintf(ts, 64, L"%04d-%02d-%02d %02d:%02d:%02d ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::wstring line = std::wstring(ts) + PathFindFileNameW(exe) + L"[" + std::to_wstring(GetCurrentProcessId()) + L"]  " + what;
    std::wstring primary = EpDataDir() + L"\\preview.log";
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (GetFileAttributesExW(primary.c_str(), GetFileExInfoStandard, &fa) && fa.nFileSizeLow > 256 * 1024) DeleteFileW(primary.c_str());
    wchar_t tmp[MAX_PATH] = L""; GetTempPathW(MAX_PATH, tmp);
    std::wstring targets[] = {primary, std::wstring(tmp) + L"EverythingPreview.log", L"C:\\Users\\Public\\EverythingPreview.log"};
    std::wstring note;
    for (auto& t : targets) {
        std::wstring full = line + note + L"\r\n";
        int n = WideCharToMultiByte(CP_UTF8, 0, full.c_str(), (int)full.size(), nullptr, 0, nullptr, nullptr);
        std::string u(n, '\0'); WideCharToMultiByte(CP_UTF8, 0, full.c_str(), (int)full.size(), &u[0], n, nullptr, nullptr);
        HANDLE h = CreateFileW(t.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_ALWAYS, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD w; WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(h);
            return;
        }
        note += L"  [failed " + t + L" err=" + std::to_wstring(GetLastError()) + L"]";
    }
}
inline std::wstring EpHex(unsigned long v) { wchar_t b[16]; swprintf(b, 16, L"0x%08lX", v); return b; }

// ------------------------------------------------------------------ registry helpers
inline bool EpRegGetStr(HKEY root, const std::wstring& key, const wchar_t* name, std::wstring& out) {
    wchar_t buf[1024]; DWORD sz = sizeof(buf);
    if (RegGetValueW(root, key.c_str(), name, RRF_RT_REG_SZ, nullptr, buf, &sz) != ERROR_SUCCESS) return false;
    out = buf; return true;
}
inline bool EpRegSetStr(HKEY root, const std::wstring& key, const wchar_t* name, const std::wstring& v) {
    return RegSetKeyValueW(root, key.c_str(), name, REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

// True while the product is installed for this user (the installer writes this, uninstall removes it first).
inline bool EpInstalled() {
    std::wstring v; return EpRegGetStr(HKEY_CURRENT_USER, kEpUninstallKey, L"DisplayVersion", v);
}
inline bool EpSelfHealEnabled() {
    DWORD v = 0, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, kEpAppKey, L"NoSelfHeal", RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return v == 0 && EpInstalled();
}

// ------------------------------------------------------------------ file type registration
// Points the HKCU value of `key` at our handler, backing up what was there the first time.
// Returns true if the key had to be changed.
inline bool EpTakeOver(const std::wstring& key) {
    std::wstring cur, existing;
    bool have = EpRegGetStr(HKEY_CURRENT_USER, key, nullptr, cur);
    if (have && _wcsicmp(cur.c_str(), EP_CLSID_STR) == 0) return false;
    if (!EpRegGetStr(HKEY_CURRENT_USER, kEpBackupKey, key.c_str(), existing))
        EpRegSetStr(HKEY_CURRENT_USER, kEpBackupKey, key.c_str(), have ? L"v:" + cur : L"-");
    return EpRegSetStr(HKEY_CURRENT_USER, key, nullptr, EP_CLSID_STR);
}

// Registers our handler for every supported file type, folders and drives.
// Returns how many registrations were missing or pointed somewhere else; `first` names one of them.
inline int EpClaimFileTypes(std::wstring* first = nullptr) {
    int changed = 0;
    auto take = [&](const std::wstring& key, const std::wstring& what) {
        if (!EpTakeOver(key)) return;
        if (!changed && first) *first = what;
        changed++;
    };
    for (const auto& t : kFileTypes)
        take(std::wstring(L"Software\\Classes\\.") + t.ext + L"\\shellex\\" EP_PREVIEW_SHELLEX, std::wstring(L".") + t.ext);
    // Folders and drives get the Everything-style browser.
    take(L"Software\\Classes\\Directory\\shellex\\" EP_PREVIEW_SHELLEX, L"Directory");
    take(L"Software\\Classes\\Drive\\shellex\\" EP_PREVIEW_SHELLEX, L"Drive");
    // Some types carry their handler on the ProgID (which wins over the extension key): take those too.
    for (const auto& t : kFileTypes) {
        std::wstring ext = std::wstring(L".") + t.ext;
        wchar_t out[128]; DWORD n = ARRAYSIZE(out);
        if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_SHELLEXTENSION, ext.c_str(), EP_PREVIEW_SHELLEX, out, &n)) &&
            _wcsicmp(out, EP_CLSID_STR) == 0) continue;
        n = ARRAYSIZE(out);
        if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_PROGID, ext.c_str(), nullptr, out, &n)) && out[0] && out[0] != L'.')
            take(std::wstring(L"Software\\Classes\\") + out + L"\\shellex\\" EP_PREVIEW_SHELLEX, ext + L" (" + out + L")");
    }
    if (changed) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return changed;
}

// ------------------------------------------------------------------ companion
// Makes the companion in `dir` start at sign-in. Returns true if the entry was missing or wrong.
inline bool EpEnsureRunEntry(const std::wstring& dir) {
    std::wstring want = L"\"" + dir + L"\\" + kEpCompanionExe + L"\"", cur;
    if (EpRegGetStr(HKEY_CURRENT_USER, kEpRunKey, kEpRunValue, cur) && _wcsicmp(cur.c_str(), want.c_str()) == 0) return false;
    return EpRegSetStr(HKEY_CURRENT_USER, kEpRunKey, kEpRunValue, want);
}

inline bool EpCompanionRunning() {
    HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, kEpCompanionMutex);
    if (!m) return false;
    CloseHandle(m); return true;
}

inline bool EpStartCompanion(const std::wstring& dir) {
    std::wstring cmd = L"\"" + dir + L"\\" + kEpCompanionExe + L"\"";
    STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return true;
}

// A low-integrity process (File Explorer's preview host) must not start the companion: the child
// would inherit low integrity and could neither write the registry nor dock into Everything.
inline bool EpLowIntegrity() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    BYTE buf[128]; DWORD n = 0; bool low = false;
    if (GetTokenInformation(tok, TokenIntegrityLevel, buf, sizeof(buf), &n)) {
        auto* tml = (TOKEN_MANDATORY_LABEL*)buf;
        DWORD rid = *GetSidSubAuthority(tml->Label.Sid, (DWORD)(*GetSidSubAuthorityCount(tml->Label.Sid) - 1));
        low = rid < SECURITY_MANDATORY_MEDIUM_RID;
    }
    CloseHandle(tok);
    return low;
}

// Called by the handler on each preview: start the companion from `dir` if it has stopped.
// Tried at most once a minute per process, so a companion that cannot start is not hammered.
inline void EpEnsureCompanion(const std::wstring& dir) {
    static ULONGLONG last = 0;
    ULONGLONG now = GetTickCount64();
    if (last && now - last < 60000) return;
    last = now;
    if (EpCompanionRunning() || EpLowIntegrity() || !EpSelfHealEnabled()) return;
    if (!PathFileExistsW((dir + L"\\" + kEpCompanionExe).c_str())) return;
    bool ok = EpStartCompanion(dir);
    EpLog(ok ? L"selfheal: the companion was not running; started it"
             : L"selfheal: the companion was not running and could not be started, err=" + std::to_wstring(GetLastError()));
}
