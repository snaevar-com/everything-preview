// Read-only probe of Everything's window tree and result list state.
#include <windows.h>
#include <commctrl.h>
#include <cstdio>
#include <string>

static void Dump(HWND h, int depth) {
    wchar_t cls[128], title[128]; GetClassNameW(h, cls, 128); GetWindowTextW(h, title, 128);
    RECT r; GetWindowRect(h, &r);
    wprintf(L"%*s%p %-28ls \"%ls\" %ldx%ld vis=%d\n", depth * 2, L"", h, cls, title, r.right - r.left, r.bottom - r.top, IsWindowVisible(h));
    if (!wcscmp(cls, L"SysListView32")) {
        LRESULT count = SendMessageW(h, LVM_GETITEMCOUNT, 0, 0);
        LRESULT focus = SendMessageW(h, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_FOCUSED);
        LRESULT sel = SendMessageW(h, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
        LRESULT selcount = SendMessageW(h, LVM_GETSELECTEDCOUNT, 0, 0);
        DWORD style = GetWindowLongW(h, GWL_STYLE);
        wprintf(L"%*s  -> items=%lld focused=%lld selected=%lld selcount=%lld ownerdata=%d view=%lu\n", depth * 2, L"",
                (long long)count, (long long)focus, (long long)sel, (long long)selcount, (style & LVS_OWNERDATA) != 0,
                (unsigned long)SendMessageW(h, LVM_GETVIEW, 0, 0));
    }
    for (HWND c = GetWindow(h, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) Dump(c, depth + 1);
}

int wmain() {
    HWND w = nullptr;
    while ((w = FindWindowExW(nullptr, w, L"EVERYTHING", nullptr))) {
        DWORD pid; GetWindowThreadProcessId(w, &pid);
        wprintf(L"== top-level EVERYTHING window, pid %lu\n", (unsigned long)pid);
        Dump(w, 0);
    }
    return 0;
}
