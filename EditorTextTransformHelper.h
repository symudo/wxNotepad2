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

inline bool IsUnicodeWhitespace(char32_t cp) {
    if (cp <= 0x20) {
        return cp == 0x20 || (cp >= 0x09 && cp <= 0x0D);
    }
    return cp == 0x0085 || cp == 0x00A0 || cp == 0x1680 ||
           (cp >= 0x2000 && cp <= 0x200A) ||
           cp == 0x2028 || cp == 0x2029 || cp == 0x202F ||
           cp == 0x205F || cp == 0x3000;
}

inline bool IsAsciiWordChar(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

inline size_t LeadingWhitespaceBytes(std::string_view sv, size_t pos) {
    const unsigned char b0 = static_cast<unsigned char>(sv[pos]);
    if (b0 < 0x80) {
        return IsAsciiWhitespace(b0) ? 1 : 0;
    }
    if ((b0 & 0xE0) == 0xC0 && pos + 1 < sv.size()) {
        const unsigned char b1 = static_cast<unsigned char>(sv[pos + 1]);
        if ((b1 & 0xC0) == 0x80) {
            const char32_t cp = (static_cast<char32_t>(b0 & 0x1F) << 6) |
                                static_cast<char32_t>(b1 & 0x3F);
            return (cp >= 0x80 && IsUnicodeWhitespace(cp)) ? 2 : 0;
        }
    } else if ((b0 & 0xF0) == 0xE0 && pos + 2 < sv.size()) {
        const unsigned char b1 = static_cast<unsigned char>(sv[pos + 1]);
        const unsigned char b2 = static_cast<unsigned char>(sv[pos + 2]);
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80) {
            const char32_t cp = (static_cast<char32_t>(b0 & 0x0F) << 12) |
                                (static_cast<char32_t>(b1 & 0x3F) << 6) |
                                static_cast<char32_t>(b2 & 0x3F);
            return (cp >= 0x0800 && IsUnicodeWhitespace(cp)) ? 3 : 0;
        }
    }
    return 0;
}

inline size_t TrailingWhitespaceBytes(std::string_view sv, size_t start, size_t end) {
    const unsigned char last = static_cast<unsigned char>(sv[end - 1]);
    if (last < 0x80) {
        return IsAsciiWhitespace(last) ? 1 : 0;
    }
    if ((last & 0xC0) != 0x80) {
        return 0;
    }
    if (end - start >= 2) {
        const unsigned char b0 = static_cast<unsigned char>(sv[end - 2]);
        if ((b0 & 0xE0) == 0xC0) {
            const char32_t cp = (static_cast<char32_t>(b0 & 0x1F) << 6) |
                                static_cast<char32_t>(last & 0x3F);
            return (cp >= 0x80 && IsUnicodeWhitespace(cp)) ? 2 : 0;
        }
    }
    if (end - start >= 3) {
        const unsigned char b0 = static_cast<unsigned char>(sv[end - 3]);
        const unsigned char b1 = static_cast<unsigned char>(sv[end - 2]);
        if ((b0 & 0xF0) == 0xE0 && (b1 & 0xC0) == 0x80) {
            const char32_t cp = (static_cast<char32_t>(b0 & 0x0F) << 12) |
                                (static_cast<char32_t>(b1 & 0x3F) << 6) |
                                static_cast<char32_t>(last & 0x3F);
            return (cp >= 0x0800 && IsUnicodeWhitespace(cp)) ? 3 : 0;
        }
    }
    return 0;
}

inline std::string_view TrimWhitespace(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size()) {
        const size_t step = LeadingWhitespaceBytes(sv, start);
        if (step == 0) {
            break;
        }
        start += step;
    }
    size_t end = sv.size();
    while (end > start) {
        const size_t step = TrailingWhitespaceBytes(sv, start, end);
        if (step == 0) {
            break;
        }
        end -= step;
    }
    return sv.substr(start, end - start);
}

inline bool IsLineBlank(std::string_view line) {
    return TrimWhitespace(line).empty();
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
        result.append(TrimWhitespace(lines[i]));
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
        const std::string_view line = TrimWhitespace(rawLine);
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
