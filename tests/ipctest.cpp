// Checks the Everything IPC client: ipctest.exe "<search>" <root>
#include <windows.h>
#include <cstdio>
#include <string>
#include "../src/folder.h"

int wmain(int argc, wchar_t** argv) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wprintf(L"everything available: %d\n", EverythingAvailable());
    bool got = false;
    bool sent = EverythingQuery(argv[1], argc > 2 ? argv[2] : L"", argc > 2, 20, [&](std::wstring r) {
        got = true;
        std::wstring s = r.substr(0, 600);
        // strip big icon data
        size_t i = r.find(L"\"icons\"");
        wprintf(L"reply (%zu chars): %ls\n", r.size(), r.substr(0, i == std::wstring::npos ? 600 : (i > 600 ? 600 : i)).c_str());
    });
    wprintf(L"sent: %d\n", sent);
    DWORD end = GetTickCount() + 4000;
    MSG m;
    while (!got && GetTickCount() < end) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(10);
    }
    wprintf(L"got reply: %d\n", got);
    return got ? 0 : 1;
}
