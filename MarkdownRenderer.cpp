#include "MarkdownRenderer.h"

#include <md4c-html.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string_view>
#include <unordered_set>

namespace MarkdownRenderer {

namespace {

inline char ToLowerAscii(unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
}

std::string ToLowerCopy(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(ToLowerAscii(c));
    }
    return out;
}

std::string TrimAscii(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && (sv[start] == ' ' || sv[start] == '\t' || sv[start] == '\r' || sv[start] == '\n')) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && (sv[end - 1] == ' ' || sv[end - 1] == '\t' || sv[end - 1] == '\r' || sv[end - 1] == '\n')) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

// Decode basic HTML character entities (numeric & named colon/whitespace) for URL scheme validation.
std::string DecodeEntitiesForUrlCheck(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '&') {
            size_t semi = input.find(';', i + 1);
            if (semi != std::string_view::npos && semi - i <= 10) {
                std::string_view ent = input.substr(i + 1, semi - i - 1);
                if (!ent.empty() && ent[0] == '#') {
                    unsigned long code = 0;
                    bool ok = false;
                    if (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X')) {
                        ok = ent.size() > 2;
                        for (size_t k = 2; k < ent.size() && ok; ++k) {
                            unsigned char c = static_cast<unsigned char>(ent[k]);
                            if (c >= '0' && c <= '9') code = (code << 4) | (c - '0');
                            else if (c >= 'a' && c <= 'f') code = (code << 4) | (c - 'a' + 10);
                            else if (c >= 'A' && c <= 'F') code = (code << 4) | (c - 'A' + 10);
                            else ok = false;
                        }
                    } else {
                        ok = ent.size() > 1;
                        for (size_t k = 1; k < ent.size() && ok; ++k) {
                            unsigned char c = static_cast<unsigned char>(ent[k]);
                            if (c >= '0' && c <= '9') code = code * 10 + (c - '0');
                            else ok = false;
                        }
                    }
                    if (ok && code > 0 && code < 128) {
                        out.push_back(static_cast<char>(code));
                        i = semi;
                        continue;
                    }
                } else {
                    std::string lowerEnt = ToLowerCopy(ent);
                    if (lowerEnt == "colon") {
                        out.push_back(':');
                        i = semi;
                        continue;
                    } else if (lowerEnt == "tab" || lowerEnt == "newline") {
                        i = semi;
                        continue;
                    }
                }
            }
        }
        out.push_back(input[i]);
    }
    return out;
}

bool IsSafeHrefOrSrc(std::string_view rawUrl) {
    std::string decoded = DecodeEntitiesForUrlCheck(rawUrl);
    // Strip ASCII control characters and whitespace (browsers ignore tabs/newlines inside schemes).
    std::string cleaned;
    cleaned.reserve(decoded.size());
    for (unsigned char c : decoded) {
        if (c > 0x20 && c != 0x7F) {
            cleaned.push_back(ToLowerAscii(c));
        }
    }
    if (cleaned.empty()) return false;
    if (cleaned[0] == '#') return true;
    if (cleaned.starts_with("http://") || cleaned.starts_with("https://") || cleaned.starts_with("mailto:")) {
        return true;
    }
    // Check if there is a scheme before '/', '?', or '#'.
    size_t colonPos = cleaned.find(':');
    if (colonPos == std::string::npos) {
        // Relative URL without scheme; disallow protocol-relative // to prevent ambiguous external loads.
        if (cleaned.starts_with("//")) {
            return false;
        }
        return true;
    }
    size_t slashPos = cleaned.find('/');
    size_t queryPos = cleaned.find('?');
    size_t hashPos = cleaned.find('#');
    size_t firstDelim = std::min({ slashPos, queryPos, hashPos });
    if (firstDelim != std::string::npos && firstDelim < colonPos) {
        return true;
    }
    // Any other explicit scheme (javascript:, vbscript:, data:, file:, etc.) is blocked.
    return false;
}

std::string EscapeCssFontFamily(std::string_view fontFamily) {
    std::string out;
    out.reserve(fontFamily.size());
    for (char c : fontFamily) {
        if (c == '"' || c == '\'' || c == '\\' || c == '<' || c == '>' || c == ';' || c == '{' || c == '}' || c == '\r' || c == '\n') {
            continue;
        }
        out.push_back(c);
    }
    return out;
}

bool IsDropWithContentTag(const std::string& lowerTag) {
    static const std::unordered_set<std::string> kTags = {
        "script", "style", "iframe", "object", "embed",
        "applet", "noscript", "template", "svg", "math"
    };
    return kTags.count(lowerTag) > 0;
}

bool IsDropTagOnly(const std::string& lowerTag) {
    static const std::unordered_set<std::string> kTags = {
        "form", "button", "textarea", "select", "option",
        "meta", "link", "base", "frame", "frameset"
    };
    return kTags.count(lowerTag) > 0;
}

bool IsUrlAttribute(const std::string& lowerAttr) {
    return lowerAttr == "href" || lowerAttr == "src" || lowerAttr == "action" ||
           lowerAttr == "formaction" || lowerAttr == "xlink:href" || lowerAttr == "poster";
}

struct Md4cOutputBuffer {
    std::string html;
};

void Md4cProcessOutput(const MD_CHAR* text, MD_SIZE size, void* userdata) {
    auto* buf = static_cast<Md4cOutputBuffer*>(userdata);
    if (buf && text && size > 0) {
        buf->html.append(text, size);
    }
}

bool IsFenceLine(std::string_view line, char& fenceChar, size_t& fenceLen) {
    size_t i = 0;
    while (i < line.size() && i < 3 && line[i] == ' ') {
        ++i;
    }
    if (i >= line.size() || (line[i] != '`' && line[i] != '~')) {
        return false;
    }
    char ch = line[i];
    size_t count = 0;
    while (i < line.size() && line[i] == ch) {
        ++count;
        ++i;
    }
    if (count < 3) {
        return false;
    }
    // Backtick info strings cannot contain backticks in CommonMark.
    if (ch == '`') {
        for (size_t k = i; k < line.size(); ++k) {
            if (line[k] == '`') return false;
        }
    }
    fenceChar = ch;
    fenceLen = count;
    return true;
}

bool IsClosingFenceLine(std::string_view line, char expectedChar, size_t minLen) {
    size_t i = 0;
    while (i < line.size() && i < 3 && line[i] == ' ') {
        ++i;
    }
    size_t count = 0;
    while (i < line.size() && line[i] == expectedChar) {
        ++count;
        ++i;
    }
    if (count < minLen) {
        return false;
    }
    while (i < line.size()) {
        if (line[i] != ' ' && line[i] != '\t' && line[i] != '\r') {
            return false;
        }
        ++i;
    }
    return true;
}

void ReplaceAll(std::string& str, std::string_view from, std::string_view to) {
    if (from.empty()) return;
    size_t pos = 0;
    while ((pos = str.find(from, pos)) != std::string::npos) {
        str.replace(pos, from.size(), to);
        pos += to.size();
    }
}

} // namespace

bool IsMarkdownFileName(const std::string& nameUtf8) {
    std::string lower = ToLowerCopy(TrimAscii(nameUtf8));
    if (lower.ends_with("*")) {
        lower.pop_back();
    }
    return lower.ends_with(".md") || lower.ends_with(".markdown") || lower.ends_with(".mkd");
}

bool LooksLikeMarkdown(const std::string& contentUtf8) {
    if (contentUtf8.empty()) return false;

    const size_t scanLimit = std::min<size_t>(contentUtf8.size(), 16384);
    int score = 0;
    int headingScore = 0;
    int linkScore = 0;
    int quoteScore = 0;
    int inlineScore = 0;
    bool hasFence = false;
    bool hasTaskList = false;
    bool hasTableSep = false;

    size_t pos = 0;
    while (pos < scanLimit) {
        size_t eol = contentUtf8.find('\n', pos);
        if (eol == std::string::npos || eol > scanLimit) {
            eol = scanLimit;
        }
        std::string_view line(contentUtf8.data() + pos, eol - pos);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }

        // Skip up to 3 leading spaces.
        size_t i = 0;
        while (i < line.size() && i < 3 && line[i] == ' ') ++i;
        std::string_view trimmed = line.substr(i);

        // 1. Fenced code block (``` or ~~~)
        if (!hasFence) {
            char fc = 0;
            size_t fl = 0;
            if (IsFenceLine(line, fc, fl)) {
                hasFence = true;
                score += 3;
            }
        }

        // 2. ATX Heading (# Title)
        if (headingScore < 4 && !trimmed.empty() && trimmed[0] == '#') {
            size_t hashes = 0;
            while (hashes < trimmed.size() && hashes < 6 && trimmed[hashes] == '#') ++hashes;
            if (hashes >= 1 && hashes <= 6 && hashes < trimmed.size() &&
                (trimmed[hashes] == ' ' || trimmed[hashes] == '\t')) {
                std::string_view rest = trimmed.substr(hashes + 1);
                if (!TrimAscii(rest).empty()) {
                    headingScore += 2;
                    score += 2;
                }
            }
        }

        // 3. Task list (- [ ] or - [x])
        if (!hasTaskList && trimmed.size() >= 6 &&
            (trimmed[0] == '-' || trimmed[0] == '*' || trimmed[0] == '+') &&
            trimmed[1] == ' ' && trimmed[2] == '[' &&
            (trimmed[3] == ' ' || trimmed[3] == 'x' || trimmed[3] == 'X') &&
            trimmed[4] == ']' && trimmed[5] == ' ') {
            hasTaskList = true;
            score += 3;
        }

        // 4. Blockquote (> text)
        if (quoteScore < 2 && trimmed.size() >= 3 && trimmed[0] == '>' && trimmed[1] == ' ') {
            quoteScore += 1;
            score += 1;
        }

        // 5. GFM table separator (| --- | --- |)
        if (!hasTableSep && trimmed.find('|') != std::string_view::npos && trimmed.find("---") != std::string_view::npos) {
            bool allTableChars = true;
            for (char c : trimmed) {
                if (c != '|' && c != '-' && c != ':' && c != ' ' && c != '\t') {
                    allTableChars = false;
                    break;
                }
            }
            if (allTableChars) {
                hasTableSep = true;
                score += 3;
            }
        }

        // 6. Markdown link [label](url)
        if (linkScore < 4) {
            size_t lb = trimmed.find('[');
            while (lb != std::string_view::npos && linkScore < 4) {
                size_t rb = trimmed.find("](", lb + 1);
                if (rb != std::string_view::npos && rb > lb + 1) {
                    size_t rp = trimmed.find(')', rb + 2);
                    if (rp != std::string_view::npos && rp > rb + 2) {
                        linkScore += 2;
                        score += 2;
                        break;
                    }
                }
                lb = trimmed.find('[', lb + 1);
            }
        }

        // 7. Bold (**text**) or inline code (`code`)
        if (inlineScore < 2) {
            size_t b1 = trimmed.find("**");
            if (b1 != std::string_view::npos) {
                size_t b2 = trimmed.find("**", b1 + 2);
                if (b2 != std::string_view::npos && b2 > b1 + 2) {
                    inlineScore += 1;
                    score += 1;
                }
            }
        }

        if (score >= 3) {
            return true;
        }

        pos = (eol < scanLimit) ? (eol + 1) : scanLimit;
    }

    return score >= 3;
}

std::vector<HeadingItem> ExtractHeadings(const std::string& markdownUtf8) {
    std::vector<HeadingItem> items;
    if (markdownUtf8.empty()) return items;

    bool inFence = false;
    char fenceChar = 0;
    size_t fenceLen = 0;

    size_t pos = 0;
    const size_t total = markdownUtf8.size();
    while (pos < total) {
        size_t lineStart = pos;
        size_t eol = markdownUtf8.find('\n', pos);
        if (eol == std::string::npos) {
            eol = total;
        }
        std::string_view line(markdownUtf8.data() + lineStart, eol - lineStart);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }

        if (inFence) {
            if (IsClosingFenceLine(line, fenceChar, fenceLen)) {
                inFence = false;
            }
        } else {
            char newFenceChar = 0;
            size_t newFenceLen = 0;
            if (IsFenceLine(line, newFenceChar, newFenceLen)) {
                inFence = true;
                fenceChar = newFenceChar;
                fenceLen = newFenceLen;
            } else {
                size_t i = 0;
                while (i < line.size() && i < 3 && line[i] == ' ') ++i;
                if (i < line.size() && line[i] == '#') {
                    size_t hashes = 0;
                    while (i + hashes < line.size() && hashes < 7 && line[i + hashes] == '#') {
                        ++hashes;
                    }
                    if (hashes >= 1 && hashes <= 6) {
                        size_t afterHash = i + hashes;
                        if (afterHash == line.size() || line[afterHash] == ' ' || line[afterHash] == '\t') {
                            std::string_view rest = (afterHash < line.size()) ? line.substr(afterHash) : std::string_view{};
                            std::string title = TrimAscii(rest);
                            // Strip optional closing ### sequence preceded by whitespace.
                            while (!title.empty() && title.back() == '#') {
                                size_t trailEnd = title.size();
                                while (trailEnd > 0 && title[trailEnd - 1] == '#') --trailEnd;
                                if (trailEnd == 0) {
                                    title.clear();
                                    break;
                                }
                                if (title[trailEnd - 1] == ' ' || title[trailEnd - 1] == '\t') {
                                    title = TrimAscii(std::string_view(title).substr(0, trailEnd));
                                } else {
                                    break;
                                }
                            }
                            if (!title.empty()) {
                                HeadingItem item;
                                item.level = static_cast<int>(hashes);
                                item.byteOffset = static_cast<int>(lineStart);
                                item.title = std::move(title);
                                items.push_back(std::move(item));
                            }
                        }
                    }
                }
            }
        }

        pos = (eol < total) ? (eol + 1) : total;
    }

    return items;
}

std::string SanitizeHtml(const std::string& htmlUtf8) {
    std::string out;
    out.reserve(htmlUtf8.size());

    size_t i = 0;
    const size_t n = htmlUtf8.size();
    std::string skipUntilClosingTag;

    while (i < n) {
        if (htmlUtf8[i] != '<') {
            if (skipUntilClosingTag.empty()) {
                out.push_back(htmlUtf8[i]);
            }
            ++i;
            continue;
        }

        // Handle HTML comments <!-- ... -->
        if (i + 3 < n && htmlUtf8.compare(i, 4, "<!--") == 0) {
            size_t endComment = htmlUtf8.find("-->", i + 4);
            i = (endComment == std::string::npos) ? n : (endComment + 3);
            continue;
        }

        // Find end of tag '>' respecting quoted attribute values.
        size_t tagEnd = i + 1;
        char quote = 0;
        while (tagEnd < n) {
            char c = htmlUtf8[tagEnd];
            if (quote != 0) {
                if (c == quote) quote = 0;
            } else {
                if (c == '"' || c == '\'') quote = c;
                else if (c == '>') break;
            }
            ++tagEnd;
        }
        if (tagEnd >= n) {
            // Unclosed '<': emit escaped if not skipping.
            if (skipUntilClosingTag.empty()) {
                out.append("&lt;");
            }
            ++i;
            continue;
        }

        std::string_view tagInner(htmlUtf8.data() + i + 1, tagEnd - i - 1);
        size_t p = 0;
        while (p < tagInner.size() && std::isspace(static_cast<unsigned char>(tagInner[p]))) ++p;

        bool isClosing = false;
        if (p < tagInner.size() && tagInner[p] == '/') {
            isClosing = true;
            ++p;
            while (p < tagInner.size() && std::isspace(static_cast<unsigned char>(tagInner[p]))) ++p;
        }

        size_t nameStart = p;
        while (p < tagInner.size() && (std::isalnum(static_cast<unsigned char>(tagInner[p])) || tagInner[p] == '-' || tagInner[p] == ':')) {
            ++p;
        }
        std::string tagName = ToLowerCopy(tagInner.substr(nameStart, p - nameStart));

        if (!skipUntilClosingTag.empty()) {
            if (isClosing && tagName == skipUntilClosingTag) {
                skipUntilClosingTag.clear();
            }
            i = tagEnd + 1;
            continue;
        }

        if (tagName.empty()) {
            i = tagEnd + 1;
            continue;
        }

        bool selfClosing = false;
        size_t trimEnd = tagInner.size();
        while (trimEnd > p && std::isspace(static_cast<unsigned char>(tagInner[trimEnd - 1]))) --trimEnd;
        if (trimEnd > p && tagInner[trimEnd - 1] == '/') {
            selfClosing = true;
            --trimEnd;
        }

        if (IsDropWithContentTag(tagName)) {
            if (!isClosing && !selfClosing) {
                skipUntilClosingTag = tagName;
            }
            i = tagEnd + 1;
            continue;
        }

        if (IsDropTagOnly(tagName)) {
            i = tagEnd + 1;
            continue;
        }

        if (isClosing) {
            if (tagName != "input") {
                out.append("</");
                out.append(tagName);
                out.push_back('>');
            }
            i = tagEnd + 1;
            continue;
        }

        // Parse attributes cleanly.
        struct Attr {
            std::string name;
            std::string value;
            bool hasValue = false;
        };
        std::vector<Attr> attrs;
        size_t ap = p;
        while (ap < trimEnd) {
            while (ap < trimEnd && std::isspace(static_cast<unsigned char>(tagInner[ap]))) ++ap;
            if (ap >= trimEnd) break;

            size_t aStart = ap;
            while (ap < trimEnd && !std::isspace(static_cast<unsigned char>(tagInner[ap])) &&
                   tagInner[ap] != '=' && tagInner[ap] != '/') {
                ++ap;
            }
            std::string attrName = ToLowerCopy(tagInner.substr(aStart, ap - aStart));
            if (attrName.empty()) {
                ++ap;
                continue;
            }

            while (ap < trimEnd && std::isspace(static_cast<unsigned char>(tagInner[ap]))) ++ap;
            bool hasVal = false;
            std::string attrVal;
            if (ap < trimEnd && tagInner[ap] == '=') {
                hasVal = true;
                ++ap;
                while (ap < trimEnd && std::isspace(static_cast<unsigned char>(tagInner[ap]))) ++ap;
                if (ap < trimEnd && (tagInner[ap] == '"' || tagInner[ap] == '\'')) {
                    char q = tagInner[ap++];
                    size_t vStart = ap;
                    while (ap < trimEnd && tagInner[ap] != q) ++ap;
                    attrVal = std::string(tagInner.substr(vStart, ap - vStart));
                    if (ap < trimEnd && tagInner[ap] == q) ++ap;
                } else {
                    size_t vStart = ap;
                    while (ap < trimEnd && !std::isspace(static_cast<unsigned char>(tagInner[ap]))) ++ap;
                    attrVal = std::string(tagInner.substr(vStart, ap - vStart));
                }
            }

            // Drop inline event handlers and dangerous attributes.
            if (attrName.starts_with("on") || attrName == "srcdoc" || attrName == "formaction") {
                continue;
            }
            if (IsUrlAttribute(attrName)) {
                if (!IsSafeHrefOrSrc(attrVal)) {
                    continue;
                }
            }
            attrs.push_back({ std::move(attrName), std::move(attrVal), hasVal });
        }

        // Only allow <input type="checkbox" disabled ...> for GFM task lists.
        if (tagName == "input") {
            bool isCheckbox = false;
            bool isChecked = false;
            for (const auto& a : attrs) {
                if (a.name == "type" && ToLowerCopy(a.value) == "checkbox") {
                    isCheckbox = true;
                } else if (a.name == "checked") {
                    isChecked = true;
                }
            }
            if (isCheckbox) {
                out.append("<input type=\"checkbox\" class=\"task-list-item-checkbox\" disabled");
                if (isChecked) {
                    out.append(" checked");
                }
                out.append(">");
            }
            i = tagEnd + 1;
            continue;
        }

        // Emit sanitized start tag.
        out.push_back('<');
        out.append(tagName);
        for (const auto& a : attrs) {
            out.push_back(' ');
            out.append(a.name);
            if (a.hasValue) {
                out.append("=\"");
                for (char c : a.value) {
                    if (c == '"') out.append("&quot;");
                    else out.push_back(c);
                }
                out.push_back('"');
            }
        }
        if (selfClosing) {
            out.append(" /");
        }
        out.push_back('>');

        i = tagEnd + 1;
    }

    return out;
}

std::string RenderToHtmlFragment(const std::string& markdownUtf8) {
    if (markdownUtf8.empty()) {
        return {};
    }

    Md4cOutputBuffer buffer;
    buffer.html.reserve(markdownUtf8.size() + markdownUtf8.size() / 2);

    const unsigned parserFlags =
        MD_DIALECT_GITHUB |
        MD_FLAG_NOHTMLBLOCKS |
        MD_FLAG_NOHTMLSPANS;
    const unsigned rendererFlags = MD_HTML_FLAG_SKIP_UTF8_BOM;

    int rc = md_html(
        markdownUtf8.data(),
        static_cast<MD_SIZE>(markdownUtf8.size()),
        &Md4cProcessOutput,
        &buffer,
        parserFlags,
        rendererFlags
    );
    if (rc != 0) {
        return {};
    }

    return SanitizeHtml(buffer.html);
}

std::string RenderToFullHtml(const std::string& markdownUtf8, bool isDark,
                             const std::string& fontFamilyUtf8, int fontSizePt) {
    const std::string body = RenderToHtmlFragment(markdownUtf8);

    const char* bgColor       = isDark ? "#1E1E1E" : "#FFFFFF";
    const char* textColor     = isDark ? "#D4D4D4" : "#1F2328";
    const char* mutedColor    = isDark ? "#9A9A9A" : "#59636E";
    const char* headingBorder = isDark ? "#333337" : "#D8DEE4";
    const char* linkColor     = isDark ? "#569CD6" : "#0969DA";
    const char* codeBg        = isDark ? "#252526" : "#F6F8FA";
    const char* preBg         = isDark ? "#252526" : "#F6F8FA";
    const char* borderColor   = isDark ? "#3E3E42" : "#D0D7DE";
    const char* quoteBorder   = isDark ? "#4E9A06" : "#0969DA";
    const char* quoteBg       = isDark ? "#232629" : "#F6F8FA";
    const char* tableAltBg    = isDark ? "#242426" : "#F6F8FA";
    const char* hrColor       = isDark ? "#3E3E42" : "#D8DEE4";
    const char* scrollTrack   = isDark ? "#1E1E1E" : "#F5F5F5";
    const char* scrollThumb   = isDark ? "#424242" : "#C1C1C1";

    std::string customFont = EscapeCssFontFamily(fontFamilyUtf8);
    std::string fontStack = customFont.empty()
        ? "-apple-system, BlinkMacSystemFont, \"Segoe UI\", \"Microsoft YaHei\", Helvetica, Arial, sans-serif"
        : ("\"" + customFont + "\", -apple-system, BlinkMacSystemFont, \"Segoe UI\", \"Microsoft YaHei\", sans-serif");
    int safeFontSize = std::clamp(fontSizePt, 8, 36);

    std::string html;
    html.reserve(body.size() + 3072);
    html += "<!DOCTYPE html>\n<html lang=\"zh-CN\">\n<head>\n<meta charset=\"utf-8\">\n";
    html += "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; style-src 'unsafe-inline'; img-src https: http: data:;\">\n";
    html += "<style>\n";
    html += ":root { color-scheme: ";
    html += isDark ? "dark" : "light";
    html += "; }\n";
    html += "html, body { margin: 0; padding: 0; background: ";
    html += bgColor;
    html += "; color: ";
    html += textColor;
    html += "; font-family: ";
    html += fontStack;
    html += "; font-size: ";
    html += std::to_string(safeFontSize);
    html += "pt; line-height: 1.65; word-wrap: break-word; }\n";
    html += ".markdown-body { max-width: 920px; margin: 0 auto; padding: 20px 28px 40px 28px; box-sizing: border-box; }\n";
    html += "h1, h2, h3, h4, h5, h6 { margin-top: 1.3em; margin-bottom: 0.55em; font-weight: 600; line-height: 1.3; }\n";
    html += "h1 { font-size: 1.85em; padding-bottom: 0.3em; border-bottom: 1px solid ";
    html += headingBorder;
    html += "; }\n";
    html += "h2 { font-size: 1.45em; padding-bottom: 0.25em; border-bottom: 1px solid ";
    html += headingBorder;
    html += "; }\n";
    html += "h3 { font-size: 1.22em; }\n";
    html += "h4 { font-size: 1.05em; }\n";
    html += "p, ul, ol, blockquote, table, pre { margin-top: 0; margin-bottom: 0.9em; }\n";
    html += "a { color: ";
    html += linkColor;
    html += "; text-decoration: none; }\n";
    html += "a:hover { text-decoration: underline; }\n";
    html += "code { font-family: \"Cascadia Code\", \"JetBrains Mono\", Consolas, \"Courier New\", monospace; font-size: 0.9em; background: ";
    html += codeBg;
    html += "; padding: 0.15em 0.38em; border-radius: 4px; }\n";
    html += "pre { background: ";
    html += preBg;
    html += "; border: 1px solid ";
    html += borderColor;
    html += "; border-radius: 6px; padding: 12px 14px; overflow-x: auto; line-height: 1.45; }\n";
    html += "pre code { background: transparent; padding: 0; border-radius: 0; font-size: 0.88em; }\n";
    html += "blockquote { margin-left: 0; padding: 0.45em 1em; color: ";
    html += mutedColor;
    html += "; background: ";
    html += quoteBg;
    html += "; border-left: 4px solid ";
    html += quoteBorder;
    html += "; border-radius: 0 4px 4px 0; }\n";
    html += "blockquote > :last-child { margin-bottom: 0; }\n";
    html += "ul, ol { padding-left: 1.8em; }\n";
    html += "li.task-list-item { list-style-type: none; margin-left: -1.3em; }\n";
    html += "input.task-list-item-checkbox { margin-right: 0.5em; vertical-align: middle; }\n";
    html += "table { border-collapse: collapse; width: 100%; overflow-x: auto; display: block; }\n";
    html += "th, td { border: 1px solid ";
    html += borderColor;
    html += "; padding: 6px 12px; text-align: left; }\n";
    html += "th { font-weight: 600; background: ";
    html += tableAltBg;
    html += "; }\n";
    html += "tr:nth-child(even) td { background: ";
    html += tableAltBg;
    html += "; }\n";
    html += "hr { border: 0; height: 1px; background: ";
    html += hrColor;
    html += "; margin: 1.5em 0; }\n";
    html += "del { color: ";
    html += mutedColor;
    html += "; }\n";
    html += "img { max-width: 100%; height: auto; }\n";
    html += "::-webkit-scrollbar { width: 10px; height: 10px; }\n";
    html += "::-webkit-scrollbar-track { background: ";
    html += scrollTrack;
    html += "; }\n";
    html += "::-webkit-scrollbar-thumb { background: ";
    html += scrollThumb;
    html += "; border-radius: 5px; }\n";
    html += "</style>\n</head>\n<body>\n<article class=\"markdown-body\">\n";
    html += body;
    html += "\n</article>\n</body>\n</html>";
    return html;
}

std::string RenderToSimpleHtml(const std::string& markdownUtf8, bool isDark) {
    std::string body = RenderToHtmlFragment(markdownUtf8);

    // wxHtmlWindow does not render <input type="checkbox"> widgets reliably; substitute Unicode checkboxes.
    ReplaceAll(body, "<input type=\"checkbox\" class=\"task-list-item-checkbox\" disabled checked>", "&#9745; ");
    ReplaceAll(body, "<input type=\"checkbox\" class=\"task-list-item-checkbox\" disabled>", "&#9744; ");
    // Add basic table borders for wxHtmlWindow which ignores CSS.
    ReplaceAll(body, "<table>", "<table border=\"1\" cellpadding=\"4\" cellspacing=\"0\">");

    const char* bgColor   = isDark ? "#1E1E1E" : "#FFFFFF";
    const char* textColor = isDark ? "#D4D4D4" : "#000000";
    const char* linkColor = isDark ? "#569CD6" : "#0969DA";

    std::string html;
    html.reserve(body.size() + 256);
    html += "<html><head><meta charset=\"utf-8\"></head>";
    html += "<body bgcolor=\"";
    html += bgColor;
    html += "\" text=\"";
    html += textColor;
    html += "\" link=\"";
    html += linkColor;
    html += "\">";
    html += body;
    html += "</body></html>";
    return html;
}

bool IsSafeExternalUrl(const std::string& urlUtf8) {
    std::string trimmed = TrimAscii(urlUtf8);
    if (trimmed.empty()) return false;
    std::string lower = ToLowerCopy(trimmed);
    return lower.starts_with("http://") || lower.starts_with("https://");
}

} // namespace MarkdownRenderer
