#pragma once
#include <string>

// Opens a native file open dialog. Returns empty string if cancelled.
std::string open_file_dialog(const char* filter_name, const char* filter_pattern,
                             const char* title = "Select File");
