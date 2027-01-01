#pragma once

#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>

namespace rt {

enum class LogLevel : uint8_t {
    Info = 0,
    Warn = 1,
    Error = 2
};

namespace detail {

struct LogState {
    std::mutex mu;
    std::FILE* file = nullptr;
    std::string path;
    std::string recent_errors;

    ~LogState() noexcept {
        if (file) {
            std::fclose(file);
            file = nullptr;
        }
    }
};

inline LogState& log_state() noexcept {
    static LogState state;
    return state;
}

inline constexpr const char* level_name(LogLevel lv) noexcept {
    switch (lv) {
        case LogLevel::Info:  return "INFO";
        case LogLevel::Warn:  return "WARN";
        case LogLevel::Error: return "ERROR";
    }
    return "INFO";
}

inline void open_log_locked(LogState& st, const std::filesystem::path& p) noexcept {
    std::error_code ec;
    if (p.has_parent_path()) {
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::FILE* f = std::fopen(p.string().c_str(), "wb");
    if (f) {
        if (st.file) {
            std::fclose(st.file);
        }
        st.file = f;
        st.path = p.string();
    }
}

} // namespace detail

inline void log_write(LogLevel level, std::string_view tag, std::string_view msg) {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;
    const std::time_t now_t = system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &now_t);
#else
    localtime_r(&now_t, &tm_buf);
#endif

    char prefix[128]{};
    std::snprintf(prefix, sizeof(prefix), "[%02d:%02d:%02d.%03d][%s][%.*s] ",
                  tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec,
                  static_cast<int>(ms.count()),
                  detail::level_name(level),
                  static_cast<int>(tag.size()), tag.data());

    std::string line;
    line.reserve(std::char_traits<char>::length(prefix) + msg.size() + 2u);
    line += prefix;
    line += msg;
    if (line.empty() || line.back() != '\n') {
        line.push_back('\n');
    }

    auto& st = detail::log_state();
    std::lock_guard<std::mutex> lock(st.mu);
    std::fwrite(line.data(), 1u, line.size(), stderr);
    std::fflush(stderr);
    if (st.file) {
        std::fwrite(line.data(), 1u, line.size(), st.file);
        std::fflush(st.file);
    }
    if (level == LogLevel::Error) {
        constexpr size_t kMaxRecent = 4096u;
        st.recent_errors += line;
        if (st.recent_errors.size() > kMaxRecent) {
            st.recent_errors.erase(0u, st.recent_errors.size() - kMaxRecent);
        }
    }
}

inline std::string log_init(std::string_view path = "raytracer.log") {
    std::string active_path;
    {
        auto& st = detail::log_state();
        std::lock_guard<std::mutex> lock(st.mu);
        st.recent_errors.clear();
        const std::filesystem::path primary(path.empty() ? std::string_view("raytracer.log") : path);
        detail::open_log_locked(st, primary);
        if (!st.file) {
            std::error_code ec;
            const auto fallback = std::filesystem::temp_directory_path(ec) / "raytracer.log";
            detail::open_log_locked(st, fallback);
        }
        active_path = st.path;
    }
    if (!active_path.empty()) {
        log_write(LogLevel::Info, "log", std::string("Logging initialized: ") + active_path);
    } else {
        log_write(LogLevel::Warn, "log", "Failed to open log file; stderr only");
    }
    return active_path;
}

[[nodiscard]] inline std::string log_path() {
    auto& st = detail::log_state();
    std::lock_guard<std::mutex> lock(st.mu);
    return st.path;
}

[[nodiscard]] inline std::string log_recent_errors(size_t max_chars = 1200u) {
    auto& st = detail::log_state();
    std::lock_guard<std::mutex> lock(st.mu);
    if (st.recent_errors.size() <= max_chars) {
        return st.recent_errors;
    }
    return st.recent_errors.substr(st.recent_errors.size() - max_chars);
}

inline void log_info(std::string_view tag, std::string_view msg) {
    log_write(LogLevel::Info, tag, msg);
}

inline void log_warn(std::string_view tag, std::string_view msg) {
    log_write(LogLevel::Warn, tag, msg);
}

inline void log_error(std::string_view tag, std::string_view msg) {
    log_write(LogLevel::Error, tag, msg);
}

inline void log_fmt(LogLevel level, std::string_view tag, const char* fmt, ...) {
    char stack_buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    const int needed = std::vsnprintf(stack_buf, sizeof(stack_buf), fmt, ap);
    va_end(ap);
    if (needed < 0) {
        va_end(ap2);
        return;
    }
    if (static_cast<size_t>(needed) < sizeof(stack_buf)) {
        va_end(ap2);
        log_write(level, tag, std::string_view(stack_buf, static_cast<size_t>(needed)));
        return;
    }
    std::string heap_buf(static_cast<size_t>(needed) + 1u, '\0');
    std::vsnprintf(heap_buf.data(), heap_buf.size(), fmt, ap2);
    va_end(ap2);
    heap_buf.resize(static_cast<size_t>(needed));
    log_write(level, tag, heap_buf);
}

} // namespace rt
