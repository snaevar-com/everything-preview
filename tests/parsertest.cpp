// Parser test: runs the native extraction code (no WebView, no window) over each file and prints
// what the viewer would be told. It must return for every input, however malformed.
// usage: parsertest.exe file...     (tests/make_crafted.py writes hostile inputs to tests/crafted)
#include <windows.h>
#include <shlwapi.h>
#include <string>
#include <cstdio>
#include "../src/content.h"

static std::wstring Field(const std::wstring& json, const wchar_t* key) {
    std::wstring k = std::wstring(L"\"") + key + L"\":";
    size_t p = json.find(k);
    if (p == std::wstring::npos) return L"-";
    p += k.size();
    size_t e = p;
    if (json[p] == L'"') { e = json.find(L'"', p + 1); return json.substr(p + 1, e - p - 1); }
    if (json[p] == L'[') {   // print the start of an array
        return json.substr(p, 70);
    }
    e = json.find_first_of(L",}", p);
    return json.substr(p, e - p);
}

int wmain(int argc, wchar_t** argv) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    for (int i = 1; i < argc; i++) {
        std::wstring msg = BuildPreviewMessage(argv[i], L"https://file.preview/x", L"light");
        wprintf(L"%-22ls kind=%-8ls note=%ls entries=%ls pe=%ls\n", PathFindFileNameW(argv[i]), Field(msg, L"kind").c_str(),
                Field(msg, L"note").c_str(), Field(msg, L"entries").c_str(), Field(msg, L"Machine").c_str());
        fflush(stdout);
    }
    return 0;
}
