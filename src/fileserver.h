// Serves https://file.preview/<relative path> from the previewed file's folder,
// with HTTP Range support so video/audio seeking and the PDF viewer work.
#pragma once
#include <windows.h>
#include <shlwapi.h>
#include <string>
#include <cstdint>
#include "WebView2.h"

// An agile IStream over a byte range of a file (read on WebView2's IO thread).
class RangeStream : public IStream, public IAgileObject {
public:
    static RangeStream* Open(const std::wstring& path, uint64_t& total) {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (h == INVALID_HANDLE_VALUE) return nullptr;
        LARGE_INTEGER sz{}; GetFileSizeEx(h, &sz);
        total = (uint64_t)sz.QuadPart;
        return new RangeStream(h, 0, total);
    }
    void SetRange(uint64_t start, uint64_t len) { start_ = start; len_ = len; pos_ = 0; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** p) override {
        if (r == IID_IUnknown || r == IID_IStream || r == IID_ISequentialStream) *p = static_cast<IStream*>(this);
        else if (r == IID_IAgileObject) *p = static_cast<IAgileObject*>(this);
        else { *p = nullptr; return E_NOINTERFACE; }
        AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref_); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = InterlockedDecrement(&ref_); if (!r) delete this; return r; }

    HRESULT STDMETHODCALLTYPE Read(void* buf, ULONG cb, ULONG* read) override {
        uint64_t left = len_ - pos_;
        ULONG want = (ULONG)(cb < left ? cb : left), got = 0;
        if (want) {
            OVERLAPPED ov{}; uint64_t off = start_ + pos_;
            ov.Offset = (DWORD)off; ov.OffsetHigh = (DWORD)(off >> 32);
            DWORD r = 0;
            if (!ReadFile(h_, buf, want, &r, &ov)) r = 0;
            got = r; pos_ += r;
        }
        if (read) *read = got;
        return got < cb ? S_FALSE : S_OK;
    }
    HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER move, DWORD origin, ULARGE_INTEGER* newPos) override {
        int64_t base = origin == STREAM_SEEK_SET ? 0 : origin == STREAM_SEEK_CUR ? (int64_t)pos_ : (int64_t)len_;
        int64_t np = base + move.QuadPart;
        if (np < 0) return STG_E_INVALIDFUNCTION;
        pos_ = (uint64_t)np;
        if (newPos) newPos->QuadPart = pos_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Stat(STATSTG* st, DWORD) override {
        ZeroMemory(st, sizeof(*st)); st->type = STGTY_STREAM; st->cbSize.QuadPart = len_; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Write(const void*, ULONG, ULONG*) override { return STG_E_ACCESSDENIED; }
    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Commit(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Revert() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Clone(IStream**) override { return E_NOTIMPL; }

private:
    RangeStream(HANDLE h, uint64_t s, uint64_t l) : h_(h), start_(s), len_(l) {}
    ~RangeStream() { CloseHandle(h_); }
    LONG ref_ = 1; HANDLE h_; uint64_t start_, len_, pos_ = 0;
};

inline const wchar_t* MimeFor(const std::wstring& path) {
    const wchar_t* e = PathFindExtensionW(path.c_str());
    if (*e == L'.') e++;
    static const struct { const wchar_t* ext; const wchar_t* mime; } t[] = {
        {L"png", L"image/png"}, {L"apng", L"image/apng"}, {L"jpg", L"image/jpeg"}, {L"jpeg", L"image/jpeg"},
        {L"jpe", L"image/jpeg"}, {L"jfif", L"image/jpeg"}, {L"gif", L"image/gif"}, {L"webp", L"image/webp"},
        {L"avif", L"image/avif"}, {L"bmp", L"image/bmp"}, {L"dib", L"image/bmp"}, {L"ico", L"image/x-icon"},
        {L"cur", L"image/x-icon"}, {L"svg", L"image/svg+xml"},
        {L"mp4", L"video/mp4"}, {L"m4v", L"video/mp4"}, {L"mov", L"video/mp4"}, {L"3gp", L"video/mp4"},
        {L"webm", L"video/webm"}, {L"mkv", L"video/webm"}, {L"ogv", L"video/ogg"},
        {L"mp3", L"audio/mpeg"}, {L"wav", L"audio/wav"}, {L"ogg", L"audio/ogg"}, {L"oga", L"audio/ogg"},
        {L"opus", L"audio/ogg"}, {L"flac", L"audio/flac"}, {L"m4a", L"audio/mp4"}, {L"aac", L"audio/aac"},
        {L"weba", L"audio/webm"}, {L"pdf", L"application/pdf"},
        {L"ttf", L"font/ttf"}, {L"otf", L"font/otf"}, {L"woff", L"font/woff"}, {L"woff2", L"font/woff2"},
        {L"html", L"text/html"}, {L"htm", L"text/html"}, {L"xhtml", L"application/xhtml+xml"},
        {L"css", L"text/css"}, {L"js", L"text/javascript"}, {L"json", L"application/json"},
        {L"txt", L"text/plain"}, {L"xml", L"text/xml"},
    };
    for (auto& x : t) if (_wcsicmp(x.ext, e) == 0) return x.mime;
    return L"application/octet-stream";
}

inline std::wstring UrlDecodeUtf8(const std::wstring& s) {
    std::string bytes;
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t c = s[i];
        if (c == L'%' && i + 2 < s.size() && iswxdigit(s[i + 1]) && iswxdigit(s[i + 2])) {
            bytes += (char)wcstol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2;
        } else if (c < 0x80) bytes += (char)c;
        else {
            char b[8]; int n = WideCharToMultiByte(CP_UTF8, 0, &c, 1, b, 8, nullptr, nullptr); bytes.append(b, n);
        }
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), &w[0], n);
    return w;
}

// Handle one request for https://file.preview/... rooted at `dir`.
inline void ServeFile(ICoreWebView2Environment* env, ICoreWebView2WebResourceRequestedEventArgs* args, const std::wstring& dir) {
    ICoreWebView2WebResourceRequest* req = nullptr;
    if (FAILED(args->get_Request(&req))) return;
    LPWSTR uri = nullptr; req->get_Uri(&uri);
    std::wstring u = uri ? uri : L""; CoTaskMemFree(uri);
    std::wstring range;
    ICoreWebView2HttpRequestHeaders* rh = nullptr;
    if (SUCCEEDED(req->get_Headers(&rh))) {
        LPWSTR v = nullptr;
        if (SUCCEEDED(rh->GetHeader(L"Range", &v)) && v) { range = v; CoTaskMemFree(v); }
        rh->Release();
    }
    req->Release();

    const std::wstring prefix = L"https://file.preview/";
    std::wstring rel = u.substr(u.rfind(prefix, 0) == 0 ? prefix.size() : u.size());
    size_t q = rel.find_first_of(L"?#"); if (q != std::wstring::npos) rel.resize(q);
    rel = UrlDecodeUtf8(rel);
    for (auto& c : rel) if (c == L'/') c = L'\\';
    std::wstring path = dir;
    if (!path.empty() && path.back() != L'\\') path += L'\\';
    path += rel;
    wchar_t canon[MAX_PATH * 4], root[MAX_PATH * 4];
    bool ok = !dir.empty() && !rel.empty() && path.size() < ARRAYSIZE(canon) && dir.size() < ARRAYSIZE(root) - 1 &&
              PathCanonicalizeW(canon, path.c_str()) && PathCanonicalizeW(root, dir.c_str());
    if (ok) {   // only files inside the previewed file's folder: "..\" must not climb out of it
        std::wstring r = root;
        if (r.back() != L'\\') r += L'\\';
        ok = _wcsnicmp(canon, r.c_str(), r.size()) == 0 && canon[r.size()] != 0;
    }
    ICoreWebView2WebResourceResponse* resp = nullptr;
    uint64_t total = 0;
    RangeStream* st = ok ? RangeStream::Open(canon, total) : nullptr;
    if (!st) {
        env->CreateWebResourceResponse(nullptr, 404, L"Not Found", L"Access-Control-Allow-Origin: *", &resp);
    } else {
        uint64_t a = 0, b = total ? total - 1 : 0;
        bool partial = false;
        if (range.rfind(L"bytes=", 0) == 0 && total) {
            std::wstring r = range.substr(6);
            size_t dash = r.find(L'-');
            if (dash != std::wstring::npos) {
                std::wstring s1 = r.substr(0, dash), s2 = r.substr(dash + 1);
                if (s1.empty()) { uint64_t n = _wcstoui64(s2.c_str(), nullptr, 10); a = n < total ? total - n : 0; }
                else { a = _wcstoui64(s1.c_str(), nullptr, 10); if (!s2.empty()) b = _wcstoui64(s2.c_str(), nullptr, 10); }
                if (b >= total) b = total - 1;
                if (a <= b && a < total) partial = true;
            }
        }
        // Media: answer in small chunks so playback starts immediately and seeking is instant
        // (WebView2 buffers a custom response stream before handing it to the player).
        const wchar_t* mime = MimeFor(canon);
        bool media = wcsncmp(mime, L"video/", 6) == 0 || wcsncmp(mime, L"audio/", 6) == 0;
        if (media && total) {
            if (!partial) { partial = true; a = 0; b = total - 1; }
            const uint64_t kChunk = 2ull * 1024 * 1024;
            if (b - a + 1 > kChunk) b = a + kChunk - 1;
        }
        // A previewed page must not reach the network (that would tell a remote server the file was
        // opened) or run scripts: it may only use what lies next to it in its own folder.
        const bool page = wcscmp(mime, L"text/html") == 0 || wcscmp(mime, L"application/xhtml+xml") == 0 ||
                          wcscmp(mime, L"image/svg+xml") == 0;
        std::wstring hdr = std::wstring(L"Content-Type: ") + mime + L"\r\nContent-Length: " + std::to_wstring(partial ? b - a + 1 : total);
        if (partial) hdr += L"\r\nContent-Range: bytes " + std::to_wstring(a) + L"-" + std::to_wstring(b) + L"/" + std::to_wstring(total);
        hdr += L"\r\nAccept-Ranges: bytes\r\nAccess-Control-Allow-Origin: *\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff";
        if (page) hdr += L"\r\nContent-Security-Policy: default-src 'none'; img-src https://file.preview data:; "
                         L"media-src https://file.preview data:; font-src https://file.preview data:; "
                         L"style-src https://file.preview 'unsafe-inline'; form-action 'none'; base-uri 'none'; sandbox";
        if (partial) {
            st->SetRange(a, b - a + 1);
            env->CreateWebResourceResponse(st, 206, L"Partial Content", hdr.c_str(), &resp);
        } else {
            env->CreateWebResourceResponse(st, 200, L"OK", hdr.c_str(), &resp);
        }
        st->Release();
    }
    if (resp) { args->put_Response(resp); resp->Release(); }
}
