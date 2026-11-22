// Read-only: print Everything's status bar parts (WM_GETTEXT + MSAA-free cross-process read).
#include <windows.h>
#include <commctrl.h>
#include <cstdio>

int wmain() {
    HWND w = FindWindowW(L"EVERYTHING", nullptr);
    HWND sb = w ? FindWindowExW(w, nullptr, L"msctls_statusbar32", nullptr) : nullptr;
    if (!sb) { wprintf(L"no status bar\n"); return 1; }
    wchar_t t[1024] = L"";
    SendMessageTimeoutW(sb, WM_GETTEXT, 1024, (LPARAM)t, SMTO_ABORTIFHUNG, 500, nullptr);
    wprintf(L"WM_GETTEXT: \"%ls\"\n", t);
    LRESULT parts = SendMessageW(sb, SB_GETPARTS, 0, 0);
    wprintf(L"parts: %lld\n", (long long)parts);
    DWORD pid; GetWindowThreadProcessId(sb, &pid);
    HANDLE p = OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_VM_WRITE, FALSE, pid);
    if (!p) { wprintf(L"OpenProcess failed %lu\n", GetLastError()); return 1; }
    void* remote = VirtualAllocEx(p, nullptr, 4096, MEM_COMMIT, PAGE_READWRITE);
    for (int i = 0; i < parts && i < 8; i++) {
        LRESULT len = SendMessageW(sb, SB_GETTEXTLENGTHW, i, 0);
        SendMessageW(sb, SB_GETTEXTW, i, (LPARAM)remote);
        wchar_t buf[2048] = L""; SIZE_T rd = 0;
        ReadProcessMemory(p, remote, buf, sizeof(buf) - 2, &rd);
        wprintf(L"part %d (len %d): \"%ls\"\n", i, (int)LOWORD(len), buf);
    }
    VirtualFreeEx(p, remote, 0, MEM_RELEASE);
    CloseHandle(p);
    return 0;
}
