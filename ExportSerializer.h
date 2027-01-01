#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

enum class ExportFormat : int {
    PlainText = 0,
    Markdown = 1,
    Html = 2,
};

inline const char* ExportFormatExtension(ExportFormat format) {
    switch (format) {
    case ExportFormat::Html:
        return "html";
    case ExportFormat::Markdown:
        return "md";
    case ExportFormat::PlainText:
    default:
        return "txt";
    }
}

struct ExportNoteMetadata {
    std::string title;
    std::string createTime;
    std::string modifyTime;
    std::string url;
    std::vector<std::string> tags;

    bool HasAnyMetadata() const {
        return !title.empty() || !createTime.empty() || !modifyTime.empty() || !url.empty() || !tags.empty();
    }
};

struct ExportOptions {
    ExportFormat format = ExportFormat::Html;
    bool includeMetadata = false;
};

namespace ExportStyle {
constexpr int Default = 0;
constexpr int Bold = 40;         // MySTC::STYLE_BOLD
constexpr int ItalicGrey = 41;   // MySTC::STYLE_ITALICGREY
constexpr int Red = 42;          // MySTC::STYLE_RED
constexpr int Blue = 43;         // MySTC::STYLE_BLUE
constexpr int YellowBg = 44;     // MySTC::STYLE_YELLOW_BG
constexpr int PinkBg = 45;       // MySTC::STYLE_PINK_BG
constexpr int LightBlueBg = 46;  // MySTC::STYLE_LIGHTBLUE_BG
constexpr int Title = 47;        // MySTC::STYLE_TITLE
constexpr int Level1 = 48;       // MySTC::STYLE_LEVEL1
constexpr int Level2 = 49;       // MySTC::STYLE_LEVEL2

constexpr int32_t kBlobV2Magic = -2;

inline bool IsKnownStyle(int style) {
    return style == Default || (style >= Bold && style <= Level2);
}

inline bool IsHeadingStyle(int style) {
    return style == Title || style == Level1 || style == Level2;
}
} // namespace ExportStyle

inline uint32_t PackStyleRunV2(int style, int pos) {
    int mappedStyle = (style == 0) ? 0 : (style - 39);
    uint32_t highStyle = (static_cast<uint32_t>(mappedStyle) & 0x0Fu) << 28;
    uint32_t lowPos = static_cast<uint32_t>(pos < 0 ? 0 : pos) & 0x0FFFFFFFu;
    return highStyle | lowPos;
}

inline std::pair<int, int> UnpackStyleRunV2(uint32_t compressed) {
    int pos = static_cast<int>(compressed & 0x0FFFFFFFu);
    int mappedStyle = static_cast<int>(compressed >> 28);
    int actualStyle = (mappedStyle == 0) ? 0 : (mappedStyle + 39);
    return { actualStyle, pos };
}

inline std::pair<int, int> UnpackStyleRunV1(uint16_t compressed) {
    int pos = static_cast<int>(compressed & 0x0FFFu);
    int mappedStyle = static_cast<int>(compressed >> 12);
    int actualStyle = (mappedStyle == 0) ? 0 : (mappedStyle + 39);
    return { actualStyle, pos };
}

// Decodes raw NOTES.STYLEDATA BLOB bytes (both V2 32-bit and legacy V1 16-bit formats)
// into V2-encoded uint32_t style runs, matching MyTreeCtrl::GetNoteContent.
inline std::vector<uint32_t> DecodeStyleBlob(const uint8_t* blobData, size_t totalBytes) {
    std::vector<uint32_t> result;
    if (!blobData || totalBytes < sizeof(int32_t)) {
        return result;
    }

    int32_t header = 0;
    std::memcpy(&header, blobData, sizeof(int32_t));
    if (header == ExportStyle::kBlobV2Magic && totalBytes >= sizeof(int32_t) * 2) {
        int32_t elementCount = 0;
        std::memcpy(&elementCount, blobData + sizeof(int32_t), sizeof(int32_t));
        const size_t payloadBytes = totalBytes - sizeof(int32_t) * 2;
        if (elementCount > 0 &&
            static_cast<size_t>(elementCount) <= payloadBytes / sizeof(uint32_t)) {
            result.resize(static_cast<size_t>(elementCount));
            std::memcpy(result.data(), blobData + sizeof(int32_t) * 2,
                        static_cast<size_t>(elementCount) * sizeof(uint32_t));
        }
    } else if (header > 0) {
        const size_t elementCount = static_cast<size_t>(header);
        const size_t payloadBytes = totalBytes - sizeof(int32_t);
        if (elementCount <= payloadBytes / sizeof(uint16_t)) {
            std::vector<uint16_t> legacyData(elementCount);
            std::memcpy(legacyData.data(), blobData + sizeof(int32_t),
                        elementCount * sizeof(uint16_t));
            result.reserve(elementCount);
            for (uint16_t entry : legacyData) {
                auto [st, pos] = UnpackStyleRunV1(entry);
                result.push_back(PackStyleRunV2(st, pos));
            }
        }
    }
    return result;
}

struct StyleRun {
    int style = ExportStyle::Default;
    size_t start = 0;
    size_t end = 0;
};

namespace detail {

inline bool IsUtf8ContinuationByte(unsigned char ch) {
    return (ch & 0xC0u) == 0x80u;
}

// Snaps a byte offset onto a valid UTF-8 codepoint start boundary within [minPos, text.size()].
// Rewinds over continuation bytes if possible; if rewinding would drop below minPos, advances
// to the next leading byte so multi-byte UTF-8 characters are never split mid-sequence.
inline size_t AlignUtf8Boundary(std::string_view text, size_t pos, size_t minPos) {
    if (pos >= text.size()) {
        return text.size();
    }
    if (pos <= minPos) {
        return minPos;
    }
    if (!IsUtf8ContinuationByte(static_cast<unsigned char>(text[pos]))) {
        return pos;
    }

    size_t rewound = pos;
    while (rewound > minPos && IsUtf8ContinuationByte(static_cast<unsigned char>(text[rewound]))) {
        --rewound;
    }
    if (!IsUtf8ContinuationByte(static_cast<unsigned char>(text[rewound]))) {
        return rewound;
    }

    size_t advanced = pos;
    while (advanced < text.size() && IsUtf8ContinuationByte(static_cast<unsigned char>(text[advanced]))) {
        ++advanced;
    }
    return advanced;
}

inline int SanitizeStyleId(int style) {
    return ExportStyle::IsKnownStyle(style) ? style : ExportStyle::Default;
}

inline bool IsSafeHttpUrl(std::string_view url) {
    auto startsWithCaseInsensitive = [](std::string_view s, std::string_view prefix) {
        if (s.size() < prefix.size()) return false;
        for (size_t i = 0; i < prefix.size(); ++i) {
            unsigned char a = static_cast<unsigned char>(s[i]);
            unsigned char b = static_cast<unsigned char>(prefix[i]);
            if (std::tolower(a) != std::tolower(b)) return false;
        }
        return true;
    };
    if (!startsWithCaseInsensitive(url, "http://") && !startsWithCaseInsensitive(url, "https://")) {
        return false;
    }
    for (unsigned char ch : url) {
        if (ch < 0x20u || ch == 0x7Fu) {
            return false;
        }
    }
    return true;
}

inline std::string EscapeYamlString(std::string_view value) {
    std::string out;
    out.reserve(value.size() + 4);
    out.push_back('"');
    for (size_t i = 0; i < value.size(); ++i) {
        const unsigned char ch = static_cast<unsigned char>(value[i]);
        // Filter Unicode line/paragraph separators U+2028 (E2 80 A8) and U+2029 (E2 80 A9)
        // so YAML parsers never interpret them as unescaped line breaks.
        if (ch == 0xE2u && i + 2 < value.size() &&
            static_cast<unsigned char>(value[i + 1]) == 0x80u &&
            (static_cast<unsigned char>(value[i + 2]) == 0xA8u ||
             static_cast<unsigned char>(value[i + 2]) == 0xA9u)) {
            out.push_back(' ');
            i += 2;
            continue;
        }
        switch (ch) {
        case '\\':
            out.append("\\\\");
            break;
        case '"':
            out.append("\\\"");
            break;
        case '\n':
            out.append("\\n");
            break;
        case '\r':
            out.append("\\r");
            break;
        case '\t':
            out.append("\\t");
            break;
        default:
            if (ch < 0x20u || ch == 0x7Fu) {
                out.push_back(' ');
            } else {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    out.push_back('"');
    return out;
}

struct LineSegment {
    int style = ExportStyle::Default;
    std::string_view text;
};

// Splits normalized StyleRuns across line breaks (\r\n, \n, \r) into per-line segments.
inline std::vector<std::vector<LineSegment>> SplitRunsIntoLines(
    std::string_view utf8Text,
    const std::vector<StyleRun>& runs
) {
    std::vector<std::vector<LineSegment>> lines;
    if (utf8Text.empty()) {
        return lines;
    }

    lines.emplace_back();
    bool prevEndedWithCR = false;

    for (const StyleRun& run : runs) {
        if (run.end <= run.start || run.start >= utf8Text.size()) {
            continue;
        }
        const size_t runEnd = std::min(run.end, utf8Text.size());
        size_t pos = run.start;

        // Handle a \r\n sequence split across two adjacent style runs
        if (prevEndedWithCR && pos < runEnd && utf8Text[pos] == '\n') {
            ++pos;
        }
        prevEndedWithCR = false;

        size_t segStart = pos;
        while (pos < runEnd) {
            const char ch = utf8Text[pos];
            if (ch == '\r' || ch == '\n') {
                if (pos > segStart) {
                    lines.back().push_back({ run.style, utf8Text.substr(segStart, pos - segStart) });
                }
                if (ch == '\r') {
                    if (pos + 1 < runEnd && utf8Text[pos + 1] == '\n') {
                        pos += 2;
                    } else {
                        if (pos + 1 == runEnd) {
                            prevEndedWithCR = true;
                        }
                        ++pos;
                    }
                } else {
                    ++pos;
                }
                lines.emplace_back();
                segStart = pos;
            } else {
                ++pos;
            }
        }
        if (pos > segStart) {
            lines.back().push_back({ run.style, utf8Text.substr(segStart, pos - segStart) });
        }
    }

    return lines;
}

inline bool IsAsciiWhitespaceOnly(std::string_view s) {
    for (char ch : s) {
        if (ch != ' ' && ch != '\t') {
            return false;
        }
    }
    return true;
}

// Returns the heading style if all non-whitespace segments on the line share a single heading style,
// otherwise returns ExportStyle::Default.
inline int DetectLineHeadingStyle(const std::vector<LineSegment>& line) {
    int headingStyle = ExportStyle::Default;
    for (const LineSegment& seg : line) {
        if (IsAsciiWhitespaceOnly(seg.text)) {
            continue;
        }
        if (!ExportStyle::IsHeadingStyle(seg.style)) {
            return ExportStyle::Default;
        }
        if (headingStyle == ExportStyle::Default) {
            headingStyle = seg.style;
        } else if (headingStyle != seg.style) {
            return ExportStyle::Default;
        }
    }
    return headingStyle;
}

inline std::string_view TrimAsciiSpaces(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t')) {
        --end;
    }
    return s.substr(start, end - start);
}

inline bool IsMarkdownTrimSpaceAt(std::string_view s, size_t pos, size_t& charLen) {
    if (pos >= s.size()) {
        charLen = 0;
        return false;
    }
    const char ch = s[pos];
    if (ch == ' ' || ch == '\t') {
        charLen = 1;
        return true;
    }
    // U+3000 IDEOGRAPHIC SPACE (UTF-8: E3 80 80) counts as Unicode whitespace in CommonMark.
    if (pos + 2 < s.size() &&
        static_cast<unsigned char>(s[pos]) == 0xE3u &&
        static_cast<unsigned char>(s[pos + 1]) == 0x80u &&
        static_cast<unsigned char>(s[pos + 2]) == 0x80u) {
        charLen = 3;
        return true;
    }
    charLen = 0;
    return false;
}

inline bool EndsWithMarkdownTrimSpace(std::string_view s, size_t endPos, size_t minPos, size_t& charLen) {
    if (endPos <= minPos) {
        charLen = 0;
        return false;
    }
    const char ch = s[endPos - 1];
    if (ch == ' ' || ch == '\t') {
        charLen = 1;
        return true;
    }
    if (endPos >= minPos + 3 &&
        static_cast<unsigned char>(s[endPos - 3]) == 0xE3u &&
        static_cast<unsigned char>(s[endPos - 2]) == 0x80u &&
        static_cast<unsigned char>(s[endPos - 1]) == 0x80u) {
        charLen = 3;
        return true;
    }
    charLen = 0;
    return false;
}

inline bool IsMarkdownWhitespaceOnly(std::string_view s) {
    size_t pos = 0;
    while (pos < s.size()) {
        size_t charLen = 0;
        if (!IsMarkdownTrimSpaceAt(s, pos, charLen)) {
            return false;
        }
        pos += charLen;
    }
    return true;
}

// Escapes characters that could inject raw HTML tags or break Markdown emphasis delimiters
// when exporting rich-text notes to Markdown:
// - '<' and '>' become "&lt;" / "&gt;" so raw HTML tags in note text render literally.
// - '*' becomes "\\*" so literal asterisks never break *italic* / **bold** delimiters.
// - '\\' becomes "\\\\" so trailing or pre-asterisk backslashes cannot escape closing markers.
inline void AppendEscapedMarkdownText(std::string& out, std::string_view text) {
    for (char ch : text) {
        switch (ch) {
        case '\\':
            out.append("\\\\");
            break;
        case '*':
            out.append("\\*");
            break;
        case '<':
            out.append("&lt;");
            break;
        case '>':
            out.append("&gt;");
            break;
        default:
            out.push_back(ch);
            break;
        }
    }
}

inline void AppendMarkdownWrapped(std::string& out, std::string_view text, std::string_view marker) {
    if (IsMarkdownWhitespaceOnly(text)) {
        out.append(text);
        return;
    }
    size_t lead = 0;
    size_t charLen = 0;
    while (lead < text.size() && IsMarkdownTrimSpaceAt(text, lead, charLen)) {
        lead += charLen;
    }
    size_t trail = text.size();
    while (trail > lead && EndsWithMarkdownTrimSpace(text, trail, lead, charLen)) {
        trail -= charLen;
    }
    out.append(text.substr(0, lead));
    out.append(marker);
    AppendEscapedMarkdownText(out, text.substr(lead, trail - lead));
    out.append(marker);
    out.append(text.substr(trail));
}

} // namespace detail

inline std::string EscapeHtml(std::string_view text) {
    std::string out;
    out.reserve(text.size() + text.size() / 8);
    for (char ch : text) {
        switch (ch) {
        case '&':
            out.append("&amp;");
            break;
        case '<':
            out.append("&lt;");
            break;
        case '>':
            out.append("&gt;");
            break;
        case '"':
            out.append("&quot;");
            break;
        case '\'':
            out.append("&#39;");
            break;
        default:
            out.push_back(ch);
            break;
        }
    }
    return out;
}

// Converts compressed Scintilla style transitions into clean, non-overlapping, UTF-8-aligned runs
// covering [0, utf8Text.size()). Malformed, out-of-bounds, or out-of-order entries are safely ignored.
inline std::vector<StyleRun> NormalizeStyleRuns(
    std::string_view utf8Text,
    const std::vector<uint32_t>& compressedStyles
) {
    std::vector<StyleRun> runs;
    const size_t textLen = utf8Text.size();
    if (textLen == 0) {
        return runs;
    }

    if (compressedStyles.empty()) {
        runs.push_back({ ExportStyle::Default, 0, textLen });
        return runs;
    }

    auto appendRun = [&runs](int style, size_t start, size_t end) {
        if (end <= start) return;
        if (!runs.empty() && runs.back().style == style && runs.back().end == start) {
            runs.back().end = end;
        } else {
            runs.push_back({ style, start, end });
        }
    };

    size_t currentPos = 0;
    int currentStyle = ExportStyle::Default;

    for (uint32_t entry : compressedStyles) {
        auto [rawStyle, rawPos] = UnpackStyleRunV2(entry);
        if (rawPos < 0) {
            continue;
        }
        size_t pos = static_cast<size_t>(rawPos);
        if (pos >= textLen) {
            continue;
        }
        if (pos < currentPos) {
            // Out-of-order transition: ignore safely
            continue;
        }

        pos = detail::AlignUtf8Boundary(utf8Text, pos, currentPos);
        if (pos >= textLen) {
            continue;
        }

        const int nextStyle = detail::SanitizeStyleId(rawStyle);
        if (pos > currentPos) {
            appendRun(currentStyle, currentPos, pos);
            currentPos = pos;
        }
        currentStyle = nextStyle;
    }

    if (currentPos < textLen) {
        appendRun(currentStyle, currentPos, textLen);
    }

    return runs;
}

inline std::string SerializeToPlainText(
    std::string_view utf8Text,
    const ExportOptions& options,
    const ExportNoteMetadata& metadata = {}
) {
    if (!options.includeMetadata || !metadata.HasAnyMetadata()) {
        return std::string(utf8Text);
    }

    std::string out;
    out.reserve(utf8Text.size() + 256);
    if (!metadata.title.empty()) {
        out.append("Title: ").append(metadata.title).push_back('\n');
    }
    if (!metadata.createTime.empty()) {
        out.append("Created: ").append(metadata.createTime).push_back('\n');
    }
    if (!metadata.modifyTime.empty()) {
        out.append("Modified: ").append(metadata.modifyTime).push_back('\n');
    }
    if (!metadata.url.empty()) {
        out.append("URL: ").append(metadata.url).push_back('\n');
    }
    if (!metadata.tags.empty()) {
        out.append("Tags: ");
        for (size_t i = 0; i < metadata.tags.size(); ++i) {
            if (i > 0) out.append(", ");
            out.append(metadata.tags[i]);
        }
        out.push_back('\n');
    }
    out.append("---\n");
    out.append(utf8Text);
    return out;
}

inline std::string SerializeToMarkdown(
    std::string_view utf8Text,
    const std::vector<uint32_t>& compressedStyles,
    const ExportOptions& options,
    const ExportNoteMetadata& metadata = {}
) {
    std::string out;
    out.reserve(utf8Text.size() + 256);

    if (options.includeMetadata && metadata.HasAnyMetadata()) {
        out.append("---\n");
        if (!metadata.title.empty()) {
            out.append("title: ").append(detail::EscapeYamlString(metadata.title)).push_back('\n');
        }
        if (!metadata.createTime.empty()) {
            out.append("created: ").append(detail::EscapeYamlString(metadata.createTime)).push_back('\n');
        }
        if (!metadata.modifyTime.empty()) {
            out.append("modified: ").append(detail::EscapeYamlString(metadata.modifyTime)).push_back('\n');
        }
        if (!metadata.url.empty()) {
            out.append("url: ").append(detail::EscapeYamlString(metadata.url)).push_back('\n');
        }
        if (!metadata.tags.empty()) {
            out.append("tags: [");
            for (size_t i = 0; i < metadata.tags.size(); ++i) {
                if (i > 0) out.append(", ");
                out.append(detail::EscapeYamlString(metadata.tags[i]));
            }
            out.append("]\n");
        }
        out.append("---\n\n");
    }

    const std::vector<StyleRun> runs = NormalizeStyleRuns(utf8Text, compressedStyles);
    const auto lines = detail::SplitRunsIntoLines(utf8Text, runs);

    for (size_t lineIdx = 0; lineIdx < lines.size(); ++lineIdx) {
        if (lineIdx > 0) {
            out.push_back('\n');
        }
        const auto& line = lines[lineIdx];
        if (line.empty()) {
            continue;
        }

        const int headingStyle = detail::DetectLineHeadingStyle(line);
        if (headingStyle != ExportStyle::Default) {
            std::string combined;
            for (const auto& seg : line) {
                combined.append(seg.text);
            }
            const std::string_view trimmed = detail::TrimAsciiSpaces(combined);
            if (!trimmed.empty()) {
                if (headingStyle == ExportStyle::Title) {
                    out.append("# ");
                } else if (headingStyle == ExportStyle::Level1) {
                    out.append("## ");
                } else {
                    out.append("### ");
                }
                detail::AppendEscapedMarkdownText(out, trimmed);
            }
            continue;
        }

        for (const auto& seg : line) {
            switch (seg.style) {
            case ExportStyle::Bold:
            case ExportStyle::Title:
            case ExportStyle::Level1:
            case ExportStyle::Level2:
                detail::AppendMarkdownWrapped(out, seg.text, "**");
                break;
            case ExportStyle::ItalicGrey:
                detail::AppendMarkdownWrapped(out, seg.text, "*");
                break;
            case ExportStyle::Red:
                out.append("<span style=\"color:#ff0000;\">")
                   .append(EscapeHtml(seg.text))
                   .append("</span>");
                break;
            case ExportStyle::Blue:
                out.append("<span style=\"color:#0000ff;\">")
                   .append(EscapeHtml(seg.text))
                   .append("</span>");
                break;
            case ExportStyle::YellowBg:
                out.append("<mark style=\"background-color:#ffff00;color:#000000;\">")
                   .append(EscapeHtml(seg.text))
                   .append("</mark>");
                break;
            case ExportStyle::PinkBg:
                out.append("<mark style=\"background-color:#ff00ff;color:#000000;\">")
                   .append(EscapeHtml(seg.text))
                   .append("</mark>");
                break;
            case ExportStyle::LightBlueBg:
                out.append("<mark style=\"background-color:#00ffff;color:#000000;\">")
                   .append(EscapeHtml(seg.text))
                   .append("</mark>");
                break;
            case ExportStyle::Default:
            default:
                detail::AppendEscapedMarkdownText(out, seg.text);
                break;
            }
        }
    }

    return out;
}

inline std::string SerializeToHtml(
    std::string_view utf8Text,
    const std::vector<uint32_t>& compressedStyles,
    const ExportOptions& options,
    const ExportNoteMetadata& metadata = {}
) {
    std::string out;
    out.reserve(utf8Text.size() * 2 + 1024);

    const std::string escapedTitle = metadata.title.empty() ? std::string("Note") : EscapeHtml(metadata.title);

    out.append(
        "<!DOCTYPE html>\n"
        "<html lang=\"zh-CN\">\n"
        "<head>\n"
        "<meta charset=\"UTF-8\">\n"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n"
        "<title>");
    out.append(escapedTitle);
    out.append(
        "</title>\n"
        "<style>\n"
        "body { font-family: -apple-system, BlinkMacSystemFont, \"Segoe UI\", \"Microsoft YaHei\", sans-serif; "
        "line-height: 1.65; color: #1f2328; background-color: #ffffff; max-width: 860px; margin: 24px auto; padding: 0 20px; }\n"
        ".note-meta { background: #f6f8fa; border: 1px solid #d0d7de; border-radius: 6px; padding: 12px 16px; margin-bottom: 20px; font-size: 0.9em; color: #57606a; }\n"
        ".note-meta-title { font-size: 1.25em; font-weight: 700; color: #1f2328; margin: 0 0 6px 0; }\n"
        ".note-meta-row { margin: 2px 0; }\n"
        ".note-meta-tags { margin-top: 6px; display: flex; flex-wrap: wrap; gap: 6px; }\n"
        ".note-tag { display: inline-block; background: #ddf4ff; color: #0969da; border-radius: 12px; padding: 1px 10px; font-size: 0.85em; }\n"
        ".note-line { white-space: pre-wrap; word-break: break-word; min-height: 1.65em; }\n"
        ".style-bold { font-weight: 700; }\n"
        ".style-italicgrey { font-style: italic; color: #808080; }\n"
        ".style-red { color: #ff0000; }\n"
        ".style-blue { color: #0000ff; }\n"
        ".style-yellow-bg { background-color: #ffff00; color: #000000; padding: 0 2px; border-radius: 2px; }\n"
        ".style-pink-bg { background-color: #ff00ff; color: #000000; padding: 0 2px; border-radius: 2px; }\n"
        ".style-lightblue-bg { background-color: #00ffff; color: #000000; padding: 0 2px; border-radius: 2px; }\n"
        "h1.style-title { font-size: 1.75em; font-weight: 700; margin: 0.8em 0 0.4em; border-bottom: 1px solid #d8dee4; padding-bottom: 0.25em; }\n"
        "h2.style-level1 { font-size: 1.4em; font-weight: 700; margin: 0.7em 0 0.35em; }\n"
        "h3.style-level2 { font-size: 1.15em; font-weight: 700; margin: 0.6em 0 0.3em; }\n"
        "</style>\n"
        "</head>\n"
        "<body>\n");

    if (options.includeMetadata && metadata.HasAnyMetadata()) {
        out.append("<header class=\"note-meta\">\n");
        if (!metadata.title.empty()) {
            out.append("<div class=\"note-meta-title\">").append(EscapeHtml(metadata.title)).append("</div>\n");
        }
        if (!metadata.createTime.empty()) {
            out.append("<div class=\"note-meta-row\">Created: ").append(EscapeHtml(metadata.createTime)).append("</div>\n");
        }
        if (!metadata.modifyTime.empty()) {
            out.append("<div class=\"note-meta-row\">Modified: ").append(EscapeHtml(metadata.modifyTime)).append("</div>\n");
        }
        if (!metadata.url.empty()) {
            const std::string escapedUrl = EscapeHtml(metadata.url);
            out.append("<div class=\"note-meta-row\">URL: ");
            if (detail::IsSafeHttpUrl(metadata.url)) {
                out.append("<a href=\"").append(escapedUrl).append("\" target=\"_blank\" rel=\"noopener noreferrer\">")
                   .append(escapedUrl).append("</a>");
            } else {
                out.append(escapedUrl);
            }
            out.append("</div>\n");
        }
        if (!metadata.tags.empty()) {
            out.append("<div class=\"note-meta-tags\">");
            for (const std::string& tag : metadata.tags) {
                out.append("<span class=\"note-tag\">").append(EscapeHtml(tag)).append("</span>");
            }
            out.append("</div>\n");
        }
        out.append("</header>\n");
    }

    out.append("<main class=\"note-content\">\n");

    const std::vector<StyleRun> runs = NormalizeStyleRuns(utf8Text, compressedStyles);
    const auto lines = detail::SplitRunsIntoLines(utf8Text, runs);

    for (const auto& line : lines) {
        if (line.empty()) {
            out.append("<div class=\"note-line\"><br></div>\n");
            continue;
        }

        const int headingStyle = detail::DetectLineHeadingStyle(line);
        if (headingStyle != ExportStyle::Default) {
            std::string combined;
            for (const auto& seg : line) {
                combined.append(seg.text);
            }
            const std::string escaped = EscapeHtml(combined);
            if (headingStyle == ExportStyle::Title) {
                out.append("<h1 class=\"style-title\">").append(escaped).append("</h1>\n");
            } else if (headingStyle == ExportStyle::Level1) {
                out.append("<h2 class=\"style-level1\">").append(escaped).append("</h2>\n");
            } else {
                out.append("<h3 class=\"style-level2\">").append(escaped).append("</h3>\n");
            }
            continue;
        }

        out.append("<div class=\"note-line\">");
        for (const auto& seg : line) {
            const std::string escaped = EscapeHtml(seg.text);
            switch (seg.style) {
            case ExportStyle::Bold:
                out.append("<strong class=\"style-bold\">").append(escaped).append("</strong>");
                break;
            case ExportStyle::ItalicGrey:
                out.append("<em class=\"style-italicgrey\">").append(escaped).append("</em>");
                break;
            case ExportStyle::Red:
                out.append("<span class=\"style-red\">").append(escaped).append("</span>");
                break;
            case ExportStyle::Blue:
                out.append("<span class=\"style-blue\">").append(escaped).append("</span>");
                break;
            case ExportStyle::YellowBg:
                out.append("<mark class=\"style-yellow-bg\">").append(escaped).append("</mark>");
                break;
            case ExportStyle::PinkBg:
                out.append("<mark class=\"style-pink-bg\">").append(escaped).append("</mark>");
                break;
            case ExportStyle::LightBlueBg:
                out.append("<mark class=\"style-lightblue-bg\">").append(escaped).append("</mark>");
                break;
            case ExportStyle::Title:
                out.append("<strong class=\"style-title\">").append(escaped).append("</strong>");
                break;
            case ExportStyle::Level1:
                out.append("<strong class=\"style-level1\">").append(escaped).append("</strong>");
                break;
            case ExportStyle::Level2:
                out.append("<strong class=\"style-level2\">").append(escaped).append("</strong>");
                break;
            case ExportStyle::Default:
            default:
                out.append(escaped);
                break;
            }
        }
        out.append("</div>\n");
    }

    out.append("</main>\n</body>\n</html>\n");
    return out;
}

inline std::string SerializeNote(
    std::string_view utf8Text,
    const std::vector<uint32_t>& compressedStyles,
    const ExportOptions& options,
    const ExportNoteMetadata& metadata = {}
) {
    switch (options.format) {
    case ExportFormat::Html:
        return SerializeToHtml(utf8Text, compressedStyles, options, metadata);
    case ExportFormat::Markdown:
        return SerializeToMarkdown(utf8Text, compressedStyles, options, metadata);
    case ExportFormat::PlainText:
    default:
        return SerializeToPlainText(utf8Text, options, metadata);
    }
}
