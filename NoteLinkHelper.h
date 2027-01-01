#pragma once
#ifndef _NOTELINKHELPER_H_
#define _NOTELINKHELPER_H_

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace NoteLinkHelper {

enum class NoteLinkKind {
    WikiLink,
    NoteUri
};

struct ParsedNoteLink {
    NoteLinkKind kind = NoteLinkKind::WikiLink;
    size_t byteStart = 0;
    size_t byteLength = 0;
    int targetPathId = 0;       // > 0 for note://<path_id>, 0 for wikilink
    std::string targetTitle;    // trimmed target note title for wikilink
    std::string alias;          // optional display alias after '|'
    std::string rawText;        // exact matched token
};

struct WikiLinkTrigger {
    size_t openBracketOffset = 0; // UTF-8 byte offset of first '[' within the line
    std::string query;            // text typed after "[[" up to caret
};

struct TextEditSpan {
    size_t byteStart = 0;
    size_t oldByteLen = 0;
    size_t newByteLen = 0;
};

struct RenameRewriteResult {
    std::string content;
    std::vector<TextEditSpan> edits;
    size_t replacementCount = 0;
};

constexpr int32_t kStyleBlobV2Magic = -2;
constexpr uint32_t kMaxStylePos = 0x0FFFFFFFu;

inline std::string_view TrimAsciiSpaces(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && (sv[start] == ' ' || sv[start] == '\t')) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && (sv[end - 1] == ' ' || sv[end - 1] == '\t')) {
        --end;
    }
    return sv.substr(start, end - start);
}

inline bool IsAsciiAlphaNumOrUnderscore(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

inline bool StartsWithNoteSchemeCI(std::string_view text, size_t pos) {
    if (pos + 7 > text.size()) {
        return false;
    }
    auto lower = [](unsigned char c) -> char {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c);
    };
    return lower(static_cast<unsigned char>(text[pos])) == 'n' &&
           lower(static_cast<unsigned char>(text[pos + 1])) == 'o' &&
           lower(static_cast<unsigned char>(text[pos + 2])) == 't' &&
           lower(static_cast<unsigned char>(text[pos + 3])) == 'e' &&
           text[pos + 4] == ':' &&
           text[pos + 5] == '/' &&
           text[pos + 6] == '/';
}

inline std::vector<ParsedNoteLink> ParseNoteLinks(std::string_view utf8Text) {
    std::vector<ParsedNoteLink> results;
    const size_t n = utf8Text.size();
    size_t i = 0;

    while (i < n) {
        // 1. Wikilink: [[Note Title]] or [[Note Title|Alias]]
        if (i + 1 < n && utf8Text[i] == '[' && utf8Text[i + 1] == '[') {
            // If there are 3+ consecutive '[', advance to the inner "[["
            if (i + 2 < n && utf8Text[i + 2] == '[') {
                ++i;
                continue;
            }
            size_t j = i + 2;
            bool closed = false;
            bool invalid = false;
            while (j < n) {
                char c = utf8Text[j];
                if (c == '\r' || c == '\n' || c == '[') {
                    invalid = true;
                    break;
                }
                if (c == ']') {
                    if (j + 1 < n && utf8Text[j + 1] == ']') {
                        closed = true;
                        break;
                    }
                    invalid = true;
                    break;
                }
                ++j;
            }

            if (closed && !invalid) {
                std::string_view inner = utf8Text.substr(i + 2, j - (i + 2));
                size_t pipePos = inner.find('|');
                std::string_view rawTarget = (pipePos == std::string_view::npos)
                    ? inner
                    : inner.substr(0, pipePos);
                std::string_view rawAlias = (pipePos == std::string_view::npos)
                    ? std::string_view{}
                    : inner.substr(pipePos + 1);

                std::string_view trimmedTarget = TrimAsciiSpaces(rawTarget);
                if (!trimmedTarget.empty()) {
                    ParsedNoteLink link;
                    link.kind = NoteLinkKind::WikiLink;
                    link.byteStart = i;
                    link.byteLength = (j + 2) - i;
                    link.targetPathId = 0;
                    link.targetTitle = std::string(trimmedTarget);
                    link.alias = std::string(TrimAsciiSpaces(rawAlias));
                    link.rawText = std::string(utf8Text.substr(i, link.byteLength));
                    results.push_back(std::move(link));
                }
                i = j + 2;
                continue;
            }
            i += 2;
            continue;
        }

        // 2. Internal URI: note://<path_id>
        if ((utf8Text[i] == 'n' || utf8Text[i] == 'N') && StartsWithNoteSchemeCI(utf8Text, i)) {
            bool prevValid = (i == 0);
            if (!prevValid) {
                unsigned char prev = static_cast<unsigned char>(utf8Text[i - 1]);
                prevValid = !IsAsciiAlphaNumOrUnderscore(prev) && prev != ':' && prev != '/';
            }
            if (prevValid) {
                size_t digitStart = i + 7;
                size_t k = digitStart;
                int64_t value = 0;
                bool overflow = false;
                while (k < n && utf8Text[k] >= '0' && utf8Text[k] <= '9') {
                    value = value * 10 + (utf8Text[k] - '0');
                    if (value > std::numeric_limits<int>::max()) {
                        overflow = true;
                        break;
                    }
                    ++k;
                }
                bool nextValid = (k == n) || !IsAsciiAlphaNumOrUnderscore(static_cast<unsigned char>(utf8Text[k]));
                if (k > digitStart && !overflow && value > 0 && nextValid) {
                    ParsedNoteLink link;
                    link.kind = NoteLinkKind::NoteUri;
                    link.byteStart = i;
                    link.byteLength = k - i;
                    link.targetPathId = static_cast<int>(value);
                    link.rawText = std::string(utf8Text.substr(i, link.byteLength));
                    results.push_back(std::move(link));
                    i = k;
                    continue;
                }
            }
        }

        ++i;
    }

    return results;
}

inline std::optional<ParsedNoteLink> ParseSingleNoteLink(std::string_view tokenUtf8) {
    auto links = ParseNoteLinks(tokenUtf8);
    if (links.size() == 1 && links[0].byteStart == 0 && links[0].byteLength == tokenUtf8.size()) {
        return links[0];
    }
    return std::nullopt;
}

inline std::optional<WikiLinkTrigger> FindWikiLinkAutocompleteQuery(
    std::string_view lineUtf8,
    size_t caretByteOffsetInLine) {
    if (caretByteOffsetInLine > lineUtf8.size()) {
        caretByteOffsetInLine = lineUtf8.size();
    }
    if (caretByteOffsetInLine < 2) {
        return std::nullopt;
    }

    std::string_view prefix = lineUtf8.substr(0, caretByteOffsetInLine);
    // Scan backwards for an unclosed "[["
    for (size_t pos = prefix.size(); pos >= 2; --pos) {
        char c = prefix[pos - 1];
        if (c == ']' || c == '|' || c == '\r' || c == '\n') {
            return std::nullopt;
        }
        if (c == '[' && prefix[pos - 2] == '[') {
            WikiLinkTrigger trigger;
            trigger.openBracketOffset = pos - 2;
            trigger.query = std::string(prefix.substr(pos));
            return trigger;
        }
    }
    return std::nullopt;
}

inline bool IsSafeWikiLinkTitle(std::string_view titleUtf8) {
    if (TrimAsciiSpaces(titleUtf8).empty()) {
        return false;
    }
    for (char c : titleUtf8) {
        if (c == '|' || c == '[' || c == ']' || c == '\r' || c == '\n') {
            return false;
        }
    }
    return true;
}

inline RenameRewriteResult RewriteWikiLinksForRename(
    std::string_view contentUtf8,
    std::string_view oldTitleUtf8,
    std::string_view newTitleUtf8) {
    RenameRewriteResult result;
    if (oldTitleUtf8.empty() || !IsSafeWikiLinkTitle(newTitleUtf8) || oldTitleUtf8 == newTitleUtf8) {
        result.content = std::string(contentUtf8);
        return result;
    }

    auto links = ParseNoteLinks(contentUtf8);
    if (links.empty()) {
        result.content = std::string(contentUtf8);
        return result;
    }

    result.content.reserve(contentUtf8.size());
    size_t cursor = 0;

    for (const auto& link : links) {
        if (link.kind != NoteLinkKind::WikiLink || link.targetTitle != oldTitleUtf8) {
            continue;
        }

        // Preserve any raw alias suffix exactly as authored after '|'
        std::string_view rawInner = contentUtf8.substr(link.byteStart + 2, link.byteLength - 4);
        size_t pipePos = rawInner.find('|');
        std::string replacement;
        replacement.reserve(newTitleUtf8.size() + 4 + (pipePos == std::string_view::npos ? 0 : rawInner.size() - pipePos));
        replacement.append("[[");
        replacement.append(newTitleUtf8);
        if (pipePos != std::string_view::npos) {
            replacement.append(rawInner.substr(pipePos));
        }
        replacement.append("]]");

        result.content.append(contentUtf8.substr(cursor, link.byteStart - cursor));
        result.content.append(replacement);

        result.edits.push_back(TextEditSpan{
            link.byteStart,
            link.byteLength,
            replacement.size()
        });
        ++result.replacementCount;
        cursor = link.byteStart + link.byteLength;
    }

    if (result.replacementCount == 0) {
        result.content = std::string(contentUtf8);
        return result;
    }

    result.content.append(contentUtf8.substr(cursor));
    return result;
}

inline uint32_t PackStyleEntry(int style, int pos) {
    int mappedStyle = (style == 0) ? 0 : (style - 39);
    uint32_t highStyle = (static_cast<uint32_t>(mappedStyle) & 0x0Fu) << 28;
    uint32_t lowPos = static_cast<uint32_t>(pos < 0 ? 0 : pos) & kMaxStylePos;
    return highStyle | lowPos;
}

inline std::pair<int, int> UnpackStyleEntry(uint32_t compressed) {
    int pos = static_cast<int>(compressed & kMaxStylePos);
    int mappedStyle = static_cast<int>(compressed >> 28);
    int actualStyle = (mappedStyle == 0) ? 0 : (mappedStyle + 39);
    return { actualStyle, pos };
}

inline std::pair<int, int> UnpackStyleEntryV1(uint16_t compressed) {
    int pos = compressed & 0x0FFF;
    int mappedStyle = compressed >> 12;
    int actualStyle = (mappedStyle == 0) ? 0 : (mappedStyle + 39);
    return { actualStyle, pos };
}

// Decodes V2 or legacy V1 STYLEDATA blob into V2 uint32_t entries.
// Returns false if blob is malformed.
inline bool DecodeStyleBlob(const unsigned char* bytes, size_t totalBytes, std::vector<uint32_t>& outEntries) {
    outEntries.clear();
    if (!bytes || totalBytes == 0) {
        return true;
    }
    if (totalBytes < sizeof(int32_t)) {
        return false;
    }

    int32_t header = 0;
    std::memcpy(&header, bytes, sizeof(int32_t));

    if (header == kStyleBlobV2Magic) {
        if (totalBytes < sizeof(int32_t) * 2) {
            return false;
        }
        int32_t count = 0;
        std::memcpy(&count, bytes + sizeof(int32_t), sizeof(int32_t));
        if (count < 0) {
            return false;
        }
        size_t payloadBytes = totalBytes - sizeof(int32_t) * 2;
        if (static_cast<size_t>(count) * sizeof(uint32_t) > payloadBytes) {
            return false;
        }
        outEntries.resize(static_cast<size_t>(count));
        if (count > 0) {
            std::memcpy(outEntries.data(), bytes + sizeof(int32_t) * 2, static_cast<size_t>(count) * sizeof(uint32_t));
        }
        return true;
    }

    if (header > 0) {
        int32_t count = header;
        size_t payloadBytes = totalBytes - sizeof(int32_t);
        if (static_cast<size_t>(count) * sizeof(uint16_t) > payloadBytes) {
            return false;
        }
        std::vector<uint16_t> legacy(static_cast<size_t>(count));
        std::memcpy(legacy.data(), bytes + sizeof(int32_t), static_cast<size_t>(count) * sizeof(uint16_t));
        outEntries.reserve(static_cast<size_t>(count));
        for (uint16_t entry : legacy) {
            auto [st, pos] = UnpackStyleEntryV1(entry);
            outEntries.push_back(PackStyleEntry(st, pos));
        }
        return true;
    }

    return false;
}

inline std::vector<unsigned char> EncodeStyleBlobV2(const std::vector<uint32_t>& entries) {
    if (entries.empty()) {
        return {};
    }
    const int32_t magic = kStyleBlobV2Magic;
    const int32_t count = static_cast<int32_t>(entries.size());
    std::vector<unsigned char> buffer(sizeof(int32_t) * 2 + entries.size() * sizeof(uint32_t));
    std::memcpy(buffer.data(), &magic, sizeof(int32_t));
    std::memcpy(buffer.data() + sizeof(int32_t), &count, sizeof(int32_t));
    std::memcpy(buffer.data() + sizeof(int32_t) * 2, entries.data(), entries.size() * sizeof(uint32_t));
    return buffer;
}

// Maps an old UTF-8 byte offset through sorted, non-overlapping TextEditSpans.
inline size_t MapByteOffsetThroughEdits(size_t oldPos, const std::vector<TextEditSpan>& edits) {
    int64_t delta = 0;
    for (const auto& edit : edits) {
        if (oldPos <= edit.byteStart) {
            break;
        }
        size_t oldEnd = edit.byteStart + edit.oldByteLen;
        if (oldPos >= oldEnd) {
            delta += static_cast<int64_t>(edit.newByteLen) - static_cast<int64_t>(edit.oldByteLen);
        } else {
            size_t offsetInEdit = oldPos - edit.byteStart;
            size_t clampedOffset = std::min(offsetInEdit, edit.newByteLen);
            int64_t mapped = static_cast<int64_t>(edit.byteStart) + delta + static_cast<int64_t>(clampedOffset);
            return mapped < 0 ? 0u : static_cast<size_t>(mapped);
        }
    }
    int64_t mapped = static_cast<int64_t>(oldPos) + delta;
    return mapped < 0 ? 0u : static_cast<size_t>(mapped);
}

// Adjusts compressed V2 style transition entries for a set of sorted, non-overlapping text edits.
// Guarantees valid strictly-increasing offsets within [0, newDocLen) and <= kMaxStylePos.
// If the input entries are invalid or newDocLen exceeds kMaxStylePos, returns an empty vector (safe reset).
inline std::vector<uint32_t> AdjustStyleRunsForEdits(
    const std::vector<uint32_t>& oldEntries,
    size_t oldDocLen,
    size_t newDocLen,
    const std::vector<TextEditSpan>& edits) {
    if (oldEntries.empty() || newDocLen == 0 || newDocLen > kMaxStylePos) {
        return {};
    }

    struct StyleRun {
        size_t start;
        size_t end;
        int style;
    };

    // 1. Expand transition entries into explicit runs clamped to [0, oldDocLen]
    std::vector<StyleRun> oldRuns;
    oldRuns.reserve(oldEntries.size() + 1);
    int prevPos = -1;

    for (size_t i = 0; i < oldEntries.size(); ++i) {
        auto [style, pos] = UnpackStyleEntry(oldEntries[i]);
        if (pos < 0 || pos < prevPos) {
            // Corrupt/unsorted style data -> safe reset
            return {};
        }
        if (static_cast<size_t>(pos) >= oldDocLen) {
            break;
        }
        prevPos = pos;

        size_t runStart = static_cast<size_t>(pos);
        size_t runEnd = oldDocLen;
        if (i + 1 < oldEntries.size()) {
            auto [nextStyle, nextPos] = UnpackStyleEntry(oldEntries[i + 1]);
            (void)nextStyle;
            if (nextPos < pos) {
                return {};
            }
            runEnd = std::min<size_t>(static_cast<size_t>(nextPos), oldDocLen);
        }

        if (i == 0 && runStart > 0) {
            oldRuns.push_back(StyleRun{ 0, runStart, 0 });
        }
        if (runEnd > runStart) {
            oldRuns.push_back(StyleRun{ runStart, runEnd, style });
        }
    }

    if (oldRuns.empty()) {
        return {};
    }

    // 2. Map run boundaries through edits and merge adjacent runs with identical style
    std::vector<StyleRun> newRuns;
    newRuns.reserve(oldRuns.size());
    for (const auto& run : oldRuns) {
        size_t mappedStart = std::min(MapByteOffsetThroughEdits(run.start, edits), newDocLen);
        size_t mappedEnd = std::min(MapByteOffsetThroughEdits(run.end, edits), newDocLen);
        if (mappedEnd <= mappedStart) {
            continue;
        }
        if (!newRuns.empty() && newRuns.back().style == run.style && newRuns.back().end == mappedStart) {
            newRuns.back().end = mappedEnd;
        } else {
            newRuns.push_back(StyleRun{ mappedStart, mappedEnd, run.style });
        }
    }

    // 3. Re-encode into transition points (matching MySTC::GetStyleData convention: starts at style 0)
    std::vector<uint32_t> result;
    result.reserve(newRuns.size());
    int currentStyle = 0;
    size_t prevEnd = 0;

    for (const auto& run : newRuns) {
        if (run.start > prevEnd && currentStyle != 0) {
            result.push_back(PackStyleEntry(0, static_cast<int>(prevEnd)));
            currentStyle = 0;
        }
        if (run.style != currentStyle) {
            if (run.start >= newDocLen || run.start > kMaxStylePos) {
                return {};
            }
            result.push_back(PackStyleEntry(run.style, static_cast<int>(run.start)));
            currentStyle = run.style;
        }
        prevEnd = run.end;
    }

    return result;
}

inline size_t Utf8StepForward(std::string_view s, size_t pos) {
    if (pos >= s.size()) return s.size();
    unsigned char c = static_cast<unsigned char>(s[pos]);
    size_t len = 1;
    if ((c & 0xE0) == 0xC0) len = 2;
    else if ((c & 0xF0) == 0xE0) len = 3;
    else if ((c & 0xF8) == 0xF0) len = 4;
    return std::min(s.size(), pos + len);
}

inline size_t Utf8StepBackward(std::string_view s, size_t pos) {
    if (pos == 0) return 0;
    size_t p = pos - 1;
    while (p > 0 && (static_cast<unsigned char>(s[p]) & 0xC0) == 0x80) {
        --p;
    }
    return p;
}

// Extracts a compact single-line snippet around the first occurrence of rawTokenUtf8 in contentUtf8.
inline std::string ExtractLinkSnippet(
    std::string_view contentUtf8,
    std::string_view rawTokenUtf8,
    size_t maxCodePoints = 100) {
    if (contentUtf8.empty()) {
        return {};
    }

    size_t matchPos = rawTokenUtf8.empty() ? std::string_view::npos : contentUtf8.find(rawTokenUtf8);
    size_t lineStart = 0;
    size_t lineEnd = contentUtf8.size();

    if (matchPos != std::string_view::npos) {
        size_t prevNl = contentUtf8.rfind('\n', matchPos);
        lineStart = (prevNl == std::string_view::npos) ? 0 : prevNl + 1;
        size_t nextNl = contentUtf8.find('\n', matchPos + rawTokenUtf8.size());
        lineEnd = (nextNl == std::string_view::npos) ? contentUtf8.size() : nextNl;
    } else {
        size_t nextNl = contentUtf8.find('\n');
        lineEnd = (nextNl == std::string_view::npos) ? contentUtf8.size() : nextNl;
    }

    std::string_view line = contentUtf8.substr(lineStart, lineEnd - lineStart);
    // Strip trailing '\r'
    if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
    }

    // Trim leading/trailing whitespace on the line
    size_t trimStart = 0;
    while (trimStart < line.size() && (line[trimStart] == ' ' || line[trimStart] == '\t')) {
        ++trimStart;
    }
    size_t trimEnd = line.size();
    while (trimEnd > trimStart && (line[trimEnd - 1] == ' ' || line[trimEnd - 1] == '\t')) {
        --trimEnd;
    }
    line = line.substr(trimStart, trimEnd - trimStart);

    // Replace tabs with single spaces
    std::string normalized;
    normalized.reserve(line.size());
    for (char c : line) {
        if (c == '\t' || c == '\r' || c == '\n') {
            normalized.push_back(' ');
        } else {
            normalized.push_back(c);
        }
    }

    // Count codepoints; if <= maxCodePoints, return directly
    size_t cpCount = 0;
    for (size_t p = 0; p < normalized.size(); p = Utf8StepForward(normalized, p)) {
        ++cpCount;
    }
    if (cpCount <= maxCodePoints) {
        return normalized;
    }

    // Center window around match within normalized line
    size_t normMatch = rawTokenUtf8.empty() ? 0 : normalized.find(rawTokenUtf8);
    if (normMatch == std::string::npos) {
        normMatch = 0;
    }
    size_t halfBudget = maxCodePoints / 2;
    size_t winStart = normMatch;
    for (size_t step = 0; step < halfBudget && winStart > 0; ++step) {
        winStart = Utf8StepBackward(normalized, winStart);
    }
    size_t winEnd = winStart;
    for (size_t step = 0; step < maxCodePoints && winEnd < normalized.size(); ++step) {
        winEnd = Utf8StepForward(normalized, winEnd);
    }

    std::string snippet;
    if (winStart > 0) {
        snippet.append("...");
    }
    snippet.append(normalized.substr(winStart, winEnd - winStart));
    if (winEnd < normalized.size()) {
        snippet.append("...");
    }
    return snippet;
}

} // namespace NoteLinkHelper

#endif // _NOTELINKHELPER_H_
