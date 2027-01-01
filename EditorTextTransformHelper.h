#pragma once
#ifndef _EDITORTEXTTRANSFORMHELPER_H_
#define _EDITORTEXTTRANSFORMHELPER_H_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace EditorTextTransformHelper {

inline bool IsAsciiWhitespace(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

inline bool IsAsciiWordChar(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

inline std::string_view TrimAsciiWhitespace(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && IsAsciiWhitespace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && IsAsciiWhitespace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return sv.substr(start, end - start);
}

inline bool IsLineBlank(std::string_view line) {
    return TrimAsciiWhitespace(line).empty();
}

inline std::string_view DetectPreferredEol(std::string_view text) {
    return (text.find("\r\n") != std::string_view::npos) ? "\r\n" : "\n";
}

// Splits text on "\r\n", "\r", or "\n", matching:
//   normalized.Replace("\r\n", "\n"); normalized.Replace("\r", "\n"); wxSplit(normalized, '\n', '\0');
inline std::vector<std::string_view> SplitNormalizedLines(std::string_view text) {
    std::vector<std::string_view> lines;
    if (text.empty()) {
        return lines;
    }
    size_t start = 0;
    const size_t n = text.size();
    for (size_t i = 0; i < n; ) {
        if (text[i] == '\r') {
            lines.push_back(text.substr(start, i - start));
            if (i + 1 < n && text[i + 1] == '\n') {
                i += 2;
            } else {
                i += 1;
            }
            start = i;
        } else if (text[i] == '\n') {
            lines.push_back(text.substr(start, i - start));
            i += 1;
            start = i;
        } else {
            ++i;
        }
    }
    lines.push_back(text.substr(start));
    return lines;
}

inline std::string TrimLines(std::string_view text) {
    const std::string_view eol = DetectPreferredEol(text);
    const auto lines = SplitNormalizedLines(text);
    std::string result;
    result.reserve(text.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) {
            result.append(eol);
        }
        result.append(TrimAsciiWhitespace(lines[i]));
    }
    return result;
}

inline std::string CollapseEmptyLines(std::string_view text) {
    const std::string_view eol = DetectPreferredEol(text);
    const auto lines = SplitNormalizedLines(text);
    std::string result;
    result.reserve(text.size());
    bool prevEmpty = false;
    bool firstOut = true;
    for (const std::string_view line : lines) {
        const bool isEmpty = IsLineBlank(line);
        if (isEmpty && prevEmpty) {
            continue;
        }
        if (!firstOut) {
            result.append(eol);
        }
        if (!isEmpty) {
            result.append(line);
        }
        firstOut = false;
        prevEmpty = isEmpty;
    }
    return result;
}

inline std::string JoinLines(std::string_view text) {
    const auto lines = SplitNormalizedLines(text);
    std::string result;
    result.reserve(text.size());
    for (const std::string_view rawLine : lines) {
        const std::string_view line = TrimAsciiWhitespace(rawLine);
        if (line.empty()) {
            continue;
        }
        if (!result.empty()) {
            const unsigned char lastCh = static_cast<unsigned char>(result.back());
            const unsigned char firstCh = static_cast<unsigned char>(line.front());
            // Insert space between adjacent ASCII word characters; CJK joins seamlessly.
            if (IsAsciiWordChar(lastCh) && IsAsciiWordChar(firstCh)) {
                result.push_back(' ');
            }
        }
        result.append(line);
    }
    return result;
}

inline std::string RemoveEmptyLines(std::string_view text) {
    const std::string_view eol = DetectPreferredEol(text);
    const auto lines = SplitNormalizedLines(text);
    std::string result;
    result.reserve(text.size());
    bool firstOut = true;
    for (const std::string_view line : lines) {
        if (IsLineBlank(line)) {
            continue;
        }
        if (!firstOut) {
            result.append(eol);
        }
        result.append(line);
        firstOut = false;
    }
    return result;
}

} // namespace EditorTextTransformHelper

#endif // _EDITORTEXTTRANSFORMHELPER_H_
