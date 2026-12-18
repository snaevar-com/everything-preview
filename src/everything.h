// Names Everything uses for its windows, programs and settings files, across versions.
//
//   Everything 1.4 and the 1.5 beta run as the default, unnamed instance:
//     Everything.exe, Everything.ini, window classes EVERYTHING and EVERYTHING_TASKBAR_NOTIFICATION.
//   The 1.5 alpha runs as an instance named "1.5a" (and any version can be started with
//   -instance <name>). An instance name is appended to all of those:
//     Everything64.exe, Everything-1.5a.ini, EVERYTHING_(1.5a), EVERYTHING_TASKBAR_NOTIFICATION_(1.5a).
//
// So nothing here is matched by one fixed name: a class matches with or without the "_(name)" suffix.
#pragma once
#include <windows.h>
#include <string>
#include <vector>

// True when `cls` is `base` itself or `base` followed by an instance suffix, e.g. "EVERYTHING_(1.5a)".
inline bool EvClassMatches(const wchar_t* cls, const wchar_t* base) {
    size_t n = wcslen(base);
    if (_wcsnicmp(cls, base, n) != 0) return false;
    if (!cls[n]) return true;
    size_t len = wcslen(cls);
    return cls[n] == L'_' && cls[n + 1] == L'(' && len > n + 3 && cls[len - 1] == L')';
}

// "Everything.exe" (1.4, 1.5 beta, 32-bit alpha) or "Everything64.exe" (64-bit 1.5 alpha).
inline bool EvIsExeName(const wchar_t* name) {
    return _wcsicmp(name, L"Everything.exe") == 0 || _wcsicmp(name, L"Everything64.exe") == 0;
}

// "Everything.ini" or "Everything-<instance>.ini" (e.g. Everything-1.5a.ini).
inline bool EvIsIniName(const wchar_t* name) {
    size_t len = wcslen(name);
    if (len < 14 || _wcsnicmp(name, L"Everything", 10) != 0 || _wcsicmp(name + len - 4, L".ini") != 0) return false;
    return len == 14 || (name[10] == L'-' && len > 15);
}

// All top-level windows whose class is `base`, of any instance.
inline std::vector<HWND> EvFindWindows(const wchar_t* base) {
    struct Ctx { const wchar_t* base; std::vector<HWND> out; } ctx{base, {}};
    EnumWindows([](HWND h, LPARAM l) -> BOOL {
        auto* c = (Ctx*)l;
        wchar_t cls[128] = L"";
        if (GetClassNameW(h, cls, ARRAYSIZE(cls)) && EvClassMatches(cls, c->base)) c->out.push_back(h);
        return TRUE;
    }, (LPARAM)&ctx);
    return ctx.out;
}

// The first direct child of `parent` whose class is `base`, of any instance.
inline HWND EvFindChild(HWND parent, const wchar_t* base) {
    for (HWND c = GetWindow(parent, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        wchar_t cls[128] = L"";
        if (GetClassNameW(c, cls, ARRAYSIZE(cls)) && EvClassMatches(cls, base)) return c;
    }
    return nullptr;
}
