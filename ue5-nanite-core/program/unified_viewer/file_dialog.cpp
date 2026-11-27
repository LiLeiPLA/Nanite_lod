#include "file_dialog.h"

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>

static std::wstring to_wide(const char* s) {
    int len = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring result(len - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &result[0], len);
    return result;
}

std::string open_file_dialog(const char* filter_name, const char* filter_pattern, const char* title) {
    // Build filter string with double null termination
    std::wstring wname = to_wide(filter_name);
    std::wstring wpattern = to_wide(filter_pattern);
    std::wstring filter = wname + L'\0' + wpattern + L'\0';

    std::wstring wtitle = to_wide(title);
    std::wstring def_ext = to_wide(filter_pattern + 1); // skip the *

    // Default to documents directory
    wchar_t filepath[MAX_PATH] = {0};
    SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, filepath);

    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = filepath;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = wtitle.c_str();
    ofn.lpstrDefExt = def_ext.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;

    if (GetOpenFileNameW(&ofn)) {
        int len = WideCharToMultiByte(CP_UTF8, 0, filepath, -1, nullptr, 0, nullptr, nullptr);
        std::string result(len, '\0');
        WideCharToMultiByte(CP_UTF8, 0, filepath, -1, result.data(), len, nullptr, nullptr);
        result.resize(static_cast<size_t>(len - 1));
        return result;
    }

    return {};
}

#else
std::string open_file_dialog(const char*, const char*, const char*, void*) {
    return {};
}
#endif
