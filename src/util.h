#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <cstdint>

// ---------------------------------------------------------------- JSON builder
// Builds a UTF-16 JSON object for ICoreWebView2::PostWebMessageAsJson.
class Json {
public:
    Json() { s_ = L"{"; }
    Json& str(const wchar_t* k, const std::wstring& v) { key(k); esc(v); return *this; }
    Json& str(const wchar_t* k, const char* v) { key(k); esc(widen(v)); return *this; }
    Json& num(const wchar_t* k, double v) {
        key(k);
        wchar_t b[64];
        if (v == (double)(int64_t)v) swprintf(b, 64, L"%lld", (long long)v);
        else swprintf(b, 64, L"%.6g", v);
        s_ += b; return *this;
    }
    Json& boolean(const wchar_t* k, bool v) { key(k); s_ += v ? L"true" : L"false"; return *this; }
    Json& raw(const wchar_t* k, const std::wstring& rawJson) { key(k); s_ += rawJson; return *this; }
    std::wstring done() { return s_ + L"}"; }

    static void escInto(std::wstring& out, const std::wstring& v) {
        out.reserve(out.size() + v.size() + 2);
        out += L'"';
        for (wchar_t c : v) {
            switch (c) {
            case L'"': out += L"\\\""; break;
            case L'\\': out += L"\\\\"; break;
            case L'\n': out += L"\\n"; break;
            case L'\r': out += L"\\r"; break;
            case L'\t': out += L"\\t"; break;
            default:
                if (c < 0x20 || c == 0x2028 || c == 0x2029) {
                    wchar_t b[8]; swprintf(b, 8, L"\\u%04x", (unsigned)c); out += b;
                } else out += c;
            }
        }
        out += L'"';
    }
    static std::wstring widen(const char* s) {
        if (!s || !*s) return L"";
        int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
        std::wstring w(n ? n - 1 : 0, L'\0');
        if (n) MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
        return w;
    }
private:
    void key(const wchar_t* k) { if (s_.size() > 1) s_ += L','; esc(k); s_ += L':'; }
    void esc(const std::wstring& v) { escInto(s_, v); }
    std::wstring s_;
};

inline std::wstring Base64(const uint8_t* d, size_t n) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::wstring o; o.reserve((n + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < n; i += 3) {
        uint32_t v = (d[i] << 16) | (d[i + 1] << 8) | d[i + 2];
        o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += t[v & 63];
    }
    if (i < n) {
        uint32_t v = d[i] << 16; if (i + 1 < n) v |= d[i + 1] << 8;
        o += t[v >> 18]; o += t[(v >> 12) & 63];
        o += (i + 1 < n) ? t[(v >> 6) & 63] : '='; o += '=';
    }
    return o;
}

inline std::wstring UrlEncodeUtf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string u(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &u[0], n, nullptr, nullptr);
    std::wstring o;
    for (unsigned char c : u) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') o += (wchar_t)c;
        else { wchar_t b[4]; swprintf(b, 4, L"%%%02X", c); o += b; }
    }
    return o;
}

inline bool ReadHead(const std::wstring& path, size_t max, std::vector<uint8_t>& out, uint64_t* size = nullptr) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{}; GetFileSizeEx(h, &sz);
    if (size) *size = (uint64_t)sz.QuadPart;
    size_t want = (size_t)((uint64_t)sz.QuadPart < max ? (uint64_t)sz.QuadPart : max);
    out.resize(want);
    size_t got = 0;
    while (got < want) {
        DWORD r = 0, chunk = (DWORD)((want - got) > (1u << 24) ? (1u << 24) : (want - got));
        if (!ReadFile(h, out.data() + got, chunk, &r, nullptr) || r == 0) break;
        got += r;
    }
    out.resize(got);
    CloseHandle(h);
    return true;
}

inline bool ReadAt(HANDLE h, uint64_t off, void* buf, DWORD n) {
    LARGE_INTEGER li; li.QuadPart = (LONGLONG)off;
    if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) return false;
    DWORD r = 0;
    return ReadFile(h, buf, n, &r, nullptr) && r == n;
}
