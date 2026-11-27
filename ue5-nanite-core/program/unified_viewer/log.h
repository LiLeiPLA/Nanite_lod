#pragma once
#include <vector>
#include <string>
#include <fmt/core.h>

inline std::vector<std::string> g_log_entries;
constexpr u32 g_max_log_entries = 200;

inline void log_add(const char* msg) {
    fmt::print("{}", msg);
    g_log_entries.push_back(msg);
    if (g_log_entries.size() > g_max_log_entries) {
        g_log_entries.erase(g_log_entries.begin());
    }
}

template<typename... Args>
inline void log_add(fmt::format_string<Args...> fmt_str, Args&&... args) {
    auto msg = fmt::format(fmt_str, std::forward<Args>(args)...);
    log_add(msg.c_str());
}

inline void log_clear() {
    g_log_entries.clear();
}
