// Native content extraction: everything the web viewer can't do by itself
// (text decoding of huge files, WIC decoding, archive listings, PE metadata,
// shell thumbnails/icons, media tags).
#include <windows.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <propsys.h>
#include <propkey.h>
#include <propvarutil.h>
#include <wincodec.h>
#include <string>
#include <vector>
#include <algorithm>
#include "filetypes.h"
#include "util.h"
#include "content.h"
#include "folder.h"

static const size_t kMaxText = 3u * 1024 * 1024;   // bytes of text sent to the viewer
static const size_t kMaxHex = 64 * 1024;            // bytes shown in hex view

template <class T> struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() { return p; }
    operator T*() { return p; }
};

// ------------------------------------------------------------------ text
static bool IsValidUtf8(const uint8_t* s, size_t n, bool allowTruncatedTail) {
    size_t i = 0;
    while (i < n) {
        uint8_t c = s[i];
        int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (!len) return false;
        if (i + len > n) return allowTruncatedTail;
        for (int k = 1; k < len; k++) if ((s[i + k] & 0xC0) != 0x80) return false;
        i += len;
    }
    return true;
}

bool LooksBinary(const std::vector<uint8_t>& b) {
    size_t n = std::min<size_t>(b.size(), 8192);
    if (n >= 2 && ((b[0] == 0xFF && b[1] == 0xFE) || (b[0] == 0xFE && b[1] == 0xFF))) return false;
    size_t ctrl = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = b[i];
        if (c == 0) return true;
        if (c < 8 || (c > 13 && c < 32 && c != 27)) ctrl++;
    }
    return n && ctrl * 100 / n > 10;
}

static std::wstring DecodeText(const std::vector<uint8_t>& b, bool truncated, std::wstring& enc) {
    const uint8_t* p = b.data(); size_t n = b.size();
    std::wstring w;
    if (n >= 2 && p[0] == 0xFF && p[1] == 0xFE) {
        enc = L"UTF-16 LE";
        w.assign((const wchar_t*)(p + 2), (n - 2) / 2);
    } else if (n >= 2 && p[0] == 0xFE && p[1] == 0xFF) {
        enc = L"UTF-16 BE";
        size_t cnt = (n - 2) / 2; w.resize(cnt);
        for (size_t i = 0; i < cnt; i++) w[i] = (wchar_t)((p[2 + i * 2] << 8) | p[3 + i * 2]);
    } else {
        UINT cp = CP_UTF8; size_t off = 0;
        if (n >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) { off = 3; enc = L"UTF-8 BOM"; }
        else if (IsValidUtf8(p, n, truncated)) {
            bool ascii = true; for (size_t i = 0; i < n && ascii; i++) ascii = p[i] < 0x80;
            enc = ascii ? L"ASCII" : L"UTF-8";
        } else { cp = CP_ACP; enc = L"ANSI"; }
        int len = MultiByteToWideChar(cp, 0, (const char*)p + off, (int)(n - off), nullptr, 0);
        w.resize(len);
        if (len) MultiByteToWideChar(cp, 0, (const char*)p + off, (int)(n - off), &w[0], len);
    }
    // Normalise line endings for the viewer and report the original style.
    return w;
}

static std::wstring LineEndingName(const std::wstring& w) {
    size_t crlf = 0, lf = 0, cr = 0;
    size_t n = std::min<size_t>(w.size(), 200000);
    for (size_t i = 0; i < n; i++) {
        if (w[i] == L'\r') { if (i + 1 < n && w[i + 1] == L'\n') { crlf++; i++; } else cr++; }
        else if (w[i] == L'\n') lf++;
    }
    if (!crlf && !lf && !cr) return L"";
    if (crlf >= lf && crlf >= cr) return L"CRLF";
    return lf >= cr ? L"LF" : L"CR";
}

// ------------------------------------------------------------------ WIC helpers
static IWICImagingFactory* Wic() {
    static thread_local IWICImagingFactory* f = nullptr;
    if (!f) CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&f);
    return f;
}

static std::wstring EncodePng(IWICBitmapSource* src) {
    IWICImagingFactory* f = Wic(); if (!f || !src) return L"";
    Com<IStream> stm; if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stm))) return L"";
    Com<IWICBitmapEncoder> enc; if (FAILED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc))) return L"";
    if (FAILED(enc->Initialize(stm, WICBitmapEncoderNoCache))) return L"";
    Com<IWICBitmapFrameEncode> fr; if (FAILED(enc->CreateNewFrame(&fr, nullptr))) return L"";
    if (FAILED(fr->Initialize(nullptr))) return L"";
    UINT w = 0, h = 0; src->GetSize(&w, &h);
    fr->SetSize(w, h);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA; fr->SetPixelFormat(&fmt);
    Com<IWICFormatConverter> conv;
    IWICBitmapSource* use = src;
    if (fmt != GUID_WICPixelFormat32bppBGRA || true) {
        if (SUCCEEDED(f->CreateFormatConverter(&conv)) &&
            SUCCEEDED(conv->Initialize(src, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
            use = conv;
    }
    if (FAILED(fr->WriteSource(use, nullptr)) || FAILED(fr->Commit()) || FAILED(enc->Commit())) return L"";
    HGLOBAL hg = nullptr; GetHGlobalFromStream(stm, &hg);
    STATSTG st{}; stm->Stat(&st, STATFLAG_NONAME);
    const uint8_t* d = (const uint8_t*)GlobalLock(hg);
    std::wstring out = L"data:image/png;base64," + Base64(d, (size_t)st.cbSize.QuadPart);
    GlobalUnlock(hg);
    return out;
}

static int PhotoOrientation(const std::wstring& path) {
    Com<IPropertyStore> ps;
    if (FAILED(SHGetPropertyStoreFromParsingName(path.c_str(), nullptr, GPS_DEFAULT, IID_IPropertyStore, (void**)&ps))) return 1;
    PROPVARIANT v; PropVariantInit(&v);
    int o = 1;
    if (SUCCEEDED(ps->GetValue(PKEY_Photo_Orientation, &v)) && v.vt == VT_UI2) o = v.uiVal;
    PropVariantClear(&v);
    return o;
}

// Decode with WIC, apply EXIF orientation, downscale to maxDim, return PNG data URL.
static std::wstring WicImage(const std::wstring& path, UINT maxDim, UINT& ow, UINT& oh, std::wstring& fmtName) {
    IWICImagingFactory* f = Wic(); if (!f) return L"";
    Com<IWICBitmapDecoder> dec;
    if (FAILED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) return L"";
    Com<IWICBitmapDecoderInfo> info;
    if (SUCCEEDED(dec->GetDecoderInfo(&info))) {
        wchar_t nm[128]; UINT got = 0;
        if (SUCCEEDED(info->GetFriendlyName(128, nm, &got))) fmtName = nm;
    }
    Com<IWICBitmapFrameDecode> frame; if (FAILED(dec->GetFrame(0, &frame))) return L"";
    UINT w = 0, h = 0; frame->GetSize(&w, &h);
    ow = w; oh = h;
    IWICBitmapSource* cur = frame;
    Com<IWICBitmapScaler> sc;
    if (w > maxDim || h > maxDim) {
        double s = (double)maxDim / std::max(w, h);
        UINT nw = std::max(1u, (UINT)(w * s)), nh = std::max(1u, (UINT)(h * s));
        if (SUCCEEDED(f->CreateBitmapScaler(&sc)) &&
            SUCCEEDED(sc->Initialize(cur, nw, nh, WICBitmapInterpolationModeFant))) cur = sc;
    }
    Com<IWICBitmapFlipRotator> rot;
    int o = PhotoOrientation(path);
    WICBitmapTransformOptions t = WICBitmapTransformRotate0;
    switch (o) {
    case 2: t = WICBitmapTransformFlipHorizontal; break;
    case 3: t = WICBitmapTransformRotate180; break;
    case 4: t = WICBitmapTransformFlipVertical; break;
    case 5: t = (WICBitmapTransformOptions)(WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal); break;
    case 6: t = WICBitmapTransformRotate90; break;
    case 7: t = (WICBitmapTransformOptions)(WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal); break;
    case 8: t = WICBitmapTransformRotate270; break;
    }
    if (t != WICBitmapTransformRotate0 && SUCCEEDED(f->CreateBitmapFlipRotator(&rot)) &&
        SUCCEEDED(rot->Initialize(cur, t))) {
        cur = rot;
        if (o >= 5) std::swap(ow, oh);
    }
    return EncodePng(cur);
}

std::wstring HIconToPng(HICON icon) {
    Com<IWICBitmap> bmp;
    if (!Wic() || FAILED(Wic()->CreateBitmapFromHICON(icon, &bmp))) return L"";
    return EncodePng(bmp);
}

// Shell thumbnail or icon (uses whatever thumbnail providers are installed).
std::wstring ShellImage(const std::wstring& path, int size, bool iconOnly) {
    Com<IShellItemImageFactory> fac;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_IShellItemImageFactory, (void**)&fac))) return L"";
    HBITMAP hb = nullptr;
    SIIGBF fl = iconOnly ? (SIIGBF)(SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK) : (SIIGBF)(SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK);
    if (FAILED(fac->GetImage({size, size}, fl, &hb)) || !hb) return L"";
    std::wstring out;
    Com<IWICBitmap> bmp;
    if (Wic() && SUCCEEDED(Wic()->CreateBitmapFromHBITMAP(hb, nullptr, WICBitmapUsePremultipliedAlpha, &bmp)))
        out = EncodePng(bmp);
    DeleteObject(hb);
    return out;
}

// ------------------------------------------------------------------ archives
static std::wstring FromCodepage(const char* s, int n, UINT cp) {
    int len = MultiByteToWideChar(cp, 0, s, n, nullptr, 0);
    std::wstring w(len, L'\0');
    if (len) MultiByteToWideChar(cp, 0, s, n, &w[0], len);
    return w;
}

static std::wstring ZipList(const std::wstring& path, std::wstring& note) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";
    LARGE_INTEGER sz{}; GetFileSizeEx(h, &sz);
    uint64_t fsize = (uint64_t)sz.QuadPart;
    DWORD tail = (DWORD)std::min<uint64_t>(fsize, 65557);
    std::vector<uint8_t> t(tail);
    std::wstring out;
    if (tail < 22 || !ReadAt(h, fsize - tail, t.data(), tail)) { CloseHandle(h); return L""; }
    long eocd = -1;
    for (long i = (long)tail - 22; i >= 0; i--)
        if (t[i] == 'P' && t[i + 1] == 'K' && t[i + 2] == 5 && t[i + 3] == 6) { eocd = i; break; }
    if (eocd < 0) { CloseHandle(h); return L""; }
    auto u16 = [](const uint8_t* p) { return (uint32_t)(p[0] | (p[1] << 8)); };
    auto u32 = [](const uint8_t* p) { return (uint32_t)(p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24)); };
    auto u64 = [&](const uint8_t* p) { return (uint64_t)u32(p) | ((uint64_t)u32(p + 4) << 32); };
    uint64_t count = u16(&t[eocd + 10]);
    uint64_t cdSize = u32(&t[eocd + 12]);
    uint64_t cdOff = u32(&t[eocd + 16]);
    bool z64 = false;
    // ZIP64 end of central directory locator
    if ((count == 0xFFFF || cdOff == 0xFFFFFFFF) && eocd >= 20 &&
        t[eocd - 20] == 'P' && t[eocd - 19] == 'K' && t[eocd - 18] == 6 && t[eocd - 17] == 7) {
        uint64_t z64Pos = u64(&t[eocd - 20 + 8]);
        uint8_t r[56];
        if (ReadAt(h, z64Pos, r, 56) && u32(r) == 0x06064b50) { count = u64(r + 32); cdSize = u64(r + 40); cdOff = u64(r + 48); z64 = true; }
    }
    // Self-extracting / prefixed archives: adjust by the difference between where the CD ends and the EOCD
    uint64_t eocdPos = fsize - tail + eocd;
    if (!z64 && cdOff + cdSize < eocdPos) cdOff += eocdPos - (cdOff + cdSize);
    // The sizes come from the file: never trust them further than the file itself.
    if (cdOff > fsize || cdSize > fsize - cdOff) { CloseHandle(h); return L""; }
    if (cdSize > 256u * 1024 * 1024) cdSize = 256u * 1024 * 1024;
    std::vector<uint8_t> cd((size_t)cdSize);
    if (!ReadAt(h, cdOff, cd.data(), (DWORD)cdSize)) { CloseHandle(h); return L""; }
    CloseHandle(h);
    out = L"[";
    size_t p = 0, n = 0;
    const size_t kMax = 30000;
    while (p + 46 <= cd.size() && u32(&cd[p]) == 0x02014b50) {
        uint32_t flags = u16(&cd[p + 8]);
        uint32_t method = u16(&cd[p + 10]);
        uint32_t dtime = u16(&cd[p + 12]), ddate = u16(&cd[p + 14]);
        uint64_t csz = u32(&cd[p + 20]), usz = u32(&cd[p + 24]);
        uint32_t nl = u16(&cd[p + 28]), xl = u16(&cd[p + 30]), cl = u16(&cd[p + 32]);
        if (p + 46 + nl > cd.size()) break;
        // zip64 extra field for sizes
        size_t x = p + 46 + nl, xe = std::min(cd.size(), x + xl);
        while (x + 4 <= xe) {
            uint32_t id = u16(&cd[x]), len = u16(&cd[x + 2]);
            if (id == 1) {
                size_t q = x + 4;
                if (usz == 0xFFFFFFFF && q + 8 <= xe) { usz = u64(&cd[q]); q += 8; }
                if (csz == 0xFFFFFFFF && q + 8 <= xe) { csz = u64(&cd[q]); q += 8; }
            }
            x += 4 + len;
        }
        if (n < kMax) {
            std::wstring name = FromCodepage((const char*)&cd[p + 46], nl, (flags & 0x800) ? CP_UTF8 : CP_OEMCP);
            for (auto& c : name) if (c == L'\\') c = L'/';
            int year = 1980 + (ddate >> 9), mon = (ddate >> 5) & 15, day = ddate & 31;
            int hr = dtime >> 11, mi = (dtime >> 5) & 63;
            wchar_t dt[32]; swprintf(dt, 32, L"%04d-%02d-%02d %02d:%02d", year, mon, day, hr, mi);
            if (n) out += L',';
            out += L"[";
            Json::escInto(out, name);
            wchar_t b[96]; swprintf(b, 96, L",%llu,%llu,\"%s\",%d]", (unsigned long long)usz,
                                    (unsigned long long)csz, dt, (flags & 1) ? 1 : 0);
            out += b;
            (void)method;
        }
        n++;
        p += 46 + nl + xl + cl;
    }
    out += L"]";
    if (n > kMax) note = L"Showing first 30,000 of " + std::to_wstring(n) + L" entries";
    return out;
}

static std::wstring TarList(const std::wstring& path, std::wstring& note) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";
    LARGE_INTEGER fsz{}; GetFileSizeEx(h, &fsz);
    const uint64_t fsize = (uint64_t)fsz.QuadPart;
    std::wstring out = L"[";
    uint64_t off = 0; size_t n = 0;
    uint8_t hdr[512];
    std::string longName;
    auto oct = [](const uint8_t* p, int len) {
        uint64_t v = 0;
        if (p[0] & 0x80) { for (int i = 1; i < len; i++) v = (v << 8) | p[i]; return v; }
        for (int i = 0; i < len && p[i]; i++) if (p[i] >= '0' && p[i] <= '7') v = v * 8 + (p[i] - '0');
        return v;
    };
    while (n < 30000 && ReadAt(h, off, hdr, 512)) {
        if (!hdr[0]) break;
        uint64_t size = oct(hdr + 124, 12);
        uint64_t mtime = oct(hdr + 136, 12);
        char type = (char)hdr[156];
        std::string name;
        if (!longName.empty()) { name = longName; longName.clear(); }
        else {
            std::string prefix((const char*)hdr + 345, strnlen((const char*)hdr + 345, 155));
            name.assign((const char*)hdr, strnlen((const char*)hdr, 100));
            if (memcmp(hdr + 257, "ustar", 5) == 0 && !prefix.empty()) name = prefix + "/" + name;
        }
        if (type == 'L') {
            std::vector<char> ln((size_t)std::min<uint64_t>(size, 4096) + 1, 0);
            ReadAt(h, off + 512, ln.data(), (DWORD)std::min<uint64_t>(size, 4096));
            longName = ln.data();
        } else if (type != 'x' && type != 'g') {
            if (type == '5' && (name.empty() || name.back() != '/')) name += '/';
            FILETIME ft; ULARGE_INTEGER u; u.QuadPart = (mtime + 11644473600ULL) * 10000000ULL;
            ft.dwLowDateTime = u.LowPart; ft.dwHighDateTime = u.HighPart;
            SYSTEMTIME st; FileTimeToSystemTime(&ft, &st);
            wchar_t dt[32]; swprintf(dt, 32, L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
            if (n) out += L',';
            out += L"[";
            Json::escInto(out, FromCodepage(name.c_str(), (int)name.size(), CP_UTF8));
            wchar_t b[96]; swprintf(b, 96, L",%llu,%llu,\"%s\",0]", (unsigned long long)size, (unsigned long long)size, dt);
            out += b;
            n++;
        }
        // `size` comes from the file. An entry cannot be larger than what is left of the archive;
        // without this check a huge value wraps `off` back to an earlier header and never ends.
        if (size > fsize - off) break;
        off += 512 + ((size + 511) / 512) * 512;
    }
    CloseHandle(h);
    out += L"]";
    if (n >= 30000) note = L"Showing first 30,000 entries";
    return out;
}

// ------------------------------------------------------------------ PE
static std::wstring PeInfo(const std::wstring& path) {
    Json j;
    DWORD dummy = 0, vsz = GetFileVersionInfoSizeW(path.c_str(), &dummy);
    if (vsz) {
        std::vector<uint8_t> v(vsz);
        if (GetFileVersionInfoW(path.c_str(), 0, vsz, v.data())) {
            struct LC { WORD lang, cp; } *lc = nullptr; UINT len = 0;
            if (VerQueryValueW(v.data(), L"\\VarFileInfo\\Translation", (void**)&lc, &len) && len >= 4) {
                const wchar_t* keys[] = {L"FileDescription", L"CompanyName", L"ProductName", L"FileVersion",
                                         L"ProductVersion", L"LegalCopyright", L"OriginalFilename", L"InternalName"};
                for (auto k : keys) {
                    wchar_t q[128]; swprintf(q, 128, L"\\StringFileInfo\\%04x%04x\\%s", lc->lang, lc->cp, k);
                    wchar_t* val = nullptr; UINT vl = 0;
                    if (VerQueryValueW(v.data(), q, (void**)&val, &vl) && vl > 1) j.str(k, std::wstring(val));
                }
            }
        }
    }
    std::vector<uint8_t> b; uint64_t fsz = 0;
    if (ReadHead(path, 4096, b, &fsz) && b.size() > 0x40 && b[0] == 'M' && b[1] == 'Z') {
        // 64-bit so that an offset near 4 GB cannot wrap around the bounds check.
        const uint64_t peOff = *(uint32_t*)&b[0x3C];
        const uint32_t pe = (uint32_t)peOff;
        if (peOff + 24 + 96 < b.size() && memcmp(&b[pe], "PE\0\0", 4) == 0) {
            uint16_t machine = *(uint16_t*)&b[pe + 4];
            uint32_t ts = *(uint32_t*)&b[pe + 8];
            uint16_t chars = *(uint16_t*)&b[pe + 22];
            uint16_t magic = *(uint16_t*)&b[pe + 24];
            const wchar_t* m = machine == 0x8664 ? L"x64" : machine == 0x14c ? L"x86" : machine == 0xAA64 ? L"ARM64" :
                               machine == 0x1c4 ? L"ARM" : L"Unknown";
            j.str(L"Machine", m);
            uint32_t opt = pe + 24;
            bool pe32p = magic == 0x20b;
            uint16_t subsys = *(uint16_t*)&b[opt + 68];
            const wchar_t* ss = subsys == 2 ? L"Windows GUI" : subsys == 3 ? L"Console" : subsys == 1 ? L"Native" :
                                subsys == 10 ? L"EFI application" : subsys == 11 || subsys == 12 ? L"EFI driver" : L"Other";
            j.str(L"Subsystem", ss);
            j.str(L"Type", (chars & 0x2000) ? L"DLL" : L"Executable");
            uint32_t dirBase = opt + (pe32p ? 112 : 96);
            if (dirBase + 15 * 8 <= b.size()) {
                uint32_t secSize = *(uint32_t*)&b[dirBase + 4 * 8 + 4];
                uint32_t clrSize = *(uint32_t*)&b[dirBase + 14 * 8 + 4];
                j.boolean(L"signed", secSize != 0);
                j.boolean(L"dotnet", clrSize != 0);
            }
            if (ts && ts != 0xFFFFFFFF && ts > 631152000 /*1990*/ && ts < 2208988800u) {
                FILETIME ft; ULARGE_INTEGER u; u.QuadPart = ((uint64_t)ts + 11644473600ULL) * 10000000ULL;
                ft.dwLowDateTime = u.LowPart; ft.dwHighDateTime = u.HighPart;
                SYSTEMTIME st; FileTimeToSystemTime(&ft, &st);
                wchar_t d[32]; swprintf(d, 32, L"%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
                j.str(L"Linked", d);
            }
        }
    }
    return j.done();
}

// ------------------------------------------------------------------ media tags
static std::wstring PropString(IPropertyStore* ps, REFPROPERTYKEY k) {
    PROPVARIANT v; PropVariantInit(&v);
    std::wstring s;
    if (SUCCEEDED(ps->GetValue(k, &v)) && v.vt != VT_EMPTY) {
        PWSTR str = nullptr;
        if (SUCCEEDED(PropVariantToStringAlloc(v, &str)) && str) { s = str; CoTaskMemFree(str); }
    }
    PropVariantClear(&v);
    return s;
}

static void AudioTags(const std::wstring& path, Json& j) {
    Com<IPropertyStore> ps;
    if (FAILED(SHGetPropertyStoreFromParsingName(path.c_str(), nullptr, GPS_DEFAULT, IID_IPropertyStore, (void**)&ps))) return;
    std::wstring t = PropString(ps, PKEY_Title), a = PropString(ps, PKEY_Music_Artist),
                 al = PropString(ps, PKEY_Music_AlbumTitle), y = PropString(ps, PKEY_Media_Year),
                 g = PropString(ps, PKEY_Music_Genre), br = PropString(ps, PKEY_Audio_EncodingBitrate);
    for (auto& c : a) if (c == L';') c = L',';
    if (!t.empty()) j.str(L"title", t);
    if (!a.empty()) j.str(L"artist", a);
    if (!al.empty()) j.str(L"album", al);
    if (!y.empty() && y != L"0") j.str(L"year", y);
    if (!g.empty()) j.str(L"genre", g);
    if (!br.empty()) j.str(L"bitrate", br);
}

// ------------------------------------------------------------------ main entry
static std::wstring ExtOf(const std::wstring& path) {
    const wchar_t* e = PathFindExtensionW(path.c_str());
    std::wstring s = (e && *e) ? e + 1 : L"";
    for (auto& c : s) c = towlower(c);
    return s;
}

std::wstring BuildPreviewMessage(const std::wstring& path, const std::wstring& url, const std::wstring& theme) {
    Json j;
    j.str(L"type", L"show");
    std::wstring name = PathFindFileNameW(path.c_str());
    std::wstring ext = ExtOf(path);
    j.str(L"name", name).str(L"path", path).str(L"ext", ext).str(L"url", url).str(L"theme", theme);

    WIN32_FILE_ATTRIBUTE_DATA fa{};
    uint64_t size = 0;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) {
        size = ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        ULARGE_INTEGER u; u.LowPart = fa.ftLastWriteTime.dwLowDateTime; u.HighPart = fa.ftLastWriteTime.dwHighDateTime;
        j.num(L"mtime", (double)((u.QuadPart - 116444736000000000ULL) / 10000ULL));
    } else {
        j.str(L"kind", L"error").str(L"error", L"The file could not be opened.");
        return j.done();
    }
    j.num(L"size", (double)size);
    if (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        j.str(L"kind", L"folder").boolean(L"everything", EverythingAvailable());
        j.raw(L"listing", FolderListingJson(path, L"listing"));
        return j.done();
    }

    const FileType* ft = FindFileType(ext.c_str());
    Kind kind = ft ? ft->kind : Kind::Binary;
    std::string lang = ft ? ft->lang : "";
    // Some extensions are ambiguous (e.g. .ts can be TypeScript or MPEG-TS, .obj can be text).
    std::vector<uint8_t> head;
    bool textual = kind == Kind::Code || kind == Kind::Text || kind == Kind::Markdown || kind == Kind::Html ||
                   kind == Kind::Svg || kind == Kind::Json || kind == Kind::Csv;
    if (textual || kind == Kind::Binary) {
        ReadHead(path, textual ? kMaxText : kMaxHex, head);
        bool bin = LooksBinary(head);
        if (textual && bin) { kind = Kind::Binary; if (head.size() > kMaxHex) head.resize(kMaxHex); }
        else if (kind == Kind::Binary && !bin && size > 0 && size <= kMaxText) {
            kind = Kind::Text; lang = "plaintext";
            ReadHead(path, kMaxText, head);
        }
    }

    switch (kind) {
    case Kind::Code: case Kind::Text: case Kind::Markdown: case Kind::Html: case Kind::Svg:
    case Kind::Json: case Kind::Csv: {
        static const wchar_t* names[] = {L"code", L"text", L"markdown", L"html", L"svg", L"json", L"csv"};
        j.str(L"kind", names[(int)kind]);
        j.str(L"lang", lang.c_str());
        bool truncated = size > head.size();
        std::wstring enc;
        std::wstring text = DecodeText(head, truncated, enc);
        j.str(L"encoding", enc).str(L"eol", LineEndingName(text)).boolean(L"truncated", truncated);
        j.str(L"text", text);
        break;
    }
    case Kind::Image: j.str(L"kind", L"image"); break;
    case Kind::WicImage: {
        UINT w = 0, h = 0; std::wstring fmt;
        std::wstring data = WicImage(path, 2560, w, h, fmt);
        if (data.empty()) {
            data = ShellImage(path, 1600, false);
            if (!data.empty()) j.boolean(L"thumbnailOnly", true);
        }
        if (data.empty()) {
            j.str(L"kind", L"binary").str(L"icon", ShellImage(path, 256, true));
            j.str(L"note", L"No image decoder for this format is installed.");
            std::vector<uint8_t> b; ReadHead(path, kMaxHex, b); j.str(L"hex", Base64(b.data(), b.size()));
        } else {
            j.str(L"kind", L"image").str(L"src", data).str(L"format", fmt);
            if (w) j.num(L"width", w).num(L"height", h);
        }
        break;
    }
    case Kind::Video: j.str(L"kind", L"video"); break;   // no poster: thumbnail extraction is slow, the first frame is fast
    case Kind::Audio:
        j.str(L"kind", L"audio");
        AudioTags(path, j);
        j.str(L"art", ShellImage(path, 384, false));
        break;
    case Kind::Pdf: j.str(L"kind", L"pdf"); break;
    case Kind::Font: {
        j.str(L"kind", L"font");
        Com<IPropertyStore> ps;
        if (SUCCEEDED(SHGetPropertyStoreFromParsingName(path.c_str(), nullptr, GPS_DEFAULT, IID_IPropertyStore, (void**)&ps))) {
            std::wstring t = PropString(ps, PKEY_Title);
            if (!t.empty()) j.str(L"title", t);
        }
        break;
    }
    case Kind::Zip: case Kind::Tar: {
        std::wstring note;
        std::wstring list = kind == Kind::Zip ? ZipList(path, note) : TarList(path, note);
        j.str(L"icon", ShellImage(path, 256, true));
        if (list.empty()) {
            j.str(L"kind", L"binary").str(L"note", L"This archive could not be read.");
            std::vector<uint8_t> b; ReadHead(path, kMaxHex, b); j.str(L"hex", Base64(b.data(), b.size()));
        } else {
            j.str(L"kind", L"archive").raw(L"entries", list);
            if (!note.empty()) j.str(L"note", note);
        }
        break;
    }
    case Kind::Pe: {
        j.str(L"kind", L"pe").raw(L"pe", PeInfo(path)).str(L"icon", ShellImage(path, 256, true));
        std::vector<uint8_t> b; ReadHead(path, kMaxHex, b); j.str(L"hex", Base64(b.data(), b.size()));
        break;
    }
    default: {
        j.str(L"kind", L"binary").str(L"icon", ShellImage(path, 256, true));
        std::wstring thumb = ShellImage(path, 768, false);
        if (!thumb.empty()) j.str(L"thumb", thumb);
        j.str(L"hex", Base64(head.data(), head.size()));
        break;
    }
    }
    return j.done();
}
