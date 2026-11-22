#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <cstdint>

// Builds the JSON "show" message describing a file for the web viewer.
// url: the https://file.preview/... URL the viewer can stream the file from.
std::wstring BuildPreviewMessage(const std::wstring& path, const std::wstring& url, const std::wstring& theme);
std::wstring ShellImage(const std::wstring& path, int size, bool iconOnly);
std::wstring HIconToPng(HICON icon);
bool LooksBinary(const std::vector<uint8_t>& b);
