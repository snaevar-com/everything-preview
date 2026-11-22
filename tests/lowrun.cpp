// Runs a command at LOW integrity, the way File Explorer hosts preview handlers.
// usage: lowrun.exe <exe> [args...]
#include <windows.h>
#include <sddl.h>
#include <cstdio>
#include <string>

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return 1;
    std::wstring cmd;
    for (int i = 1; i < argc; i++) { if (i > 1) cmd += L' '; cmd += L'"'; cmd += argv[i]; cmd += L'"'; }
    HANDLE tok = nullptr, low = nullptr;
    OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ADJUST_DEFAULT | TOKEN_ASSIGN_PRIMARY, &tok);
    DuplicateTokenEx(tok, 0, nullptr, SecurityImpersonation, TokenPrimary, &low);
    PSID sid = nullptr; ConvertStringSidToSidW(L"S-1-16-4096", &sid);   // Low Mandatory Level
    TOKEN_MANDATORY_LABEL tml{}; tml.Label.Attributes = SE_GROUP_INTEGRITY; tml.Label.Sid = sid;
    if (!SetTokenInformation(low, TokenIntegrityLevel, &tml, sizeof(tml) + GetLengthSid(sid))) { wprintf(L"SetTokenInformation %lu\n", GetLastError()); return 2; }
    STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
    if (!CreateProcessAsUserW(low, nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { wprintf(L"CreateProcessAsUser %lu\n", GetLastError()); return 3; }
    WaitForSingleObject(pi.hProcess, 120000);
    DWORD code = 0; GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return (int)code;
}
