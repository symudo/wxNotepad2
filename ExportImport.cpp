#include "ExportImport.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <picojson/picojson.h>
#include <sstream>

namespace wxnp {

namespace {

std::string ToLowerAscii(const std::string& s) {
    std::string out = s;
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return out;
}

std::string TrimAscii(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string StripUtf8Bom(const std::string& s) {
    if (s.size() >= 3 &&
        static_cast<unsigned char>(s[0]) == 0xEF &&
        static_cast<unsigned char>(s[1]) == 0xBB &&
        static_cast<unsigned char>(s[2]) == 0xBF) {
        return s.substr(3);
    }
    return s;
}

void AppendUtf8CodePoint(std::string& out, uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
        return;
    }
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

std::string DecodeHtmlEntities(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    size_t i = 0;
    while (i < input.size()) {
        if (input[i] == '&') {
            size_t semi = input.find(';', i + 1);
            if (semi != std::string::npos && semi - i <= 12) {
                std::string ent = input.substr(i + 1, semi - i - 1);
                if (ent == "amp") {
                    out.push_back('&');
                    i = semi + 1;
                    continue;
                } else if (ent == "lt") {
                    out.push_back('<');
                    i = semi + 1;
                    continue;
                } else if (ent == "gt") {
                    out.push_back('>');
                    i = semi + 1;
                    continue;
                } else if (ent == "quot") {
                    out.push_back('"');
                    i = semi + 1;
                    continue;
                } else if (ent == "apos" || ent == "#39") {
                    out.push_back('\'');
                    i = semi + 1;
                    continue;
                } else if (ent == "nbsp") {
                    out.push_back(' ');
                    i = semi + 1;
                    continue;
                } else if (ent.size() >= 2 && ent[0] == '#') {
                    uint32_t cp = 0;
                    bool ok = false;
                    if (ent.size() >= 3 && (ent[1] == 'x' || ent[1] == 'X')) {
                        char* endPtr = nullptr;
                        unsigned long val = std::strtoul(ent.c_str() + 2, &endPtr, 16);
                        if (endPtr && *endPtr == '\0') {
                            cp = static_cast<uint32_t>(val);
                            ok = true;
                        }
                    } else {
                        char* endPtr = nullptr;
                        unsigned long val = std::strtoul(ent.c_str() + 1, &endPtr, 10);
                        if (endPtr && *endPtr == '\0') {
                            cp = static_cast<uint32_t>(val);
                            ok = true;
                        }
                    }
                    if (ok && cp > 0) {
                        AppendUtf8CodePoint(out, cp);
                        i = semi + 1;
                        continue;
                    }
                }
            }
        }
        out.push_back(input[i]);
        ++i;
    }
    return out;
}

std::string UnquoteYamlScalar(const std::string& raw) {
    std::string s = TrimAscii(raw);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        std::string out;
        out.reserve(s.size() - 2);
        for (size_t i = 1; i + 1 < s.size(); ++i) {
            if (s[i] == '\\' && i + 2 < s.size()) {
                char next = s[++i];
                switch (next) {
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                default: out.push_back(next); break;
                }
            } else {
                out.push_back(s[i]);
            }
        }
        return out;
    }
    if (s.size() >= 2 && s.front() == '\'' && s.back() == '\'') {
        std::string out;
        out.reserve(s.size() - 2);
        for (size_t i = 1; i + 1 < s.size(); ++i) {
            if (s[i] == '\'' && i + 2 < s.size() && s[i + 1] == '\'') {
                out.push_back('\'');
                ++i;
            } else {
                out.push_back(s[i]);
            }
        }
        return out;
    }
    return s;
}

void AddUniqueTag(std::vector<std::string>& tags, const std::string& rawTag) {
    std::string t = TrimAscii(rawTag);
    if (t.empty()) return;
    if (std::find(tags.begin(), tags.end(), t) == tags.end()) {
        tags.push_back(t);
    }
}

void ParseInlineTagList(const std::string& raw, std::vector<std::string>& tags) {
    std::string s = TrimAscii(raw);
    if (s.empty()) return;
    if (s.size() >= 2 && s.front() == '[' && s.back() == ']') {
        s = s.substr(1, s.size() - 2);
    }
    std::string cur;
    bool inSingle = false;
    bool inDouble = false;
    bool escaped = false;
    for (size_t i = 0; i < s.size(); ++i) {
        char ch = s[i];
        if (escaped) {
            cur.push_back(ch);
            escaped = false;
            continue;
        }
        if (inDouble && ch == '\\') {
            cur.push_back(ch);
            escaped = true;
            continue;
        }
        if (!inSingle && ch == '"') {
            inDouble = !inDouble;
            cur.push_back(ch);
            continue;
        }
        if (!inDouble && ch == '\'') {
            inSingle = !inSingle;
            cur.push_back(ch);
            continue;
        }
        if (!inSingle && !inDouble && ch == ',') {
            AddUniqueTag(tags, UnquoteYamlScalar(cur));
            cur.clear();
            continue;
        }
        cur.push_back(ch);
    }
    if (!cur.empty()) {
        AddUniqueTag(tags, UnquoteYamlScalar(cur));
    }
}

struct ByteLine {
    size_t start = 0;
    size_t visibleEnd = 0;
};

std::vector<ByteLine> SplitLinesWithByteOffsets(const std::string& content) {
    std::vector<ByteLine> lines;
    size_t pos = 0;
    while (pos <= content.size()) {
        size_t nl = content.find('\n', pos);
        size_t lineEnd = (nl == std::string::npos) ? content.size() : nl;
        size_t visEnd = lineEnd;
        if (visEnd > pos && content[visEnd - 1] == '\r') {
            --visEnd;
        }
        lines.push_back({ pos, visEnd });
        if (nl == std::string::npos) {
            break;
        }
        pos = nl + 1;
    }
    return lines;
}

std::vector<StyleRun> SliceRunsForLine(
    const std::vector<StyleRun>& allRuns,
    size_t lineStart,
    size_t lineEnd
) {
    std::vector<StyleRun> result;
    if (lineEnd <= lineStart) return result;
    int ls = static_cast<int>(lineStart);
    int le = static_cast<int>(lineEnd);
    for (const auto& r : allRuns) {
        if (r.endPos <= ls) continue;
        if (r.startPos >= le) break;
        int s = (std::max)(r.startPos, ls);
        int e = (std::min)(r.endPos, le);
        if (e > s) {
            result.push_back({ s, e, r.styleId });
        }
    }
    return result;
}

std::string WrapMarkdownInline(const std::string& seg, const char* delim) {
    size_t lead = 0;
    while (lead < seg.size() && (seg[lead] == ' ' || seg[lead] == '\t')) {
        ++lead;
    }
    size_t trail = seg.size();
    while (trail > lead && (seg[trail - 1] == ' ' || seg[trail - 1] == '\t')) {
        --trail;
    }
    if (lead == trail) {
        return seg;
    }
    return seg.substr(0, lead) + delim + seg.substr(lead, trail - lead) + delim + seg.substr(trail);
}

std::string RenderMarkdownInlineRun(const std::string& seg, int styleId) {
    if (seg.empty()) return {};
    switch (styleId) {
    case STYLE_BOLD:
        return WrapMarkdownInline(seg, "**");
    case STYLE_ITALICGREY:
        return WrapMarkdownInline(seg, "*");
    case STYLE_YELLOW_BG:
        return WrapMarkdownInline(seg, "==");
    case STYLE_RED:
        return "<span style=\"color:#d93025\" data-wxnp-style=\"red\">" + EscapeHtml(seg) + "</span>";
    case STYLE_BLUE:
        return "<span style=\"color:#1a73e8\" data-wxnp-style=\"blue\">" + EscapeHtml(seg) + "</span>";
    case STYLE_PINK_BG:
        return "<mark style=\"background-color:#ff80ff\" data-wxnp-style=\"pink_bg\">" + EscapeHtml(seg) + "</mark>";
    case STYLE_LIGHTBLUE_BG:
        return "<mark style=\"background-color:#80ffff\" data-wxnp-style=\"lightblue_bg\">" + EscapeHtml(seg) + "</mark>";
    case STYLE_TITLE:
    case STYLE_LEVEL1:
    case STYLE_LEVEL2:
        return WrapMarkdownInline(seg, "**");
    default:
        return seg;
    }
}

std::string RenderHtmlInlineRun(const std::string& seg, int styleId) {
    if (seg.empty()) return {};
    std::string esc = EscapeHtml(seg);
    switch (styleId) {
    case STYLE_BOLD:
        return "<strong class=\"wxnp-bold\">" + esc + "</strong>";
    case STYLE_ITALICGREY:
        return "<em class=\"wxnp-italicgrey\">" + esc + "</em>";
    case STYLE_RED:
        return "<span class=\"wxnp-red\">" + esc + "</span>";
    case STYLE_BLUE:
        return "<span class=\"wxnp-blue\">" + esc + "</span>";
    case STYLE_YELLOW_BG:
        return "<mark class=\"wxnp-yellow-bg\">" + esc + "</mark>";
    case STYLE_PINK_BG:
        return "<mark class=\"wxnp-pink-bg\">" + esc + "</mark>";
    case STYLE_LIGHTBLUE_BG:
        return "<mark class=\"wxnp-lightblue-bg\">" + esc + "</mark>";
    case STYLE_TITLE:
        return "<strong class=\"wxnp-title\">" + esc + "</strong>";
    case STYLE_LEVEL1:
        return "<strong class=\"wxnp-level1\">" + esc + "</strong>";
    case STYLE_LEVEL2:
        return "<strong class=\"wxnp-level2\">" + esc + "</strong>";
    default:
        return esc;
    }
}

const char* kSharedHtmlCss = R"CSS(
:root {
  color-scheme: light dark;
  --bg: #f7f8fa;
  --surface: #ffffff;
  --text: #1f2328;
  --muted: #59636e;
  --border: #d8dee4;
  --accent: #0969da;
  --badge-bg: #eef2f6;
  --badge-text: #24292f;
}
@media (prefers-color-scheme: dark) {
  :root {
    --bg: #0d1117;
    --surface: #161b22;
    --text: #e6edf3;
    --muted: #8b949e;
    --border: #30363d;
    --accent: #58a6ff;
    --badge-bg: #21262d;
    --badge-text: #c9d1d9;
  }
}
* { box-sizing: border-box; }
body {
  margin: 0;
  padding: 28px 16px 48px;
  background: var(--bg);
  color: var(--text);
  font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", "Microsoft YaHei", "PingFang SC", sans-serif;
  line-height: 1.7;
}
.container {
  max-width: 860px;
  margin: 0 auto;
  background: var(--surface);
  border: 1px solid var(--border);
  border-radius: 10px;
  padding: 28px 34px;
  box-shadow: 0 2px 10px rgba(0, 0, 0, 0.05);
}
.breadcrumb {
  margin-bottom: 14px;
  font-size: 0.9rem;
}
.breadcrumb a {
  color: var(--accent);
  text-decoration: none;
}
.breadcrumb a:hover { text-decoration: underline; }
.note-meta {
  border-bottom: 1px solid var(--border);
  padding-bottom: 16px;
  margin-bottom: 22px;
}
.note-meta h1 {
  margin: 0 0 10px;
  font-size: 1.75rem;
  line-height: 1.3;
  word-break: break-word;
}
.meta-row {
  display: flex;
  flex-wrap: wrap;
  gap: 8px 16px;
  font-size: 0.86rem;
  color: var(--muted);
  margin-top: 6px;
}
.meta-row a {
  color: var(--accent);
  word-break: break-all;
}
.tags {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
  margin-top: 8px;
}
.tag {
  display: inline-block;
  padding: 2px 9px;
  border-radius: 999px;
  background: var(--badge-bg);
  color: var(--badge-text);
  font-size: 0.82rem;
  border: 1px solid var(--border);
}
.note-body {
  font-size: 1rem;
  word-break: break-word;
}
.note-line {
  white-space: pre-wrap;
  min-height: 1.5em;
}
h1.wxnp-title { font-size: 1.65rem; font-weight: 700; margin: 0.7em 0 0.35em; line-height: 1.35; }
h2.wxnp-level1 { font-size: 1.35rem; font-weight: 700; margin: 0.65em 0 0.3em; line-height: 1.4; }
h3.wxnp-level2 { font-size: 1.15rem; font-weight: 700; margin: 0.55em 0 0.25em; line-height: 1.45; }
.wxnp-bold { font-weight: 700; }
.wxnp-italicgrey { font-style: italic; color: #8c959f; }
.wxnp-red { color: #d93025; }
.wxnp-blue { color: #1a73e8; }
mark.wxnp-yellow-bg { background-color: #fff176; color: #1f2328; padding: 0 2px; border-radius: 2px; }
mark.wxnp-pink-bg { background-color: #ff80ff; color: #1f2328; padding: 0 2px; border-radius: 2px; }
mark.wxnp-lightblue-bg { background-color: #80ffff; color: #1f2328; padding: 0 2px; border-radius: 2px; }
.index-list {
  list-style: none;
  padding-left: 0;
  margin: 0;
}
.index-list ul {
  list-style: none;
  padding-left: 22px;
  margin: 4px 0 8px;
  border-left: 1px solid var(--border);
}
.index-list li {
  margin: 6px 0;
}
.index-list a {
  color: var(--accent);
  text-decoration: none;
  font-weight: 500;
}
.index-list a:hover { text-decoration: underline; }
.index-badge {
  display: inline-block;
  font-size: 0.75rem;
  color: var(--muted);
  margin-right: 6px;
}
)CSS";

void RenderHtmlIndexEntries(std::ostringstream& oss, const std::vector<HtmlIndexEntry>& entries) {
    if (entries.empty()) return;
    oss << "<ul class=\"index-list\">\n";
    for (const auto& entry : entries) {
        oss << "<li>";
        if (entry.isFolder) {
            oss << "<span class=\"index-badge\">[文件夹]</span>";
        } else {
            oss << "<span class=\"index-badge\">[笔记]</span>";
        }
        oss << "<a href=\"" << EscapeHtml(entry.relativeHref) << "\">"
            << EscapeHtml(entry.title) << "</a>";
        if (!entry.children.empty()) {
            oss << "\n";
            RenderHtmlIndexEntries(oss, entry.children);
        }
        oss << "</li>\n";
    }
    oss << "</ul>\n";
}

// Helper for building plainText + StyleRuns sequentially.
struct StyledTextBuilder {
    std::string text;
    std::vector<StyleRun> runs;

    void Append(const std::string& chunk, int styleId) {
        if (chunk.empty()) return;
        int start = static_cast<int>(text.size());
        text.append(chunk);
        int end = static_cast<int>(text.size());
        if (!runs.empty() && runs.back().styleId == styleId && runs.back().endPos == start) {
            runs.back().endPos = end;
        } else {
            runs.push_back({ start, end, styleId });
        }
    }

    void AppendChar(char c, int styleId) {
        int start = static_cast<int>(text.size());
        text.push_back(c);
        int end = static_cast<int>(text.size());
        if (!runs.empty() && runs.back().styleId == styleId && runs.back().endPos == start) {
            runs.back().endPos = end;
        } else {
            runs.push_back({ start, end, styleId });
        }
    }
};

std::string ExtractHtmlAttr(const std::string& tagContent, const std::string& attrName) {
    std::string lowerTag = ToLowerAscii(tagContent);
    std::string target = ToLowerAscii(attrName);
    size_t pos = 0;
    while (pos < lowerTag.size()) {
        size_t found = lowerTag.find(target, pos);
        if (found == std::string::npos) return {};
        // Ensure word boundary before attribute name
        if (found > 0 && (std::isalnum(static_cast<unsigned char>(lowerTag[found - 1])) ||
                          lowerTag[found - 1] == '-' || lowerTag[found - 1] == '_')) {
            pos = found + target.size();
            continue;
        }
        size_t p = found + target.size();
        while (p < lowerTag.size() && std::isspace(static_cast<unsigned char>(lowerTag[p]))) ++p;
        if (p >= lowerTag.size() || lowerTag[p] != '=') {
            pos = p;
            continue;
        }
        ++p;
        while (p < lowerTag.size() && std::isspace(static_cast<unsigned char>(lowerTag[p]))) ++p;
        if (p >= lowerTag.size()) return {};
        if (tagContent[p] == '"' || tagContent[p] == '\'') {
            char quote = tagContent[p++];
            size_t endQ = tagContent.find(quote, p);
            if (endQ == std::string::npos) {
                return DecodeHtmlEntities(tagContent.substr(p));
            }
            return DecodeHtmlEntities(tagContent.substr(p, endQ - p));
        } else {
            size_t endVal = p;
            while (endVal < tagContent.size() &&
                   !std::isspace(static_cast<unsigned char>(tagContent[endVal])) &&
                   tagContent[endVal] != '>' && tagContent[endVal] != '/') {
                ++endVal;
            }
            return DecodeHtmlEntities(tagContent.substr(p, endVal - p));
        }
    }
    return {};
}

int StyleFromTagAndAttrs(const std::string& tagNameLower, const std::string& rawAttrs) {
    std::string dataStyle = ToLowerAscii(TrimAscii(ExtractHtmlAttr(rawAttrs, "data-wxnp-style")));
    if (dataStyle == "bold") return STYLE_BOLD;
    if (dataStyle == "italicgrey") return STYLE_ITALICGREY;
    if (dataStyle == "red") return STYLE_RED;
    if (dataStyle == "blue") return STYLE_BLUE;
    if (dataStyle == "yellow_bg") return STYLE_YELLOW_BG;
    if (dataStyle == "pink_bg") return STYLE_PINK_BG;
    if (dataStyle == "lightblue_bg") return STYLE_LIGHTBLUE_BG;
    if (dataStyle == "title") return STYLE_TITLE;
    if (dataStyle == "level1") return STYLE_LEVEL1;
    if (dataStyle == "level2") return STYLE_LEVEL2;

    std::string cls = " " + ToLowerAscii(ExtractHtmlAttr(rawAttrs, "class")) + " ";
    if (cls.find(" wxnp-title ") != std::string::npos) return STYLE_TITLE;
    if (cls.find(" wxnp-level1 ") != std::string::npos) return STYLE_LEVEL1;
    if (cls.find(" wxnp-level2 ") != std::string::npos) return STYLE_LEVEL2;
    if (cls.find(" wxnp-bold ") != std::string::npos) return STYLE_BOLD;
    if (cls.find(" wxnp-italicgrey ") != std::string::npos) return STYLE_ITALICGREY;
    if (cls.find(" wxnp-red ") != std::string::npos) return STYLE_RED;
    if (cls.find(" wxnp-blue ") != std::string::npos) return STYLE_BLUE;
    if (cls.find(" wxnp-yellow-bg ") != std::string::npos) return STYLE_YELLOW_BG;
    if (cls.find(" wxnp-pink-bg ") != std::string::npos) return STYLE_PINK_BG;
    if (cls.find(" wxnp-lightblue-bg ") != std::string::npos) return STYLE_LIGHTBLUE_BG;

    std::string css = ToLowerAscii(ExtractHtmlAttr(rawAttrs, "style"));
    if (!css.empty()) {
        if (css.find("#ff80ff") != std::string::npos || css.find("#ff00ff") != std::string::npos ||
            css.find("magenta") != std::string::npos || css.find("pink") != std::string::npos) {
            return STYLE_PINK_BG;
        }
        if (css.find("#80ffff") != std::string::npos || css.find("#00ffff") != std::string::npos ||
            css.find("cyan") != std::string::npos || css.find("lightblue") != std::string::npos) {
            return STYLE_LIGHTBLUE_BG;
        }
        if (css.find("background") != std::string::npos &&
            (css.find("yellow") != std::string::npos || css.find("#fff176") != std::string::npos ||
             css.find("#ffff00") != std::string::npos)) {
            return STYLE_YELLOW_BG;
        }
        if (css.find("#d93025") != std::string::npos || css.find("color:red") != std::string::npos ||
            css.find("color: red") != std::string::npos) {
            return STYLE_RED;
        }
        if (css.find("#1a73e8") != std::string::npos || css.find("color:blue") != std::string::npos ||
            css.find("color: blue") != std::string::npos) {
            return STYLE_BLUE;
        }
    }

    if (tagNameLower == "h1") return STYLE_TITLE;
    if (tagNameLower == "h2") return STYLE_LEVEL1;
    if (tagNameLower == "h3" || tagNameLower == "h4" || tagNameLower == "h5" || tagNameLower == "h6") {
        return STYLE_LEVEL2;
    }
    if (tagNameLower == "strong" || tagNameLower == "b") return STYLE_BOLD;
    if (tagNameLower == "em" || tagNameLower == "i") return STYLE_ITALICGREY;
    if (tagNameLower == "mark") return STYLE_YELLOW_BG;
    return -1; // inherit
}

void ParseMarkdownInline(const std::string& line, int baseStyle, StyledTextBuilder& builder) {
    size_t i = 0;
    const size_t n = line.size();
    while (i < n) {
        // 1. Inline HTML <span ...>...</span> or <mark ...>...</mark>
        if (line[i] == '<') {
            std::string lowerRest = ToLowerAscii(line.substr(i, (std::min)(static_cast<size_t>(6), n - i)));
            bool isSpan = (lowerRest.rfind("<span", 0) == 0 && (i + 5 == n || std::isspace(static_cast<unsigned char>(line[i + 5])) || line[i + 5] == '>'));
            bool isMark = (lowerRest.rfind("<mark", 0) == 0 && (i + 5 == n || std::isspace(static_cast<unsigned char>(line[i + 5])) || line[i + 5] == '>'));
            if (isSpan || isMark) {
                size_t openEnd = line.find('>', i);
                if (openEnd != std::string::npos) {
                    const std::string tagName = isSpan ? "span" : "mark";
                    const std::string closeTag = isSpan ? "</span>" : "</mark>";
                    std::string lowerFromOpen = ToLowerAscii(line.substr(openEnd + 1));
                    size_t closeRel = lowerFromOpen.find(closeTag);
                    if (closeRel != std::string::npos) {
                        std::string attrs = line.substr(i + 5, openEnd - (i + 5));
                        int mapped = StyleFromTagAndAttrs(tagName, attrs);
                        if (mapped < 0) mapped = baseStyle;
                        std::string inner = DecodeHtmlEntities(line.substr(openEnd + 1, closeRel));
                        builder.Append(inner, mapped);
                        i = openEnd + 1 + closeRel + closeTag.size();
                        continue;
                    }
                }
            }
        }

        // 2. Highlight ==text==
        if (i + 1 < n && line[i] == '=' && line[i + 1] == '=') {
            size_t closePos = line.find("==", i + 2);
            if (closePos != std::string::npos && closePos > i + 2) {
                builder.Append(line.substr(i + 2, closePos - (i + 2)), STYLE_YELLOW_BG);
                i = closePos + 2;
                continue;
            }
        }

        // 3. Bold **text** or __text__
        if (i + 1 < n && ((line[i] == '*' && line[i + 1] == '*') || (line[i] == '_' && line[i + 1] == '_'))) {
            std::string delim = line.substr(i, 2);
            size_t closePos = line.find(delim, i + 2);
            if (closePos != std::string::npos && closePos > i + 2) {
                builder.Append(line.substr(i + 2, closePos - (i + 2)), STYLE_BOLD);
                i = closePos + 2;
                continue;
            }
        }

        // 4. Italic *text* or _text_
        if (line[i] == '*' || line[i] == '_') {
            char delim = line[i];
            if (i + 1 < n && line[i + 1] != delim && line[i + 1] != ' ') {
                size_t closePos = line.find(delim, i + 1);
                if (closePos != std::string::npos && closePos > i + 1 && line[closePos - 1] != ' ') {
                    builder.Append(line.substr(i + 1, closePos - (i + 1)), STYLE_ITALICGREY);
                    i = closePos + 1;
                    continue;
                }
            }
        }

        builder.AppendChar(line[i], baseStyle);
        ++i;
    }
}

picojson::value SerializeNodeToJsonValue(const ArchiveNode& node) {
    picojson::object obj;
    obj["name"] = picojson::value(node.name);
    obj["is_folder"] = picojson::value(node.isFolder);
    obj["node_order"] = picojson::value(static_cast<double>(node.nodeOrder));
    obj["state_icon"] = picojson::value(static_cast<double>(node.stateIcon));

    if (node.isFolder) {
        picojson::array childrenArr;
        childrenArr.reserve(node.children.size());
        for (const auto& child : node.children) {
            childrenArr.push_back(SerializeNodeToJsonValue(child));
        }
        obj["children"] = picojson::value(childrenArr);
    } else {
        obj["content"] = picojson::value(node.note.content);
        obj["url"] = picojson::value(node.note.url);
        obj["created"] = picojson::value(node.note.created);
        obj["modified"] = picojson::value(node.note.modified);
        obj["accessed"] = picojson::value(node.note.accessed);

        picojson::array tagsArr;
        tagsArr.reserve(node.note.tags.size());
        for (const auto& t : node.note.tags) {
            tagsArr.push_back(picojson::value(t));
        }
        obj["tags"] = picojson::value(tagsArr);

        picojson::array stylesArr;
        stylesArr.reserve(node.note.styleData.size());
        for (uint32_t entry : node.note.styleData) {
            auto [styleId, bytePos] = UnpackStyleEntry(entry);
            picojson::object sObj;
            sObj["pos"] = picojson::value(static_cast<double>(bytePos));
            sObj["style"] = picojson::value(static_cast<double>(styleId));
            stylesArr.push_back(picojson::value(sObj));
        }
        obj["styles"] = picojson::value(stylesArr);
    }
    return picojson::value(obj);
}

bool DeserializeNodeFromJsonValue(const picojson::value& val, ArchiveNode& outNode, std::string& outError, int depth) {
    if (depth > 256) {
        outError = "Archive folder nesting depth exceeds maximum limit (256).";
        return false;
    }
    if (!val.is<picojson::object>()) {
        outError = "Archive node must be a JSON object.";
        return false;
    }
    const auto& obj = val.get<picojson::object>();

    auto nameIt = obj.find("name");
    if (nameIt == obj.end() || !nameIt->second.is<std::string>()) {
        outError = "Archive node is missing required string field 'name'.";
        return false;
    }
    outNode.name = nameIt->second.get<std::string>();

    auto folderIt = obj.find("is_folder");
    if (folderIt == obj.end() || !folderIt->second.is<bool>()) {
        outError = "Archive node is missing required boolean field 'is_folder'.";
        return false;
    }
    outNode.isFolder = folderIt->second.get<bool>();

    auto orderIt = obj.find("node_order");
    if (orderIt != obj.end()) {
        if (!orderIt->second.is<double>()) {
            outError = "Archive node field 'node_order' must be a number.";
            return false;
        }
        outNode.nodeOrder = static_cast<int>(orderIt->second.get<double>());
    }

    auto iconIt = obj.find("state_icon");
    if (iconIt != obj.end()) {
        if (!iconIt->second.is<double>()) {
            outError = "Archive node field 'state_icon' must be a number.";
            return false;
        }
        outNode.stateIcon = static_cast<int>(iconIt->second.get<double>());
    } else {
        outNode.stateIcon = outNode.isFolder ? 1 : 0;
    }

    if (outNode.isFolder) {
        auto childrenIt = obj.find("children");
        if (childrenIt != obj.end()) {
            if (!childrenIt->second.is<picojson::array>()) {
                outError = "Archive folder field 'children' must be an array.";
                return false;
            }
            const auto& arr = childrenIt->second.get<picojson::array>();
            outNode.children.clear();
            outNode.children.reserve(arr.size());
            for (const auto& childVal : arr) {
                ArchiveNode childNode;
                if (!DeserializeNodeFromJsonValue(childVal, childNode, outError, depth + 1)) {
                    return false;
                }
                outNode.children.push_back(std::move(childNode));
            }
        }
    } else {
        outNode.note.title = outNode.name;

        auto contentIt = obj.find("content");
        if (contentIt != obj.end()) {
            if (!contentIt->second.is<std::string>()) {
                outError = "Archive note field 'content' must be a string.";
                return false;
            }
            outNode.note.content = contentIt->second.get<std::string>();
        }

        auto getOptStr = [&](const char* key, std::string& target) -> bool {
            auto it = obj.find(key);
            if (it == obj.end() || it->second.is<picojson::null>()) return true;
            if (!it->second.is<std::string>()) {
                outError = std::string("Archive note field '") + key + "' must be a string.";
                return false;
            }
            target = it->second.get<std::string>();
            return true;
        };

        if (!getOptStr("url", outNode.note.url) ||
            !getOptStr("created", outNode.note.created) ||
            !getOptStr("modified", outNode.note.modified) ||
            !getOptStr("accessed", outNode.note.accessed)) {
            return false;
        }

        auto tagsIt = obj.find("tags");
        if (tagsIt != obj.end() && !tagsIt->second.is<picojson::null>()) {
            if (!tagsIt->second.is<picojson::array>()) {
                outError = "Archive note field 'tags' must be an array.";
                return false;
            }
            for (const auto& tv : tagsIt->second.get<picojson::array>()) {
                if (!tv.is<std::string>()) {
                    outError = "Archive note 'tags' entries must be strings.";
                    return false;
                }
                AddUniqueTag(outNode.note.tags, tv.get<std::string>());
            }
        }

        auto stylesIt = obj.find("styles");
        if (stylesIt != obj.end() && !stylesIt->second.is<picojson::null>()) {
            if (!stylesIt->second.is<picojson::array>()) {
                outError = "Archive note field 'styles' must be an array.";
                return false;
            }
            const auto& sArr = stylesIt->second.get<picojson::array>();
            outNode.note.styleData.clear();
            outNode.note.styleData.reserve(sArr.size());
            for (const auto& sv : sArr) {
                if (!sv.is<picojson::object>()) {
                    outError = "Archive note 'styles' entries must be objects.";
                    return false;
                }
                const auto& sObj = sv.get<picojson::object>();
                auto posIt = sObj.find("pos");
                auto styIt = sObj.find("style");
                if (posIt == sObj.end() || !posIt->second.is<double>() ||
                    styIt == sObj.end() || !styIt->second.is<double>()) {
                    outError = "Archive style entry must have numeric 'pos' and 'style'.";
                    return false;
                }
                int pos = static_cast<int>(posIt->second.get<double>());
                int styleId = static_cast<int>(styIt->second.get<double>());
                if (pos < 0 || !IsValidStyleId(styleId)) {
                    outError = "Archive style entry has out-of-range 'pos' or unsupported 'style'.";
                    return false;
                }
                outNode.note.styleData.push_back(PackStyleEntry(styleId, pos));
            }
        }
    }

    return true;
}

} // namespace

bool IsValidStyleId(int styleId) {
    return styleId == STYLE_DEFAULT || (styleId >= STYLE_BOLD && styleId <= STYLE_LEVEL2);
}

uint32_t PackStyleEntry(int styleId, int bytePos) {
    int mappedStyle = (styleId == 0) ? 0 : (styleId - 39);
    uint32_t highStyle = (static_cast<uint32_t>(mappedStyle) & 0x0Fu) << 28;
    uint32_t lowPos = static_cast<uint32_t>(bytePos < 0 ? 0 : bytePos) & 0x0FFFFFFFu;
    return highStyle | lowPos;
}

std::pair<int, int> UnpackStyleEntry(uint32_t compressed) {
    int pos = static_cast<int>(compressed & 0x0FFFFFFFu);
    int mappedStyle = static_cast<int>(compressed >> 28);
    int actualStyle = (mappedStyle == 0) ? 0 : (mappedStyle + 39);
    return { actualStyle, pos };
}

std::vector<unsigned char> EncodeStyleBlobV2(const std::vector<uint32_t>& styleData) {
    if (styleData.empty()) {
        return {};
    }
    const int32_t magic = kStyleBlobV2Magic;
    const int32_t count = static_cast<int32_t>(styleData.size());
    size_t totalBytes = sizeof(int32_t) * 2 + styleData.size() * sizeof(uint32_t);
    std::vector<unsigned char> buf(totalBytes);
    std::memcpy(buf.data(), &magic, sizeof(int32_t));
    std::memcpy(buf.data() + sizeof(int32_t), &count, sizeof(int32_t));
    std::memcpy(buf.data() + sizeof(int32_t) * 2, styleData.data(), styleData.size() * sizeof(uint32_t));
    return buf;
}

std::vector<uint32_t> DecodeStyleBlob(const void* blobData, int totalBytes) {
    std::vector<uint32_t> result;
    if (!blobData || totalBytes < static_cast<int>(sizeof(int32_t))) {
        return result;
    }
    const unsigned char* bytes = static_cast<const unsigned char*>(blobData);
    int32_t header = 0;
    std::memcpy(&header, bytes, sizeof(int32_t));
    if (header == kStyleBlobV2Magic && totalBytes >= static_cast<int>(sizeof(int32_t) * 2)) {
        int32_t elementCount = 0;
        std::memcpy(&elementCount, bytes + sizeof(int32_t), sizeof(int32_t));
        size_t payloadBytes = static_cast<size_t>(totalBytes) - sizeof(int32_t) * 2;
        if (elementCount > 0 && static_cast<size_t>(elementCount) * sizeof(uint32_t) <= payloadBytes) {
            result.resize(static_cast<size_t>(elementCount));
            std::memcpy(result.data(), bytes + sizeof(int32_t) * 2, static_cast<size_t>(elementCount) * sizeof(uint32_t));
        }
    } else if (header > 0) {
        int32_t elementCount = header;
        size_t payloadBytes = static_cast<size_t>(totalBytes) - sizeof(int32_t);
        if (static_cast<size_t>(elementCount) * sizeof(uint16_t) <= payloadBytes) {
            std::vector<uint16_t> legacy(static_cast<size_t>(elementCount));
            std::memcpy(legacy.data(), bytes + sizeof(int32_t), static_cast<size_t>(elementCount) * sizeof(uint16_t));
            result.reserve(static_cast<size_t>(elementCount));
            for (uint16_t entry : legacy) {
                int pos = entry & 0x0FFF;
                int mapped = entry >> 12;
                int actual = (mapped == 0) ? 0 : (mapped + 39);
                result.push_back(PackStyleEntry(actual, pos));
            }
        }
    }
    return result;
}

std::vector<StyleRun> ExpandStyleRuns(const std::vector<uint32_t>& styleData, size_t contentByteLen) {
    std::vector<StyleRun> runs;
    if (contentByteLen == 0) {
        return runs;
    }
    const int docLen = static_cast<int>(contentByteLen);
    if (styleData.empty()) {
        runs.push_back({ 0, docLen, STYLE_DEFAULT });
        return runs;
    }

    int cursor = 0;
    for (size_t i = 0; i < styleData.size(); ++i) {
        auto [styleId, pos] = UnpackStyleEntry(styleData[i]);
        if (pos < 0 || pos >= docLen) continue;
        if (pos > cursor) {
            runs.push_back({ cursor, pos, STYLE_DEFAULT });
        }
        int endPos = docLen;
        if (i + 1 < styleData.size()) {
            auto [nextStyle, nextPos] = UnpackStyleEntry(styleData[i + 1]);
            (void)nextStyle;
            if (nextPos > pos && nextPos < docLen) {
                endPos = nextPos;
            } else if (nextPos <= pos) {
                continue;
            }
        }
        if (endPos > pos) {
            runs.push_back({ pos, endPos, styleId });
            cursor = endPos;
        }
    }
    if (cursor < docLen) {
        runs.push_back({ cursor, docLen, STYLE_DEFAULT });
    }
    return runs;
}

std::vector<uint32_t> CompressStyleRuns(const std::vector<StyleRun>& runs) {
    std::vector<uint32_t> result;
    int currentStyle = STYLE_DEFAULT;
    for (const auto& r : runs) {
        if (r.endPos <= r.startPos || r.startPos < 0) continue;
        if (r.styleId != currentStyle) {
            result.push_back(PackStyleEntry(r.styleId, r.startPos));
            currentStyle = r.styleId;
        }
    }
    return result;
}

std::string EscapeHtml(const std::string& input) {
    std::string out;
    out.reserve(input.size() + 16);
    for (char ch : input) {
        switch (ch) {
        case '&': out.append("&amp;"); break;
        case '<': out.append("&lt;"); break;
        case '>': out.append("&gt;"); break;
        case '"': out.append("&quot;"); break;
        case '\'': out.append("&#39;"); break;
        default: out.push_back(ch); break;
        }
    }
    return out;
}

std::string EscapeYamlDoubleQuoted(const std::string& input) {
    std::string out;
    out.reserve(input.size() + 4);
    out.push_back('"');
    for (char ch : input) {
        switch (ch) {
        case '\\': out.append("\\\\"); break;
        case '"': out.append("\\\""); break;
        case '\n': out.append("\\n"); break;
        case '\r': out.append("\\r"); break;
        case '\t': out.append("\\t"); break;
        default: out.push_back(ch); break;
        }
    }
    out.push_back('"');
    return out;
}

std::string UrlEncodePathSegment(const std::string& segment) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(segment.size() * 2);
    for (unsigned char c : segment) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0F]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

bool IsSafeHttpUrl(const std::string& url) {
    std::string lower = ToLowerAscii(TrimAscii(url));
    return lower.rfind("http://", 0) == 0 || lower.rfind("https://", 0) == 0;
}

std::string NormalizeTimestampToSqlite(const std::string& raw) {
    std::string s = TrimAscii(raw);
    if (s.empty()) return {};
    // Accept "YYYY-MM-DD HH:MM:SS" or ISO-8601 "YYYY-MM-DDTHH:MM:SSZ" / "+00:00"
    if (s.size() >= 19 && s[4] == '-' && s[7] == '-' && (s[10] == ' ' || s[10] == 'T' || s[10] == 't') &&
        s[13] == ':' && s[16] == ':') {
        bool digitsOk = true;
        for (int idx : { 0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15, 17, 18 }) {
            if (!std::isdigit(static_cast<unsigned char>(s[static_cast<size_t>(idx)]))) {
                digitsOk = false;
                break;
            }
        }
        if (digitsOk) {
            std::string normalized = s.substr(0, 19);
            normalized[10] = ' ';
            return normalized;
        }
    }
    // Accept date-only "YYYY-MM-DD"
    if (s.size() == 10 && s[4] == '-' && s[7] == '-') {
        bool digitsOk = true;
        for (int idx : { 0, 1, 2, 3, 5, 6, 8, 9 }) {
            if (!std::isdigit(static_cast<unsigned char>(s[static_cast<size_t>(idx)]))) {
                digitsOk = false;
                break;
            }
        }
        if (digitsOk) {
            return s + " 00:00:00";
        }
    }
    return {};
}

std::string ExportNoteToMarkdown(const NoteData& note) {
    std::ostringstream oss;

    // YAML Frontmatter
    oss << "---\n";
    oss << "title: " << EscapeYamlDoubleQuoted(note.title) << "\n";
    if (!note.tags.empty()) {
        oss << "tags:\n";
        for (const auto& tag : note.tags) {
            oss << "  - " << EscapeYamlDoubleQuoted(tag) << "\n";
        }
    }
    if (!note.url.empty()) {
        oss << "url: " << EscapeYamlDoubleQuoted(note.url) << "\n";
    }
    if (!note.created.empty()) {
        oss << "created: " << EscapeYamlDoubleQuoted(note.created) << "\n";
    }
    if (!note.modified.empty()) {
        oss << "modified: " << EscapeYamlDoubleQuoted(note.modified) << "\n";
    }
    if (!note.accessed.empty()) {
        oss << "accessed: " << EscapeYamlDoubleQuoted(note.accessed) << "\n";
    }
    oss << "---\n\n";

    if (note.content.empty()) {
        return oss.str();
    }

    const auto runs = ExpandStyleRuns(note.styleData, note.content.size());
    const auto lines = SplitLinesWithByteOffsets(note.content);

    for (size_t li = 0; li < lines.size(); ++li) {
        const auto& line = lines[li];
        auto lineRuns = SliceRunsForLine(runs, line.start, line.visibleEnd);
        if (!lineRuns.empty()) {
            // Check if the line starts with a heading style
            int headingStyle = STYLE_DEFAULT;
            if (lineRuns.front().styleId == STYLE_TITLE ||
                lineRuns.front().styleId == STYLE_LEVEL1 ||
                lineRuns.front().styleId == STYLE_LEVEL2) {
                headingStyle = lineRuns.front().styleId;
            }

            if (headingStyle == STYLE_TITLE) {
                oss << "# ";
            } else if (headingStyle == STYLE_LEVEL1) {
                oss << "## ";
            } else if (headingStyle == STYLE_LEVEL2) {
                oss << "### ";
            }

            for (const auto& r : lineRuns) {
                std::string seg = note.content.substr(static_cast<size_t>(r.startPos), static_cast<size_t>(r.endPos - r.startPos));
                if (headingStyle != STYLE_DEFAULT && r.styleId == headingStyle) {
                    oss << seg;
                } else {
                    oss << RenderMarkdownInlineRun(seg, r.styleId);
                }
            }
        }
        if (li + 1 < lines.size()) {
            oss << "\n";
        }
    }

    return oss.str();
}

std::string ExportNoteToHtml(const NoteData& note, const std::string& backLinkHref) {
    std::ostringstream oss;
    oss << "<!DOCTYPE html>\n"
        << "<html lang=\"zh-CN\">\n"
        << "<head>\n"
        << "<meta charset=\"UTF-8\">\n"
        << "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n"
        << "<meta name=\"generator\" content=\"wxNotepad2\">\n";

    if (!note.tags.empty()) {
        std::string joinedTags;
        for (size_t i = 0; i < note.tags.size(); ++i) {
            if (i > 0) joinedTags += ", ";
            joinedTags += note.tags[i];
        }
        oss << "<meta name=\"tags\" content=\"" << EscapeHtml(joinedTags) << "\">\n";
    }
    if (!note.url.empty()) {
        oss << "<meta name=\"source-url\" content=\"" << EscapeHtml(note.url) << "\">\n";
    }
    if (!note.created.empty()) {
        oss << "<meta name=\"created\" content=\"" << EscapeHtml(note.created) << "\">\n";
    }
    if (!note.modified.empty()) {
        oss << "<meta name=\"modified\" content=\"" << EscapeHtml(note.modified) << "\">\n";
    }
    if (!note.accessed.empty()) {
        oss << "<meta name=\"accessed\" content=\"" << EscapeHtml(note.accessed) << "\">\n";
    }

    oss << "<title>" << EscapeHtml(note.title) << "</title>\n"
        << "<style>" << kSharedHtmlCss << "</style>\n"
        << "</head>\n"
        << "<body>\n"
        << "<div class=\"container\">\n";

    if (!backLinkHref.empty()) {
        oss << "<nav class=\"breadcrumb\"><a href=\"" << EscapeHtml(backLinkHref) << "\">&larr; 返回目录</a></nav>\n";
    }

    oss << "<header class=\"note-meta\">\n"
        << "<h1>" << EscapeHtml(note.title) << "</h1>\n";

    if (!note.tags.empty()) {
        oss << "<div class=\"tags\">";
        for (const auto& tag : note.tags) {
            oss << "<span class=\"tag\">" << EscapeHtml(tag) << "</span>";
        }
        oss << "</div>\n";
    }

    if (!note.url.empty() || !note.created.empty() || !note.modified.empty() || !note.accessed.empty()) {
        oss << "<div class=\"meta-row\">\n";
        if (!note.url.empty()) {
            oss << "<span>来源：";
            if (IsSafeHttpUrl(note.url)) {
                oss << "<a href=\"" << EscapeHtml(note.url) << "\" target=\"_blank\" rel=\"noopener noreferrer\">"
                    << EscapeHtml(note.url) << "</a>";
            } else {
                oss << EscapeHtml(note.url);
            }
            oss << "</span>\n";
        }
        if (!note.created.empty()) {
            oss << "<span>创建：" << EscapeHtml(note.created) << "</span>\n";
        }
        if (!note.modified.empty()) {
            oss << "<span>修改：" << EscapeHtml(note.modified) << "</span>\n";
        }
        if (!note.accessed.empty()) {
            oss << "<span>访问：" << EscapeHtml(note.accessed) << "</span>\n";
        }
        oss << "</div>\n";
    }

    oss << "</header>\n"
        << "<main class=\"note-body\">\n";

    if (!note.content.empty()) {
        const auto runs = ExpandStyleRuns(note.styleData, note.content.size());
        const auto lines = SplitLinesWithByteOffsets(note.content);

        for (const auto& line : lines) {
            auto lineRuns = SliceRunsForLine(runs, line.start, line.visibleEnd);
            if (lineRuns.empty()) {
                oss << "<div class=\"note-line\"><br></div>\n";
                continue;
            }

            int headingStyle = STYLE_DEFAULT;
            if (lineRuns.front().styleId == STYLE_TITLE ||
                lineRuns.front().styleId == STYLE_LEVEL1 ||
                lineRuns.front().styleId == STYLE_LEVEL2) {
                headingStyle = lineRuns.front().styleId;
            }

            const char* openTag = "<div class=\"note-line\">";
            const char* closeTag = "</div>";
            if (headingStyle == STYLE_TITLE) {
                openTag = "<h1 class=\"wxnp-title\">";
                closeTag = "</h1>";
            } else if (headingStyle == STYLE_LEVEL1) {
                openTag = "<h2 class=\"wxnp-level1\">";
                closeTag = "</h2>";
            } else if (headingStyle == STYLE_LEVEL2) {
                openTag = "<h3 class=\"wxnp-level2\">";
                closeTag = "</h3>";
            }

            oss << openTag;
            for (const auto& r : lineRuns) {
                std::string seg = note.content.substr(static_cast<size_t>(r.startPos), static_cast<size_t>(r.endPos - r.startPos));
                if (headingStyle != STYLE_DEFAULT && r.styleId == headingStyle) {
                    oss << EscapeHtml(seg);
                } else {
                    oss << RenderHtmlInlineRun(seg, r.styleId);
                }
            }
            oss << closeTag << "\n";
        }
    }

    oss << "</main>\n"
        << "</div>\n"
        << "</body>\n"
        << "</html>\n";
    return oss.str();
}

std::string ExportFolderIndexToHtml(
    const std::string& folderTitle,
    const std::vector<HtmlIndexEntry>& entries,
    const std::string& parentIndexHref
) {
    std::ostringstream oss;
    oss << "<!DOCTYPE html>\n"
        << "<html lang=\"zh-CN\">\n"
        << "<head>\n"
        << "<meta charset=\"UTF-8\">\n"
        << "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n"
        << "<meta name=\"generator\" content=\"wxNotepad2\">\n"
        << "<title>" << EscapeHtml(folderTitle) << " - 目录</title>\n"
        << "<style>" << kSharedHtmlCss << "</style>\n"
        << "</head>\n"
        << "<body>\n"
        << "<div class=\"container\">\n";

    if (!parentIndexHref.empty()) {
        oss << "<nav class=\"breadcrumb\"><a href=\"" << EscapeHtml(parentIndexHref) << "\">&larr; 返回上级目录</a></nav>\n";
    }

    oss << "<header class=\"note-meta\">\n"
        << "<h1>" << EscapeHtml(folderTitle) << "</h1>\n"
        << "<div class=\"meta-row\"><span>wxNotepad2 导出目录索引</span></div>\n"
        << "</header>\n"
        << "<main class=\"note-body\">\n";

    if (entries.empty()) {
        oss << "<p>此文件夹为空。</p>\n";
    } else {
        RenderHtmlIndexEntries(oss, entries);
    }

    oss << "</main>\n"
        << "</div>\n"
        << "</body>\n"
        << "</html>\n";
    return oss.str();
}

std::string SerializeArchiveToJson(const ArchiveNode& root, const std::string& exportedAt) {
    picojson::object doc;
    doc["format"] = picojson::value(std::string(kArchiveFormatName));
    doc["version"] = picojson::value(static_cast<double>(kArchiveFormatVersion));
    if (!exportedAt.empty()) {
        doc["exported_at"] = picojson::value(exportedAt);
    }
    doc["root"] = SerializeNodeToJsonValue(root);
    return picojson::value(doc).serialize(true);
}

bool DeserializeArchiveFromJson(const std::string& rawUtf8, ArchiveNode& outRoot, std::string& outError) {
    std::string cleaned = StripUtf8Bom(rawUtf8);
    picojson::value rootVal;
    std::string err = picojson::parse(rootVal, cleaned);
    if (!err.empty()) {
        outError = "Invalid JSON archive: " + err;
        return false;
    }
    if (!rootVal.is<picojson::object>()) {
        outError = "Archive root must be a JSON object.";
        return false;
    }
    const auto& doc = rootVal.get<picojson::object>();

    auto fmtIt = doc.find("format");
    if (fmtIt == doc.end() || !fmtIt->second.is<std::string>() ||
        fmtIt->second.get<std::string>() != kArchiveFormatName) {
        outError = "Unsupported archive format (expected 'wxnotepad2-archive').";
        return false;
    }

    auto verIt = doc.find("version");
    if (verIt == doc.end() || !verIt->second.is<double>() ||
        static_cast<int>(verIt->second.get<double>()) != kArchiveFormatVersion) {
        outError = "Unsupported archive version.";
        return false;
    }

    auto nodeIt = doc.find("root");
    if (nodeIt == doc.end()) {
        outError = "Archive is missing 'root' node.";
        return false;
    }

    ArchiveNode parsed;
    if (!DeserializeNodeFromJsonValue(nodeIt->second, parsed, outError, 0)) {
        return false;
    }
    outRoot = std::move(parsed);
    return true;
}

NoteData ImportNoteFromMarkdown(const std::string& rawUtf8, const std::string& fallbackTitle) {
    NoteData result;
    result.title = fallbackTitle;

    std::string cleaned = StripUtf8Bom(rawUtf8);
    auto lines = SplitLinesWithByteOffsets(cleaned);
    if (lines.empty()) {
        return result;
    }

    size_t bodyStartLine = 0;

    // Parse optional YAML frontmatter if line 0 is "---"
    std::string firstLine = TrimAscii(cleaned.substr(lines[0].start, lines[0].visibleEnd - lines[0].start));
    if (firstLine == "---") {
        size_t closeLine = std::string::npos;
        for (size_t i = 1; i < lines.size(); ++i) {
            std::string l = TrimAscii(cleaned.substr(lines[i].start, lines[i].visibleEnd - lines[i].start));
            if (l == "---" || l == "...") {
                closeLine = i;
                break;
            }
        }
        if (closeLine != std::string::npos) {
            bool inTagsList = false;
            for (size_t i = 1; i < closeLine; ++i) {
                std::string rawLine = cleaned.substr(lines[i].start, lines[i].visibleEnd - lines[i].start);
                std::string trimmed = TrimAscii(rawLine);
                if (trimmed.empty() || trimmed[0] == '#') {
                    continue;
                }
                if (inTagsList && trimmed.size() >= 2 && trimmed[0] == '-' && (trimmed[1] == ' ' || trimmed[1] == '\t')) {
                    AddUniqueTag(result.tags, UnquoteYamlScalar(trimmed.substr(2)));
                    continue;
                }
                inTagsList = false;

                size_t colon = rawLine.find(':');
                if (colon == std::string::npos) {
                    continue; // Gracefully ignore malformed YAML line
                }
                std::string key = ToLowerAscii(TrimAscii(rawLine.substr(0, colon)));
                std::string val = TrimAscii(rawLine.substr(colon + 1));

                if (key == "title") {
                    std::string parsedTitle = UnquoteYamlScalar(val);
                    if (!parsedTitle.empty()) {
                        result.title = parsedTitle;
                    }
                } else if (key == "tags" || key == "tag") {
                    if (val.empty()) {
                        inTagsList = true;
                    } else {
                        ParseInlineTagList(val, result.tags);
                    }
                } else if (key == "url" || key == "source" || key == "source_url" || key == "source-url") {
                    result.url = UnquoteYamlScalar(val);
                } else if (key == "created" || key == "created_time" || key == "date") {
                    std::string norm = NormalizeTimestampToSqlite(UnquoteYamlScalar(val));
                    if (!norm.empty()) result.created = norm;
                } else if (key == "modified" || key == "updated" || key == "updated_time") {
                    std::string norm = NormalizeTimestampToSqlite(UnquoteYamlScalar(val));
                    if (!norm.empty()) result.modified = norm;
                } else if (key == "accessed" || key == "accessed_time") {
                    std::string norm = NormalizeTimestampToSqlite(UnquoteYamlScalar(val));
                    if (!norm.empty()) result.accessed = norm;
                }
            }

            bodyStartLine = closeLine + 1;
            // Skip a single blank separator line immediately after frontmatter
            if (bodyStartLine < lines.size()) {
                std::string afterFm = TrimAscii(cleaned.substr(lines[bodyStartLine].start, lines[bodyStartLine].visibleEnd - lines[bodyStartLine].start));
                if (afterFm.empty()) {
                    ++bodyStartLine;
                }
            }
        }
    }

    StyledTextBuilder builder;
    for (size_t i = bodyStartLine; i < lines.size(); ++i) {
        if (i > bodyStartLine) {
            builder.AppendChar('\n', STYLE_DEFAULT);
        }
        std::string lineStr = cleaned.substr(lines[i].start, lines[i].visibleEnd - lines[i].start);
        if (lineStr.empty()) {
            continue;
        }

        // Check ATX heading prefix (# , ## , ### ...)
        size_t hashCount = 0;
        while (hashCount < lineStr.size() && lineStr[hashCount] == '#' && hashCount < 6) {
            ++hashCount;
        }
        if (hashCount > 0 && hashCount < lineStr.size() && (lineStr[hashCount] == ' ' || lineStr[hashCount] == '\t')) {
            int headingStyle = STYLE_LEVEL2;
            if (hashCount == 1) headingStyle = STYLE_TITLE;
            else if (hashCount == 2) headingStyle = STYLE_LEVEL1;
            size_t contentStart = hashCount;
            while (contentStart < lineStr.size() && (lineStr[contentStart] == ' ' || lineStr[contentStart] == '\t')) {
                ++contentStart;
            }
            ParseMarkdownInline(lineStr.substr(contentStart), headingStyle, builder);
        } else {
            ParseMarkdownInline(lineStr, STYLE_DEFAULT, builder);
        }
    }

    result.content = std::move(builder.text);
    result.styleData = CompressStyleRuns(builder.runs);
    return result;
}

NoteData ImportNoteFromHtml(const std::string& rawUtf8, const std::string& fallbackTitle) {
    NoteData result;
    result.title = fallbackTitle;

    std::string html = StripUtf8Bom(rawUtf8);
    if (html.empty()) {
        return result;
    }

    StyledTextBuilder builder;
    std::vector<std::pair<std::string, int>> styleStack; // (tagName, styleId or -1)
    auto currentStyle = [&]() -> int {
        for (auto it = styleStack.rbegin(); it != styleStack.rend(); ++it) {
            if (it->second >= 0) return it->second;
        }
        return STYLE_DEFAULT;
    };

    int skipDepth = 0;
    std::string skipRootTag;
    bool inTitle = false;
    std::string titleBuf;
    bool pendingNewline = false;
    bool blockHasContent = false;
    bool hasAnyOutput = false;

    auto isBlockTag = [](const std::string& t) {
        return t == "p" || t == "div" || t == "h1" || t == "h2" || t == "h3" ||
               t == "h4" || t == "h5" || t == "h6" || t == "li" || t == "tr" ||
               t == "blockquote" || t == "pre" || t == "section" || t == "article";
    };

    auto flushPendingNewline = [&]() {
        if (pendingNewline && hasAnyOutput) {
            builder.AppendChar('\n', STYLE_DEFAULT);
        }
        pendingNewline = false;
    };

    size_t i = 0;
    const size_t n = html.size();
    while (i < n) {
        if (html[i] == '<') {
            // Comment <!-- ... -->
            if (i + 3 < n && html.compare(i, 4, "<!--") == 0) {
                size_t endComment = html.find("-->", i + 4);
                if (endComment == std::string::npos) break;
                i = endComment + 3;
                continue;
            }
            // DOCTYPE or processing instruction
            if (i + 1 < n && (html[i + 1] == '!' || html[i + 1] == '?')) {
                size_t endDecl = html.find('>', i + 2);
                if (endDecl == std::string::npos) break;
                i = endDecl + 1;
                continue;
            }

            size_t tagEnd = html.find('>', i + 1);
            if (tagEnd == std::string::npos) {
                // Malformed unclosed '<': treat as text if not skipping
                if (skipDepth == 0 && !inTitle) {
                    flushPendingNewline();
                    builder.Append(DecodeHtmlEntities(html.substr(i)), currentStyle());
                    hasAnyOutput = true;
                    blockHasContent = true;
                }
                break;
            }

            std::string rawInside = TrimAscii(html.substr(i + 1, tagEnd - i - 1));
            i = tagEnd + 1;
            if (rawInside.empty()) continue;

            bool isClosing = false;
            if (rawInside[0] == '/') {
                isClosing = true;
                rawInside = TrimAscii(rawInside.substr(1));
            }
            bool isSelfClosing = false;
            if (!rawInside.empty() && rawInside.back() == '/') {
                isSelfClosing = true;
                rawInside.pop_back();
                rawInside = TrimAscii(rawInside);
            }

            size_t nameEnd = 0;
            while (nameEnd < rawInside.size() &&
                   !std::isspace(static_cast<unsigned char>(rawInside[nameEnd]))) {
                ++nameEnd;
            }
            std::string tagName = ToLowerAscii(rawInside.substr(0, nameEnd));
            std::string rawAttrs = (nameEnd < rawInside.size()) ? rawInside.substr(nameEnd) : std::string();

            // Handle <title> even inside <head>
            if (tagName == "title") {
                if (!isClosing && !isSelfClosing) {
                    inTitle = true;
                    titleBuf.clear();
                } else if (isClosing) {
                    inTitle = false;
                    std::string parsedTitle = TrimAscii(DecodeHtmlEntities(titleBuf));
                    if (!parsedTitle.empty()) {
                        result.title = parsedTitle;
                    }
                }
                continue;
            }

            // Handle <meta> inside <head> or anywhere
            if (tagName == "meta" && !isClosing) {
                std::string metaName = ToLowerAscii(TrimAscii(ExtractHtmlAttr(rawAttrs, "name")));
                std::string metaContent = TrimAscii(ExtractHtmlAttr(rawAttrs, "content"));
                if (!metaName.empty() && !metaContent.empty()) {
                    if (metaName == "tags" || metaName == "keywords") {
                        ParseInlineTagList(metaContent, result.tags);
                    } else if (metaName == "source-url" || metaName == "url" || metaName == "source") {
                        result.url = metaContent;
                    } else if (metaName == "created" || metaName == "created_time") {
                        std::string norm = NormalizeTimestampToSqlite(metaContent);
                        if (!norm.empty()) result.created = norm;
                    } else if (metaName == "modified" || metaName == "updated") {
                        std::string norm = NormalizeTimestampToSqlite(metaContent);
                        if (!norm.empty()) result.modified = norm;
                    } else if (metaName == "accessed" || metaName == "accessed_time") {
                        std::string norm = NormalizeTimestampToSqlite(metaContent);
                        if (!norm.empty()) result.accessed = norm;
                    }
                }
                continue;
            }

            // Handle skipped subtrees (<head>, <style>, <script>, <header class="note-meta">, <nav class="breadcrumb">)
            if (skipDepth > 0) {
                if (tagName == skipRootTag) {
                    if (isClosing) {
                        --skipDepth;
                        if (skipDepth == 0) skipRootTag.clear();
                    } else if (!isSelfClosing) {
                        ++skipDepth;
                    }
                }
                continue;
            }

            if (!isClosing && !isSelfClosing) {
                std::string cls = " " + ToLowerAscii(ExtractHtmlAttr(rawAttrs, "class")) + " ";
                if (tagName == "head" || tagName == "style" || tagName == "script" ||
                    (tagName == "header" && cls.find(" note-meta ") != std::string::npos) ||
                    (tagName == "nav" && cls.find(" breadcrumb ") != std::string::npos)) {
                    skipDepth = 1;
                    skipRootTag = tagName;
                    continue;
                }
            }

            if (tagName == "br") {
                if (blockHasContent) {
                    builder.AppendChar('\n', STYLE_DEFAULT);
                    hasAnyOutput = true;
                    blockHasContent = false;
                } else {
                    // Empty line like <div class="note-line"><br></div>
                    flushPendingNewline();
                    hasAnyOutput = true;
                    pendingNewline = true;
                }
                continue;
            }

            if (!isClosing) {
                if (isBlockTag(tagName)) {
                    if (hasAnyOutput && blockHasContent) {
                        pendingNewline = true;
                    }
                    blockHasContent = false;
                }
                if (!isSelfClosing) {
                    int mapped = StyleFromTagAndAttrs(tagName, rawAttrs);
                    styleStack.push_back({ tagName, mapped });
                }
            } else {
                if (isBlockTag(tagName)) {
                    if (blockHasContent) {
                        pendingNewline = true;
                        blockHasContent = false;
                    }
                }
                // Pop matching tag from styleStack (tolerate malformed nesting)
                for (auto it = styleStack.rbegin(); it != styleStack.rend(); ++it) {
                    if (it->first == tagName) {
                        styleStack.erase(std::next(it).base());
                        break;
                    }
                }
            }
        } else {
            size_t nextTag = html.find('<', i);
            std::string textChunk = (nextTag == std::string::npos) ? html.substr(i) : html.substr(i, nextTag - i);
            i = (nextTag == std::string::npos) ? n : nextTag;

            if (inTitle) {
                titleBuf.append(textChunk);
                continue;
            }
            if (skipDepth > 0) {
                continue;
            }

            std::string decoded = DecodeHtmlEntities(textChunk);
            // Ignore formatting-only whitespace between HTML block tags
            bool allWhitespaceWithNewline = true;
            bool hasNl = false;
            for (char c : decoded) {
                if (c == '\n' || c == '\r') {
                    hasNl = true;
                } else if (c != ' ' && c != '\t') {
                    allWhitespaceWithNewline = false;
                    break;
                }
            }
            if (allWhitespaceWithNewline && hasNl && !blockHasContent) {
                continue;
            }

            // Normalize internal \r\n to \n
            std::string normText;
            normText.reserve(decoded.size());
            for (size_t k = 0; k < decoded.size(); ++k) {
                if (decoded[k] == '\r') {
                    if (k + 1 < decoded.size() && decoded[k + 1] == '\n') continue;
                    normText.push_back('\n');
                } else {
                    normText.push_back(decoded[k]);
                }
            }
            if (!normText.empty()) {
                flushPendingNewline();
                builder.Append(normText, currentStyle());
                hasAnyOutput = true;
                blockHasContent = true;
            }
        }
    }

    result.content = std::move(builder.text);
    result.styleData = CompressStyleRuns(builder.runs);
    return result;
}

} // namespace wxnp
