#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace CardViewLayout {

using MeasureTextWidthFn = std::function<int(std::string_view)>;

struct Utf8CodePoint {
    char32_t codePoint = 0;
    size_t byteOffset = 0;
    size_t byteLength = 0;
};

struct WrappedLineSpan {
    size_t byteStart = 0;
    size_t byteLength = 0;
};

struct HighlightedRun {
    std::string text;
    bool highlighted = false;
};

using WrappedHighlightedLine = std::vector<HighlightedRun>;

inline size_t DecodeUtf8Char(std::string_view text, size_t offset, char32_t& outCodePoint) {
    if (offset >= text.size()) {
        outCodePoint = 0;
        return 0;
    }

    const unsigned char c0 = static_cast<unsigned char>(text[offset]);
    if (c0 < 0x80) {
        outCodePoint = c0;
        return 1;
    }
    if ((c0 & 0xE0) == 0xC0 && offset + 1 < text.size()) {
        const unsigned char c1 = static_cast<unsigned char>(text[offset + 1]);
        if ((c1 & 0xC0) == 0x80) {
            outCodePoint = ((static_cast<char32_t>(c0 & 0x1F) << 6) |
                            static_cast<char32_t>(c1 & 0x3F));
            return 2;
        }
    }
    if ((c0 & 0xF0) == 0xE0 && offset + 2 < text.size()) {
        const unsigned char c1 = static_cast<unsigned char>(text[offset + 1]);
        const unsigned char c2 = static_cast<unsigned char>(text[offset + 2]);
        if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80) {
            outCodePoint = ((static_cast<char32_t>(c0 & 0x0F) << 12) |
                            (static_cast<char32_t>(c1 & 0x3F) << 6) |
                            static_cast<char32_t>(c2 & 0x3F));
            return 3;
        }
    }
    if ((c0 & 0xF8) == 0xF0 && offset + 3 < text.size()) {
        const unsigned char c1 = static_cast<unsigned char>(text[offset + 1]);
        const unsigned char c2 = static_cast<unsigned char>(text[offset + 2]);
        const unsigned char c3 = static_cast<unsigned char>(text[offset + 3]);
        if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80 && (c3 & 0xC0) == 0x80) {
            outCodePoint = ((static_cast<char32_t>(c0 & 0x07) << 18) |
                            (static_cast<char32_t>(c1 & 0x3F) << 12) |
                            (static_cast<char32_t>(c2 & 0x3F) << 6) |
                            static_cast<char32_t>(c3 & 0x3F));
            return 4;
        }
    }

    // Invalid UTF-8 byte: advance by 1 byte safely.
    outCodePoint = c0;
    return 1;
}

inline std::vector<Utf8CodePoint> DecodeUtf8CodePoints(std::string_view text) {
    std::vector<Utf8CodePoint> result;
    result.reserve(text.size());
    size_t pos = 0;
    while (pos < text.size()) {
        char32_t cp = 0;
        size_t len = DecodeUtf8Char(text, pos, cp);
        if (len == 0) {
            break;
        }
        result.push_back(Utf8CodePoint{ cp, pos, len });
        pos += len;
    }
    return result;
}

inline size_t CountUtf8CodePoints(std::string_view text) {
    size_t count = 0;
    size_t pos = 0;
    while (pos < text.size()) {
        char32_t cp = 0;
        size_t len = DecodeUtf8Char(text, pos, cp);
        if (len == 0) {
            break;
        }
        ++count;
        pos += len;
    }
    return count;
}

inline std::string_view Utf8PrefixByCodePoints(std::string_view text, size_t maxCodePoints) {
    size_t count = 0;
    size_t pos = 0;
    while (pos < text.size() && count < maxCodePoints) {
        char32_t cp = 0;
        size_t len = DecodeUtf8Char(text, pos, cp);
        if (len == 0) {
            break;
        }
        ++count;
        pos += len;
    }
    return text.substr(0, pos);
}

inline bool IsCjkOrWideBreakable(char32_t cp) {
    return (cp >= 0x3000 && cp <= 0x303F) ||   // CJK Symbols and Punctuation
           (cp >= 0x3040 && cp <= 0x30FF) ||   // Hiragana & Katakana
           (cp >= 0x3400 && cp <= 0x4DBF) ||   // CJK Unified Ideographs Extension A
           (cp >= 0x4E00 && cp <= 0x9FFF) ||   // CJK Unified Ideographs
           (cp >= 0xAC00 && cp <= 0xD7AF) ||   // Hangul Syllables
           (cp >= 0xF900 && cp <= 0xFAFF) ||   // CJK Compatibility Ideographs
           (cp >= 0xFF00 && cp <= 0xFFEF) ||   // Halfwidth and Fullwidth Forms
           (cp >= 0x20000 && cp <= 0x2FA1F);   // CJK Unified Ideographs Extensions B-F
}

inline bool IsWrapWhitespace(char32_t cp) {
    return cp == U' ' || cp == U'\t';
}

inline bool IsBreakAfterChar(char32_t cp) {
    return IsCjkOrWideBreakable(cp) || IsWrapWhitespace(cp) ||
           cp == U'-' || cp == U'/' || cp == U'\\';
}

inline std::vector<WrappedLineSpan> WrapCardTextWithSpans(
    std::string_view text,
    int maxWidth,
    const MeasureTextWidthFn& measureWidth) {
    std::vector<WrappedLineSpan> spans;
    if (text.empty()) {
        return spans;
    }

    auto emitParagraph = [&](size_t paraOffset, std::string_view para) {
        if (para.empty()) {
            spans.push_back(WrappedLineSpan{ paraOffset, 0 });
            return;
        }
        if (maxWidth <= 0 || !measureWidth || measureWidth(para) <= maxWidth) {
            spans.push_back(WrappedLineSpan{ paraOffset, para.size() });
            return;
        }

        const std::vector<Utf8CodePoint> cps = DecodeUtf8CodePoints(para);
        const size_t totalCps = cps.size();
        size_t curCp = 0;

        while (curCp < totalCps) {
            const size_t startByte = cps[curCp].byteOffset;
            const std::string_view remaining = para.substr(startByte);
            if (measureWidth(remaining) <= maxWidth) {
                spans.push_back(WrappedLineSpan{ paraOffset + startByte, remaining.size() });
                break;
            }

            // Binary search for the largest endCp in [curCp + 1, totalCps] that fits maxWidth.
            size_t lo = curCp + 1;
            size_t hi = totalCps;
            size_t bestFit = curCp;

            while (lo <= hi) {
                const size_t mid = lo + (hi - lo) / 2;
                const size_t endByte = (mid < totalCps) ? cps[mid].byteOffset : para.size();
                const std::string_view candidate = para.substr(startByte, endByte - startByte);
                if (measureWidth(candidate) <= maxWidth) {
                    bestFit = mid;
                    lo = mid + 1;
                } else {
                    if (mid == 0) {
                        break;
                    }
                    hi = mid - 1;
                }
            }

            // Always advance by at least 1 code point so narrow viewports never infinite-loop.
            const size_t fitEnd = (bestFit > curCp) ? bestFit : (curCp + 1);
            if (fitEnd >= totalCps) {
                spans.push_back(WrappedLineSpan{ paraOffset + startByte, remaining.size() });
                break;
            }

            size_t breakCp = fitEnd;
            bool skipNextWhitespace = false;

            if (IsWrapWhitespace(cps[fitEnd].codePoint)) {
                breakCp = fitEnd;
                skipNextWhitespace = true;
            } else if (IsBreakAfterChar(cps[fitEnd - 1].codePoint)) {
                breakCp = fitEnd;
            } else {
                // In the middle of a Latin/non-CJK word: scan backward for a natural break.
                for (size_t k = fitEnd - 1; k > curCp; --k) {
                    if (IsWrapWhitespace(cps[k].codePoint)) {
                        breakCp = k;
                        skipNextWhitespace = true;
                        break;
                    }
                    if (IsBreakAfterChar(cps[k - 1].codePoint)) {
                        breakCp = k;
                        break;
                    }
                }
            }

            // Trim trailing spaces at the soft-wrap boundary.
            size_t emitEndCp = breakCp;
            while (emitEndCp > curCp && IsWrapWhitespace(cps[emitEndCp - 1].codePoint)) {
                --emitEndCp;
            }

            const size_t emitEndByte = (emitEndCp < totalCps) ? cps[emitEndCp].byteOffset : para.size();
            spans.push_back(WrappedLineSpan{ paraOffset + startByte, emitEndByte - startByte });

            curCp = breakCp;
            if (skipNextWhitespace) {
                while (curCp < totalCps && IsWrapWhitespace(cps[curCp].codePoint)) {
                    ++curCp;
                }
            }
        }
    };

    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nlPos = text.find_first_of("\r\n", pos);
        if (nlPos == std::string_view::npos) {
            emitParagraph(pos, text.substr(pos));
            break;
        }
        emitParagraph(pos, text.substr(pos, nlPos - pos));
        if (text[nlPos] == '\r' && nlPos + 1 < text.size() && text[nlPos + 1] == '\n') {
            pos = nlPos + 2;
        } else {
            pos = nlPos + 1;
        }
    }

    return spans;
}

inline std::vector<std::string> WrapCardText(
    std::string_view text,
    int maxWidth,
    const MeasureTextWidthFn& measureWidth) {
    const std::vector<WrappedLineSpan> spans = WrapCardTextWithSpans(text, maxWidth, measureWidth);
    std::vector<std::string> lines;
    lines.reserve(spans.size());
    for (const auto& span : spans) {
        lines.emplace_back(text.substr(span.byteStart, span.byteLength));
    }
    return lines;
}

// Wraps an FTS5 snippet containing control-character highlight markers (startMarker/endMarker)
// using the same binary-search line wrapping as WrapCardText (no per-character width loop),
// then slices the highlight byte intervals onto each wrapped line.
inline std::vector<WrappedHighlightedLine> WrapHighlightedCardText(
    std::string_view markedUtf8,
    int maxWidth,
    const MeasureTextWidthFn& measureWidth,
    char startMarker = '\x1E',
    char endMarker = '\x1F') {
    std::vector<WrappedHighlightedLine> result;
    if (markedUtf8.empty()) {
        return result;
    }

    std::string plainText;
    plainText.reserve(markedUtf8.size());
    std::vector<std::pair<size_t, size_t>> highlightRanges;

    bool inHighlight = false;
    size_t runStart = 0;
    auto flushPiece = [&](std::string_view piece, bool highlighted) {
        if (piece.empty()) {
            return;
        }
        const size_t plainStart = plainText.size();
        plainText.append(piece.data(), piece.size());
        const size_t plainEnd = plainText.size();
        if (highlighted) {
            if (!highlightRanges.empty() && highlightRanges.back().second == plainStart) {
                highlightRanges.back().second = plainEnd;
            } else {
                highlightRanges.emplace_back(plainStart, plainEnd);
            }
        }
    };

    for (size_t i = 0; i < markedUtf8.size(); ++i) {
        const char ch = markedUtf8[i];
        if (ch == startMarker) {
            flushPiece(markedUtf8.substr(runStart, i - runStart), inHighlight);
            inHighlight = true;
            runStart = i + 1;
        } else if (ch == endMarker) {
            flushPiece(markedUtf8.substr(runStart, i - runStart), inHighlight);
            inHighlight = false;
            runStart = i + 1;
        }
    }
    flushPiece(markedUtf8.substr(runStart), inHighlight);

    if (plainText.empty()) {
        return result;
    }

    const std::vector<WrappedLineSpan> spans = WrapCardTextWithSpans(plainText, maxWidth, measureWidth);
    result.reserve(spans.size());

    size_t rangeIdx = 0;
    for (const auto& span : spans) {
        WrappedHighlightedLine line;
        const size_t lineStart = span.byteStart;
        const size_t lineEnd = span.byteStart + span.byteLength;

        while (rangeIdx < highlightRanges.size() && highlightRanges[rangeIdx].second <= lineStart) {
            ++rangeIdx;
        }

        size_t cursor = lineStart;
        size_t scanIdx = rangeIdx;
        while (scanIdx < highlightRanges.size() && highlightRanges[scanIdx].first < lineEnd) {
            const size_t hlStart = std::max(cursor, highlightRanges[scanIdx].first);
            const size_t hlEnd = std::min(lineEnd, highlightRanges[scanIdx].second);
            if (hlStart > cursor) {
                line.push_back(HighlightedRun{ plainText.substr(cursor, hlStart - cursor), false });
            }
            if (hlEnd > hlStart) {
                line.push_back(HighlightedRun{ plainText.substr(hlStart, hlEnd - hlStart), true });
            }
            cursor = hlEnd;
            if (highlightRanges[scanIdx].second <= lineEnd) {
                ++scanIdx;
            } else {
                break;
            }
        }
        rangeIdx = scanIdx;

        if (cursor < lineEnd) {
            line.push_back(HighlightedRun{ plainText.substr(cursor, lineEnd - cursor), false });
        }
        result.push_back(std::move(line));
    }

    return result;
}

inline std::string EllipsizeTextEnd(
    std::string_view text,
    int maxWidth,
    const MeasureTextWidthFn& measureWidth) {
    if (text.empty() || maxWidth <= 0) {
        return {};
    }
    if (!measureWidth || measureWidth(text) <= maxWidth) {
        return std::string(text);
    }

    static constexpr std::string_view kEllipsis = "...";
    if (measureWidth(kEllipsis) > maxWidth) {
        return {};
    }

    const std::vector<Utf8CodePoint> cps = DecodeUtf8CodePoints(text);
    size_t lo = 0;
    size_t hi = cps.size();
    size_t bestPrefix = 0;

    std::string candidate;
    candidate.reserve(text.size() + kEllipsis.size());

    while (lo <= hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const size_t byteEnd = (mid < cps.size()) ? cps[mid].byteOffset : text.size();
        candidate.assign(text.data(), byteEnd);
        candidate.append(kEllipsis);
        if (measureWidth(candidate) <= maxWidth) {
            bestPrefix = mid;
            lo = mid + 1;
        } else {
            if (mid == 0) {
                break;
            }
            hi = mid - 1;
        }
    }

    const size_t finalByteEnd = (bestPrefix < cps.size()) ? cps[bestPrefix].byteOffset : text.size();
    std::string result;
    result.reserve(finalByteEnd + kEllipsis.size());
    result.append(text.data(), finalByteEnd);
    result.append(kEllipsis);
    return result;
}

struct CardLayoutMetrics {
    int outerMargin = 5;
    int borderWidth = 1;
    int titleBarHeight = 32;
    int contentPadding = 5;
    int lineHeight = 18;
};

struct CachedCardLayout {
    int height = 0;
    std::vector<std::string> wrappedLines;
    std::vector<WrappedHighlightedLine> highlightedLines;
    bool valid = false;
};

class CardLayoutCache {
public:
    static int ComputeWrapWidth(int panelWidth, const CardLayoutMetrics& metrics) {
        const int wrapWidth = panelWidth
            - 2 * metrics.outerMargin
            - 2 * metrics.borderWidth
            - 2 * metrics.contentPadding;
        return std::max(0, wrapWidth);
    }

    static int ComputeCardHeight(size_t wrappedLineCount, const CardLayoutMetrics& metrics) {
        const size_t effectiveLines = std::max<size_t>(1, wrappedLineCount);
        const int contentHeight = static_cast<int>(effectiveLines) * metrics.lineHeight
            + 2 * metrics.contentPadding;
        return 2 * metrics.outerMargin
            + 2 * metrics.borderWidth
            + metrics.titleBarHeight
            + contentHeight;
    }

    void Reset(size_t itemCount, int panelWidth) {
        m_entries.clear();
        m_entries.resize(itemCount);
        m_panelWidth = panelWidth;
    }

    // Returns true if panelWidth changed (and invalidates cached entries).
    // Returns false when panelWidth is unchanged (zero invalidations).
    bool OnPanelWidthChanged(int newPanelWidth) {
        if (newPanelWidth == m_panelWidth) {
            return false;
        }
        m_panelWidth = newPanelWidth;
        InvalidateAll();
        return true;
    }

    void InvalidateAll() {
        for (auto& entry : m_entries) {
            entry.valid = false;
            entry.wrappedLines.clear();
            entry.highlightedLines.clear();
        }
    }

    int GetPanelWidth() const { return m_panelWidth; }
    size_t GetItemCount() const { return m_entries.size(); }
    size_t GetComputeCount() const { return m_computeCount; }
    void ResetComputeCount() { m_computeCount = 0; }

    std::optional<int> GetCachedHeight(size_t index) const {
        if (index < m_entries.size() && m_entries[index].valid) {
            return m_entries[index].height;
        }
        return std::nullopt;
    }

    const CachedCardLayout& GetOrCompute(
        size_t index,
        std::string_view contentPreview,
        const CardLayoutMetrics& metrics,
        const MeasureTextWidthFn& measureWidth) {
        if (index >= m_entries.size()) {
            m_entries.resize(index + 1);
        }
        CachedCardLayout& entry = m_entries[index];
        if (!entry.valid) {
            const int wrapWidth = ComputeWrapWidth(m_panelWidth, metrics);
            entry.highlightedLines.clear();
            entry.wrappedLines = WrapCardText(contentPreview, wrapWidth, measureWidth);
            entry.height = ComputeCardHeight(entry.wrappedLines.size(), metrics);
            entry.valid = true;
            ++m_computeCount;
        }
        return entry;
    }

    const CachedCardLayout& GetOrComputeHighlighted(
        size_t index,
        std::string_view markedPreview,
        const CardLayoutMetrics& metrics,
        const MeasureTextWidthFn& measureWidth,
        char startMarker = '\x1E',
        char endMarker = '\x1F') {
        if (index >= m_entries.size()) {
            m_entries.resize(index + 1);
        }
        CachedCardLayout& entry = m_entries[index];
        if (!entry.valid) {
            const int wrapWidth = ComputeWrapWidth(m_panelWidth, metrics);
            entry.wrappedLines.clear();
            entry.highlightedLines = WrapHighlightedCardText(
                markedPreview, wrapWidth, measureWidth, startMarker, endMarker);
            entry.height = ComputeCardHeight(entry.highlightedLines.size(), metrics);
            entry.valid = true;
            ++m_computeCount;
        }
        return entry;
    }

private:
    std::vector<CachedCardLayout> m_entries;
    int m_panelWidth = -1;
    size_t m_computeCount = 0;
};

// Incrementally builds a subfolder preview string capped at maxLines and maxLen
// (measured in Unicode code points to match CutStringForPreview / wxString::Length).
// Returns false as soon as the preview is capped so callers stop walking mega-folders.
class SubfolderPreviewBuilder {
public:
    SubfolderPreviewBuilder(size_t maxLines, size_t maxLen)
        : m_maxLines(maxLines), m_maxLen(maxLen) {}

    bool AddChild(bool isFolder, std::string_view nameUtf8) {
        if (m_capped || m_maxLines == 0 || m_maxLen == 0) {
            return false;
        }

        if (m_lineCount >= m_maxLines) {
            AppendEllipsisAndCap();
            return false;
        }

        std::string formatted;
        formatted.reserve(nameUtf8.size() + 4);
        if (isFolder) {
            formatted.push_back('[');
            formatted.append(nameUtf8);
            formatted.push_back(']');
        } else {
            // U+00B7 MIDDLE DOT + space in UTF-8
            formatted.append("\xC2\xB7 ");
            formatted.append(nameUtf8);
        }

        const size_t sep = (m_lineCount > 0) ? 1 : 0;
        const size_t lineCpLen = CountUtf8CodePoints(formatted);
        const size_t ellipsisBudget = (m_maxLen >= 3) ? (m_maxLen - 3) : 0;

        if (m_codePointLen + sep + lineCpLen > m_maxLen) {
            if (m_codePointLen + sep < ellipsisBudget) {
                const size_t remaining = ellipsisBudget - m_codePointLen - sep;
                if (sep > 0) {
                    m_result.push_back('\n');
                    ++m_codePointLen;
                }
                const std::string_view prefix = Utf8PrefixByCodePoints(formatted, remaining);
                m_result.append(prefix);
                m_codePointLen += CountUtf8CodePoints(prefix);
            }
            AppendEllipsisAndCap();
            return false;
        }

        if (sep > 0) {
            m_result.push_back('\n');
            ++m_codePointLen;
        }
        m_result.append(formatted);
        m_codePointLen += lineCpLen;
        ++m_lineCount;
        return true;
    }

    bool IsCapped() const { return m_capped; }
    size_t GetLineCount() const { return m_lineCount; }
    size_t GetCodePointLength() const { return m_codePointLen; }
    const std::string& GetResult() const { return m_result; }

private:
    void AppendEllipsisAndCap() {
        m_capped = true;
        if (m_maxLen < 3) {
            m_result.clear();
            m_codePointLen = 0;
            return;
        }
        const size_t ellipsisBudget = m_maxLen - 3;
        if (m_codePointLen > ellipsisBudget) {
            const std::string_view trimmed = Utf8PrefixByCodePoints(m_result, ellipsisBudget);
            m_result.assign(trimmed);
            m_codePointLen = CountUtf8CodePoints(m_result);
        }
        m_result.append("...");
        m_codePointLen += 3;
    }

    size_t m_maxLines = 0;
    size_t m_maxLen = 0;
    size_t m_lineCount = 0;
    size_t m_codePointLen = 0;
    bool m_capped = false;
    std::string m_result;
};

} // namespace CardViewLayout
