#pragma once

#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

namespace ErrorLogCore {

inline constexpr std::uintmax_t kDefaultMaxErrorLogSizeBytes = 1024ULL * 1024ULL; // 1 MB 轮转上限

inline std::string SanitizeLogMessage(std::string_view message) {
    std::string sanitized;
    sanitized.reserve(message.size());
    for (size_t i = 0; i < message.size(); ++i) {
        const char ch = message[i];
        if (ch == '\r') {
            if (i + 1 < message.size() && message[i + 1] == '\n') {
                ++i;
            }
            sanitized.push_back(' ');
        } else if (ch == '\n') {
            sanitized.push_back(' ');
        } else {
            sanitized.push_back(ch);
        }
    }
    return sanitized;
}

inline std::filesystem::path MakeBackupLogPath(const std::filesystem::path& logPath) {
    std::filesystem::path backupPath = logPath;
    backupPath += ".1";
    return backupPath;
}

inline bool RotateLogIfNeeded(
    const std::filesystem::path& logPath,
    std::uintmax_t maxSizeBytes = kDefaultMaxErrorLogSizeBytes) noexcept {
    if (logPath.empty()) {
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::exists(logPath, ec) || ec) {
        return false;
    }

    const std::uintmax_t fileSize = std::filesystem::file_size(logPath, ec);
    if (ec || fileSize < maxSizeBytes) {
        return false;
    }

    const std::filesystem::path backupPath = MakeBackupLogPath(logPath);
    std::filesystem::remove(backupPath, ec);
    ec.clear();

    std::filesystem::rename(logPath, backupPath, ec);
    return !ec;
}

inline std::string FormatErrorLogLine(
    std::string_view message,
    std::chrono::system_clock::time_point now = std::chrono::system_clock::now()) {
    const auto secs = std::chrono::floor<std::chrono::seconds>(now);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - secs).count();
    const std::time_t tt = std::chrono::system_clock::to_time_t(secs);
    std::tm localTm{};
#ifdef _WIN32
    localtime_s(&localTm, &tt);
#else
    localtime_r(&tt, &localTm);
#endif
    std::ostringstream out;
    out << '[' << std::put_time(&localTm, "%Y-%m-%d %H:%M:%S")
        << '.' << std::setfill('0') << std::setw(3) << ms
        << "] [ERROR] " << SanitizeLogMessage(message) << '\n';
    return out.str();
}

inline bool WriteErrorEntry(
    const std::filesystem::path& logPath,
    std::string_view message,
    std::uintmax_t maxSizeBytes = kDefaultMaxErrorLogSizeBytes,
    std::chrono::system_clock::time_point now = std::chrono::system_clock::now()) noexcept {
    if (logPath.empty()) {
        return false;
    }

    RotateLogIfNeeded(logPath, maxSizeBytes);

    try {
        const std::string line = FormatErrorLogLine(message, now);
        std::ofstream logFile(logPath, std::ios::binary | std::ios::app);
        if (!logFile.is_open()) {
            return false;
        }
        logFile.write(line.data(), static_cast<std::streamsize>(line.size()));
        logFile.flush();
        return static_cast<bool>(logFile);
    } catch (...) {
        return false;
    }
}

} // namespace ErrorLogCore
