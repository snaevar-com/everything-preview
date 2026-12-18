// Checks the self-healing registration in src/selfheal.h against a real registry (HKCU).
// It changes the current user's registration, so run it in a throwaway profile, e.g. under Wine:
//   zig c++ -target x86_64-windows-gnu -std=c++17 -municode -Isrc tests/selfheal_test.cpp \
//       -o build/selfheal_test.exe -lshlwapi -lshell32 -ladvapi32 -lole32 && wine build/selfheal_test.exe
#include "../src/selfheal.h"
#include <cstdio>

static int g_failed = 0;
static void Check(bool ok, const wchar_t* what) { wprintf(L"%ls %ls\n", ok ? L"ok  " : L"FAIL", what); if (!ok) g_failed++; }
static std::wstring Get(const std::wstring& key, const wchar_t* name = nullptr) {
    std::wstring v; return EpRegGetStr(HKEY_CURRENT_USER, key, name, v) ? v : L"<none>";
}

int wmain() {
    const std::wstring txt = L"Software\\Classes\\.txt\\shellex\\" EP_PREVIEW_SHELLEX;
    const std::wstring pdf = L"Software\\Classes\\.pdf\\shellex\\" EP_PREVIEW_SHELLEX;
    const wchar_t* other = L"{D8034CFA-F34B-41FE-AD45-62FCBB52A6DA}";   // another program's previewer
    RegDeleteTreeW(HKEY_CURRENT_USER, kEpAppKey);
    RegDeleteTreeW(HKEY_CURRENT_USER, kEpUninstallKey);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kEpRunKey, kEpRunValue);
    RegDeleteTreeW(HKEY_CURRENT_USER, pdf.c_str());
    EpRegSetStr(HKEY_CURRENT_USER, txt, nullptr, other);

    Check(!EpSelfHealEnabled(), L"self-heal is off while not installed");
    EpRegSetStr(HKEY_CURRENT_USER, kEpUninstallKey, L"DisplayVersion", EP_VERSION);
    Check(EpSelfHealEnabled(), L"self-heal is on once installed");

    std::wstring first;
    Check(EpClaimFileTypes(&first) > 0, L"first claim registers the file types");
    Check(Get(txt) == EP_CLSID_STR, L".txt points at us after the claim");
    Check(Get(pdf) == EP_CLSID_STR, L"a missing .pdf registration is recreated");
    Check(Get(kEpBackupKey, txt.c_str()) == std::wstring(L"v:") + other, L"the previous .txt handler is backed up");
    Check(Get(kEpBackupKey, pdf.c_str()) == L"-", L"a type with no previous handler is backed up as empty");
    Check(EpClaimFileTypes() == 0, L"claiming again changes nothing");

    // Another program takes .txt back and deletes .pdf, as happened in the field.
    EpRegSetStr(HKEY_CURRENT_USER, txt, nullptr, L"{60789D87-9C3C-44AF-B18C-3DE2C2820ED3}");
    RegDeleteTreeW(HKEY_CURRENT_USER, pdf.c_str());
    first.clear();
    Check(EpClaimFileTypes(&first) == 2, L"exactly the two taken types are reclaimed");
    Check(first == L".txt" || first == L".pdf", L"the reclaimed type is reported");
    Check(Get(txt) == EP_CLSID_STR && Get(pdf) == EP_CLSID_STR, L"both point at us again");
    Check(Get(kEpBackupKey, txt.c_str()) == std::wstring(L"v:") + other, L"the original backup is kept, not overwritten");

    const std::wstring dir = L"C:\\ep test";
    Check(EpEnsureRunEntry(dir), L"a missing startup entry is restored");
    Check(Get(kEpRunKey, kEpRunValue) == L"\"C:\\ep test\\EverythingPreviewCompanion.exe\"", L"the startup entry is quoted and correct");
    Check(!EpEnsureRunEntry(dir), L"a correct startup entry is left alone");

    DWORD one = 1;
    RegSetKeyValueW(HKEY_CURRENT_USER, kEpAppKey, L"NoSelfHeal", REG_DWORD, &one, sizeof(one));
    Check(!EpSelfHealEnabled(), L"NoSelfHeal=1 turns self-healing off");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kEpAppKey, L"NoSelfHeal");

    Check(!EpCompanionRunning(), L"companion reported as not running");
    HANDLE m = CreateMutexW(nullptr, TRUE, kEpCompanionMutex);
    Check(EpCompanionRunning(), L"companion reported as running while its mutex exists");
    CloseHandle(m);
    Check(!EpLowIntegrity(), L"a normal process is not low integrity");

    wprintf(L"%d failed\n", g_failed);
    return g_failed ? 1 : 0;
}
