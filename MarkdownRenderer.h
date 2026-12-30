#pragma once

#include <string>
#include <vector>

namespace MarkdownRenderer {

struct HeadingItem {
    int level = 1;          // 1..6
    int byteOffset = 0;     // UTF-8 byte offset in document (matches Scintilla byte positions)
    std::string title;      // UTF-8 heading text
};

// Returns true if the note name has a .md or .markdown extension (case-insensitive).
bool IsMarkdownFileName(const std::string& nameUtf8);

// Conservative heuristic for detecting Markdown content when no .md extension is present.
bool LooksLikeMarkdown(const std::string& contentUtf8);

// Extracts ATX headings (# .. ######) outside fenced code blocks with UTF-8 byte offsets.
std::vector<HeadingItem> ExtractHeadings(const std::string& markdownUtf8);

// Strips unsafe tags (<script>, <iframe>, etc.), inline on* handlers, and unsafe URI schemes.
std::string SanitizeHtml(const std::string& htmlUtf8);

// Converts CommonMark / GitHub Flavored Markdown to a sanitized HTML body fragment using md4c.
std::string RenderToHtmlFragment(const std::string& markdownUtf8);

// Renders Markdown to a complete HTML5 document with light/dark CSS for wxWebView (Edge WebView2).
std::string RenderToFullHtml(const std::string& markdownUtf8, bool isDark,
                             const std::string& fontFamilyUtf8 = "", int fontSizePt = 11);

// Renders Markdown to a simplified HTML document compatible with wxHtmlWindow fallback.
std::string RenderToSimpleHtml(const std::string& markdownUtf8, bool isDark);

// Returns true only for safe external HTTP or HTTPS URLs.
bool IsSafeExternalUrl(const std::string& urlUtf8);

} // namespace MarkdownRenderer
