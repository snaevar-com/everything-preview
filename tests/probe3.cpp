// Read-only: state of Everything's preview pane and anything docked in it.
#include <windows.h>
#include <cstdio>

static const wchar_t* Aw(HWND h) {
    DPI_AWARENESS_CONTEXT c = GetWindowDpiAwarenessContext(h);
    switch (GetAwarenessFromDpiAwarenessContext(c)) {
    case DPI_AWARENESS_UNAWARE: return L"unaware";
    case DPI_AWARENESS_SYSTEM_AWARE: return L"system";
    case DPI_AWARENESS_PER_MONITOR_AWARE: return AreDpiAwarenessContextsEqual(c, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) ? L"pmv2" : L"pm";
    default: return L"?";
    }
}
static void Dump(HWND h, int depth) {
    wchar_t cls[128]; GetClassNameW(h, cls, 128);
    RECT r; GetWindowRect(h, &r);
    DWORD pid, tid = GetWindowThreadProcessId(h, &pid);
    wprintf(L"%*s%p %-30ls pid=%lu tid=%lu enabled=%d vis=%d style=%08lx ex=%08lx dpi=%u aware=%ls rect=%ld,%ld %ldx%ld\n",
            depth * 2, L"", h, cls, (unsigned long)pid, (unsigned long)tid, IsWindowEnabled(h), IsWindowVisible(h),
            (unsigned long)GetWindowLongW(h, GWL_STYLE), (unsigned long)GetWindowLongW(h, GWL_EXSTYLE), GetDpiForWindow(h), Aw(h),
            r.left, r.top, r.right - r.left, r.bottom - r.top);
    if (depth < 4) for (HWND c = GetWindow(h, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) Dump(c, depth + 1);
}
int wmain() {
    HWND w = FindWindowW(L"EVERYTHING", nullptr);
    if (!w) { wprintf(L"Everything window not open\n"); return 1; }
    Dump(w, 0);
    wchar_t t[1024] = L""; HWND sb = FindWindowExW(w, nullptr, L"msctls_statusbar32", nullptr);
    if (sb) SendMessageTimeoutW(sb, WM_GETTEXT, 1024, (LPARAM)t, SMTO_ABORTIFHUNG, 300, nullptr);
    wprintf(L"status: \"%ls\"\n", t);
    return 0;
}
