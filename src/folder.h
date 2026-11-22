#pragma once
#include <windows.h>
#include <string>
#include <functional>

// {"type":type,"path":...,"items":[[name,dir,isDir,size,mtimeMs,hidden],...],"icons":{key:dataUrl}}
std::wstring FolderListingJson(const std::wstring& path, const wchar_t* type);
bool EverythingAvailable();
bool EverythingQuery(const std::wstring& search, const std::wstring& root, bool relative, DWORD maxResults,
                     std::function<void(std::wstring)> done);
void OpenPath(const std::wstring& path);
bool ShowShellContextMenu(HWND owner, const std::wstring& path);   // true if a command ran
struct IContextMenu3;
extern IContextMenu3* g_activeMenu3;
