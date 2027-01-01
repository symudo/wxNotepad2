#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

inline int CompareSemVerUtf8(std::string_view latestRaw, std::string_view currentRaw) {
    auto isAsciiSpace = [](char ch) -> bool {
        return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\v' || ch == '\f';
    };

    auto parseVer = [&](std::string_view s) -> std::array<int, 3> {
        size_t start = 0;
        while (start < s.size() && isAsciiSpace(s[start])) {
            ++start;
        }
        size_t end = s.size();
        while (end > start && isAsciiSpace(s[end - 1])) {
            --end;
        }
        s = s.substr(start, end - start);

        if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) {
            s.remove_prefix(1);
        }

        std::array<int, 3> parts = { 0, 0, 0 };
        size_t idx = 0;
        long val = 0;
        bool inDigit = false;
        for (size_t i = 0; i < s.size() && idx < 3; ++i) {
            char ch = s[i];
            if (ch >= '0' && ch <= '9') {
                val = val * 10 + static_cast<long>(ch - '0');
                inDigit = true;
            } else if (ch == '.') {
                parts[idx++] = static_cast<int>(val);
                val = 0;
                inDigit = false;
            } else {
                break;
            }
        }
        if (inDigit && idx < 3) {
            parts[idx] = static_cast<int>(val);
        }
        return parts;
    };

    auto vLatest = parseVer(latestRaw);
    auto vCurrent = parseVer(currentRaw);
    for (size_t i = 0; i < 3; ++i) {
        if (vLatest[i] != vCurrent[i]) {
            return vLatest[i] > vCurrent[i] ? 1 : -1;
        }
    }
    return 0;
}

inline std::string BuildFts5QueryUtf8(std::string_view rawInput) {
    std::string result;
    std::string token;

    auto flushToken = [&]() {
        if (token.empty()) return;
        if (!result.empty()) {
            result.push_back(' ');
        }
        result.push_back('"');
        for (char c : token) {
            if (c == '"') {
                result.append("\"\"");
            } else {
                result.push_back(c);
            }
        }
        result.push_back('"');
        token.clear();
    };

    for (char ch : rawInput) {
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            flushToken();
        } else {
            token.push_back(ch);
        }
    }
    flushToken();
    return result;
}
