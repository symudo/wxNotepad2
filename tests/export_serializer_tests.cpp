#include "ExportSerializer.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void ExpectTrue(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] line " << line << ": expected true: " << expr << "\n";
        ++g_failures;
    }
}

void ExpectFalse(bool cond, const char* expr, int line) {
    if (cond) {
        std::cerr << "[FAIL] line " << line << ": expected false: " << expr << "\n";
        ++g_failures;
    }
}

template <typename T, typename U>
void ExpectEq(const T& actual, const U& expected, const char* expr, int line) {
    if (!(actual == expected)) {
        std::cerr << "[FAIL] line " << line << ": mismatch for " << expr << "\n";
        ++g_failures;
    }
}

void ExpectContains(const std::string& haystack, const std::string& needle, const char* expr, int line) {
    if (haystack.find(needle) == std::string::npos) {
        std::cerr << "[FAIL] line " << line << ": expected to contain (" << expr << "): \""
                  << needle << "\"\nActual:\n" << haystack << "\n";
        ++g_failures;
    }
}

#define EXPECT_TRUE(x) ExpectTrue((x), #x, __LINE__)
#define EXPECT_FALSE(x) ExpectFalse((x), #x, __LINE__)
#define EXPECT_EQ(a, b) ExpectEq((a), (b), #a " == " #b, __LINE__)
#define EXPECT_CONTAINS(h, n) ExpectContains((h), (n), #n, __LINE__)

bool IsValidUtf8(std::string_view s) {
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c <= 0x7F) {
            ++i;
        } else if ((c & 0xE0) == 0xC0) {
            if (i + 1 >= s.size() || (static_cast<unsigned char>(s[i + 1]) & 0xC0) != 0x80) return false;
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            if (i + 2 >= s.size() ||
                (static_cast<unsigned char>(s[i + 1]) & 0xC0) != 0x80 ||
                (static_cast<unsigned char>(s[i + 2]) & 0xC0) != 0x80) return false;
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            if (i + 3 >= s.size() ||
                (static_cast<unsigned char>(s[i + 1]) & 0xC0) != 0x80 ||
                (static_cast<unsigned char>(s[i + 2]) & 0xC0) != 0x80 ||
                (static_cast<unsigned char>(s[i + 3]) & 0xC0) != 0x80) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

void TestEmptyTextAndEmptyStyles() {
    const std::vector<uint32_t> emptyStyles;

    // Empty text across all formats
    EXPECT_EQ(SerializeNote("", emptyStyles, { ExportFormat::PlainText, false }), "");
    EXPECT_EQ(SerializeNote("", emptyStyles, { ExportFormat::Markdown, false }), "");

    const std::string emptyHtml = SerializeNote("", emptyStyles, { ExportFormat::Html, false });
    EXPECT_CONTAINS(emptyHtml, "<!DOCTYPE html>");
    EXPECT_CONTAINS(emptyHtml, "<meta charset=\"UTF-8\">");
    EXPECT_CONTAINS(emptyHtml, "<main class=\"note-content\">\n</main>");

    // Non-empty text with empty styles
    const std::string text = "Hello world\r\nSecond line";
    EXPECT_EQ(SerializeNote(text, emptyStyles, { ExportFormat::PlainText, false }), text);
    EXPECT_EQ(SerializeNote(text, emptyStyles, { ExportFormat::Markdown, false }), "Hello world\nSecond line");

    const std::string html = SerializeNote(text, emptyStyles, { ExportFormat::Html, false });
    EXPECT_CONTAINS(html, "<div class=\"note-line\">Hello world</div>");
    EXPECT_CONTAINS(html, "<div class=\"note-line\">Second line</div>");
}

void TestAllTenStylesHtmlAndMarkdown() {
    // Build a note containing all 10 MySTC::STYLE_TYPE styles.
    std::string text;
    std::vector<uint32_t> styles;

    auto appendStyled = [&](std::string_view chunk, int style) {
        styles.push_back(PackStyleRunV2(style, static_cast<int>(text.size())));
        text.append(chunk);
    };

    appendStyled("Main Title", ExportStyle::Title);
    appendStyled("\n", ExportStyle::Default);
    appendStyled("Section One", ExportStyle::Level1);
    appendStyled("\n", ExportStyle::Default);
    appendStyled("Subsection", ExportStyle::Level2);
    appendStyled("\nNormal ", ExportStyle::Default);
    appendStyled("bold", ExportStyle::Bold);
    appendStyled(" and ", ExportStyle::Default);
    appendStyled("italic", ExportStyle::ItalicGrey);
    appendStyled(" and ", ExportStyle::Default);
    appendStyled("red", ExportStyle::Red);
    appendStyled(" and ", ExportStyle::Default);
    appendStyled("blue", ExportStyle::Blue);
    appendStyled("\n", ExportStyle::Default);
    appendStyled("yellow", ExportStyle::YellowBg);
    appendStyled(" ", ExportStyle::Default);
    appendStyled("pink", ExportStyle::PinkBg);
    appendStyled(" ", ExportStyle::Default);
    appendStyled("cyan", ExportStyle::LightBlueBg);

    const std::string html = SerializeNote(text, styles, { ExportFormat::Html, false }, { "All Styles", "", "", "", {} });
    EXPECT_CONTAINS(html, "<meta charset=\"UTF-8\">");
    EXPECT_CONTAINS(html, "<title>All Styles</title>");
    EXPECT_CONTAINS(html, "<h1 class=\"style-title\">Main Title</h1>");
    EXPECT_CONTAINS(html, "<h2 class=\"style-level1\">Section One</h2>");
    EXPECT_CONTAINS(html, "<h3 class=\"style-level2\">Subsection</h3>");
    EXPECT_CONTAINS(html, "<strong class=\"style-bold\">bold</strong>");
    EXPECT_CONTAINS(html, "<em class=\"style-italicgrey\">italic</em>");
    EXPECT_CONTAINS(html, "<span class=\"style-red\">red</span>");
    EXPECT_CONTAINS(html, "<span class=\"style-blue\">blue</span>");
    EXPECT_CONTAINS(html, "<mark class=\"style-yellow-bg\">yellow</mark>");
    EXPECT_CONTAINS(html, "<mark class=\"style-pink-bg\">pink</mark>");
    EXPECT_CONTAINS(html, "<mark class=\"style-lightblue-bg\">cyan</mark>");
    EXPECT_TRUE(IsValidUtf8(html));

    const std::string md = SerializeNote(text, styles, { ExportFormat::Markdown, false });
    EXPECT_CONTAINS(md, "# Main Title\n");
    EXPECT_CONTAINS(md, "## Section One\n");
    EXPECT_CONTAINS(md, "### Subsection\n");
    EXPECT_CONTAINS(md, "Normal **bold** and *italic* and <span style=\"color:#ff0000;\">red</span> and <span style=\"color:#0000ff;\">blue</span>\n");
    EXPECT_CONTAINS(md, "<mark style=\"background-color:#ffff00;color:#000000;\">yellow</mark> "
                        "<mark style=\"background-color:#ff00ff;color:#000000;\">pink</mark> "
                        "<mark style=\"background-color:#00ffff;color:#000000;\">cyan</mark>");
    EXPECT_TRUE(IsValidUtf8(md));
}

void TestV1AndV2BlobDecoding() {
    // V2 blob: magic (-2), count (2), entries
    const uint32_t v2Entries[2] = {
        PackStyleRunV2(ExportStyle::Bold, 0),
        PackStyleRunV2(ExportStyle::Default, 5),
    };
    std::vector<uint8_t> v2Blob(sizeof(int32_t) * 2 + sizeof(v2Entries));
    const int32_t magic = ExportStyle::kBlobV2Magic;
    const int32_t v2Count = 2;
    std::memcpy(v2Blob.data(), &magic, sizeof(int32_t));
    std::memcpy(v2Blob.data() + sizeof(int32_t), &v2Count, sizeof(int32_t));
    std::memcpy(v2Blob.data() + sizeof(int32_t) * 2, v2Entries, sizeof(v2Entries));

    const auto decodedV2 = DecodeStyleBlob(v2Blob.data(), v2Blob.size());
    EXPECT_EQ(decodedV2.size(), 2u);
    auto [st0, pos0] = UnpackStyleRunV2(decodedV2[0]);
    auto [st1, pos1] = UnpackStyleRunV2(decodedV2[1]);
    EXPECT_EQ(st0, ExportStyle::Bold);
    EXPECT_EQ(pos0, 0);
    EXPECT_EQ(st1, ExportStyle::Default);
    EXPECT_EQ(pos1, 5);

    // Legacy V1 blob: count (2), 16-bit entries (top 4 bits mappedStyle, low 12 bits pos)
    auto packV1 = [](int style, int pos) -> uint16_t {
        int mapped = (style == 0) ? 0 : (style - 39);
        return static_cast<uint16_t>(((mapped & 0x0F) << 12) | (pos & 0x0FFF));
    };
    const uint16_t v1Entries[2] = {
        packV1(ExportStyle::Red, 2),
        packV1(ExportStyle::Default, 6),
    };
    std::vector<uint8_t> v1Blob(sizeof(int32_t) + sizeof(v1Entries));
    const int32_t v1Count = 2;
    std::memcpy(v1Blob.data(), &v1Count, sizeof(int32_t));
    std::memcpy(v1Blob.data() + sizeof(int32_t), v1Entries, sizeof(v1Entries));

    const auto decodedV1 = DecodeStyleBlob(v1Blob.data(), v1Blob.size());
    EXPECT_EQ(decodedV1.size(), 2u);
    const std::string md = SerializeNote("abTEXTcd", decodedV1, { ExportFormat::Markdown, false });
    EXPECT_EQ(md, "ab<span style=\"color:#ff0000;\">TEXT</span>cd");

    // Truncated blob must return empty without reading out of bounds
    const auto decodedTrunc = DecodeStyleBlob(v2Blob.data(), sizeof(int32_t) * 2 + 2);
    EXPECT_TRUE(decodedTrunc.empty());
}

void TestOutOfBoundsAndMalformedOffsets() {
    const std::string text = "HelloWorld"; // length 10
    const std::vector<uint32_t> malformed = {
        PackStyleRunV2(ExportStyle::Bold, 5),      // valid: [5, 10)
        PackStyleRunV2(ExportStyle::Red, 2),       // out-of-order (2 < 5): must be ignored
        PackStyleRunV2(ExportStyle::Blue, 999),    // out-of-bounds (>= 10): must be ignored
        PackStyleRunV2(ExportStyle::YellowBg, 10), // exactly at EOF: must be ignored
        PackStyleRunV2(ExportStyle::PinkBg, 5),    // duplicate offset at 5: overrides active style at 5
    };

    const auto runs = NormalizeStyleRuns(text, malformed);
    EXPECT_EQ(runs.size(), 2u);
    EXPECT_EQ(runs[0].style, ExportStyle::Default);
    EXPECT_EQ(runs[0].start, 0u);
    EXPECT_EQ(runs[0].end, 5u);
    EXPECT_EQ(runs[1].style, ExportStyle::PinkBg);
    EXPECT_EQ(runs[1].start, 5u);
    EXPECT_EQ(runs[1].end, 10u);

    // Unknown style ID (e.g. mappedStyle=15 -> actualStyle=54) must fall back to Default
    const uint32_t unknownEntry = (15u << 28) | 0u;
    const auto unknownRuns = NormalizeStyleRuns("abc", { unknownEntry });
    EXPECT_EQ(unknownRuns.size(), 1u);
    EXPECT_EQ(unknownRuns[0].style, ExportStyle::Default);
    EXPECT_EQ(unknownRuns[0].start, 0u);
    EXPECT_EQ(unknownRuns[0].end, 3u);
}

void TestHtmlEscaping() {
    const std::string raw = R"(<script>alert("xss" & '1')</script>)";
    const std::vector<uint32_t> styles = {
        PackStyleRunV2(ExportStyle::Red, 0),
    };

    ExportNoteMetadata meta;
    meta.title = "A & B <C>";
    meta.url = "javascript:alert(1)";
    meta.tags = { "<tag>", "a&b" };

    const std::string html = SerializeNote(raw, styles, { ExportFormat::Html, true }, meta);
    EXPECT_CONTAINS(html, "<title>A &amp; B &lt;C&gt;</title>");
    EXPECT_CONTAINS(html, "&lt;script&gt;alert(&quot;xss&quot; &amp; &#39;1&#39;)&lt;/script&gt;");
    EXPECT_CONTAINS(html, "<span class=\"note-tag\">&lt;tag&gt;</span>");
    EXPECT_CONTAINS(html, "<span class=\"note-tag\">a&amp;b</span>");
    // Unsafe javascript: URL must NOT become an <a href> link
    EXPECT_FALSE(html.find("href=\"javascript:") != std::string::npos);
    EXPECT_CONTAINS(html, "URL: javascript:alert(1)");

    // Markdown inline HTML span must also escape HTML entities
    const std::string md = SerializeNote(raw, styles, { ExportFormat::Markdown, false });
    EXPECT_CONTAINS(md, "<span style=\"color:#ff0000;\">&lt;script&gt;alert(&quot;xss&quot; &amp; &#39;1&#39;)&lt;/script&gt;</span>");
}

void TestMultiByteUtf8CjkByteOffsetSlicing() {
    // Each Chinese character is 3 UTF-8 bytes:
    // "中文标题" = 12 bytes, "\n" = 1 byte (offset 12..13)
    // "你好" = 6 bytes (offset 13..19), "世界" = 6 bytes (offset 19..25), "高亮" = 6 bytes (offset 25..31)
    const std::string text = "\xE4\xB8\xAD\xE6\x96\x87\xE6\xA0\x87\xE9\xA2\x98"
                             "\n"
                             "\xE4\xBD\xA0\xE5\xA5\xBD"
                             "\xE4\xB8\x96\xE7\x95\x8C"
                             "\xE9\xAB\x98\xE4\xBA\xAE";
    EXPECT_EQ(text.size(), 31u);

    // Exact UTF-8 byte offsets
    const std::vector<uint32_t> exactStyles = {
        PackStyleRunV2(ExportStyle::Title, 0),
        PackStyleRunV2(ExportStyle::Default, 12),
        PackStyleRunV2(ExportStyle::Bold, 19),      // "世界"
        PackStyleRunV2(ExportStyle::YellowBg, 25),  // "高亮"
    };

    const std::string md = SerializeNote(text, exactStyles, { ExportFormat::Markdown, false });
    EXPECT_TRUE(IsValidUtf8(md));
    EXPECT_CONTAINS(md, "# \xE4\xB8\xAD\xE6\x96\x87\xE6\xA0\x87\xE9\xA2\x98\n");
    EXPECT_CONTAINS(md, "\xE4\xBD\xA0\xE5\xA5\xBD**\xE4\xB8\x96\xE7\x95\x8C**<mark style=\"background-color:#ffff00;color:#000000;\">\xE9\xAB\x98\xE4\xBA\xAE</mark>");

    const std::string html = SerializeNote(text, exactStyles, { ExportFormat::Html, false });
    EXPECT_TRUE(IsValidUtf8(html));
    EXPECT_CONTAINS(html, "<h1 class=\"style-title\">\xE4\xB8\xAD\xE6\x96\x87\xE6\xA0\x87\xE9\xA2\x98</h1>");
    EXPECT_CONTAINS(html, "\xE4\xBD\xA0\xE5\xA5\xBD<strong class=\"style-bold\">\xE4\xB8\x96\xE7\x95\x8C</strong><mark class=\"style-yellow-bg\">\xE9\xAB\x98\xE4\xBA\xAE</mark>");

    // Deliberately misaligned mid-character byte offsets (e.g. offset 14 is middle of "你", offset 20 is middle of "世")
    const std::vector<uint32_t> misalignedStyles = {
        PackStyleRunV2(ExportStyle::Bold, 14),
        PackStyleRunV2(ExportStyle::Red, 20),
    };
    const auto alignedRuns = NormalizeStyleRuns(text, misalignedStyles);
    for (const auto& run : alignedRuns) {
        EXPECT_TRUE(IsValidUtf8(std::string_view(text).substr(run.start, run.end - run.start)));
    }
    const std::string alignedMd = SerializeNote(text, misalignedStyles, { ExportFormat::Markdown, false });
    EXPECT_TRUE(IsValidUtf8(alignedMd));
}

void TestMetadataHeadersAndWhitespaceEdgeCases() {
    ExportNoteMetadata meta;
    meta.title = "Project \"Alpha\"";
    meta.createTime = "2026-01-15 10:30:00";
    meta.modifyTime = "2026-01-16 14:45:00";
    meta.url = "https://example.com/docs?a=1&b=2";
    meta.tags = { "work", "c++" };

    // Markdown YAML front matter
    const std::string md = SerializeNote("Body", {}, { ExportFormat::Markdown, true }, meta);
    EXPECT_CONTAINS(md, "---\n");
    EXPECT_CONTAINS(md, "title: \"Project \\\"Alpha\\\"\"\n");
    EXPECT_CONTAINS(md, "created: \"2026-01-15 10:30:00\"\n");
    EXPECT_CONTAINS(md, "modified: \"2026-01-16 14:45:00\"\n");
    EXPECT_CONTAINS(md, "url: \"https://example.com/docs?a=1&b=2\"\n");
    EXPECT_CONTAINS(md, "tags: [\"work\", \"c++\"]\n");
    EXPECT_CONTAINS(md, "---\n\nBody");

    // HTML metadata header with safe https link
    const std::string html = SerializeNote("Body", {}, { ExportFormat::Html, true }, meta);
    EXPECT_CONTAINS(html, "<header class=\"note-meta\">");
    EXPECT_CONTAINS(html, "href=\"https://example.com/docs?a=1&amp;b=2\"");
    EXPECT_CONTAINS(html, "<span class=\"note-tag\">work</span>");
    EXPECT_CONTAINS(html, "<span class=\"note-tag\">c++</span>");

    // PlainText with metadata vs without metadata
    const std::string txtMeta = SerializeNote("Body", {}, { ExportFormat::PlainText, true }, meta);
    EXPECT_CONTAINS(txtMeta, "Title: Project \"Alpha\"\n");
    EXPECT_CONTAINS(txtMeta, "Tags: work, c++\n---\nBody");

    const std::string txtPlain = SerializeNote("Body", {}, { ExportFormat::PlainText, false }, meta);
    EXPECT_EQ(txtPlain, "Body");

    // Bold with leading/trailing spaces should move spaces outside ** markers in Markdown
    const std::vector<uint32_t> spaceBold = {
        PackStyleRunV2(ExportStyle::Bold, 0),
    };
    EXPECT_EQ(SerializeNote("  hello  ", spaceBold, { ExportFormat::Markdown, false }), "  **hello**  ");
    EXPECT_EQ(SerializeNote("   ", spaceBold, { ExportFormat::Markdown, false }), "   ");

    // Multi-line bold run split cleanly per line
    EXPECT_EQ(SerializeNote("line1\r\nline2", spaceBold, { ExportFormat::Markdown, false }), "**line1**\n**line2**");

    // U+3000 (full-width ideographic space, E3 80 80) moved outside Markdown emphasis markers
    const std::string ideographicSpaced = "\xE3\x80\x80" "hello" "\xE3\x80\x80";
    EXPECT_EQ(
        SerializeNote(ideographicSpaced, spaceBold, { ExportFormat::Markdown, false }),
        "\xE3\x80\x80**hello**\xE3\x80\x80");
    const std::string ideographicOnly = "\xE3\x80\x80 \xE3\x80\x80";
    EXPECT_EQ(
        SerializeNote(ideographicOnly, spaceBold, { ExportFormat::Markdown, false }),
        ideographicOnly);

    // YAML front matter filters DEL (0x7F), U+2028 (Line Separator), and U+2029 (Paragraph Separator)
    ExportNoteMetadata controlMeta;
    controlMeta.title = std::string("A\x7F") + "B\xE2\x80\xA8" + "C\xE2\x80\xA9" + "D";
    const std::string yamlMd = SerializeNote("Body", {}, { ExportFormat::Markdown, true }, controlMeta);
    EXPECT_CONTAINS(yamlMd, "title: \"A B C D\"\n");
    EXPECT_TRUE(IsValidUtf8(yamlMd));
}

void TestMarkdownRawHtmlAndLiteralAsterisks() {
    // Default unstyled text with raw HTML tags and literal asterisks must be escaped
    const std::string defaultText = "2 * 3 * 4 and <script>alert(1)</script> and <div>hi</div>";
    const std::string defaultMd = SerializeNote(defaultText, {}, { ExportFormat::Markdown, false });
    EXPECT_EQ(defaultMd, "2 \\* 3 \\* 4 and &lt;script&gt;alert(1)&lt;/script&gt; and &lt;div&gt;hi&lt;/div&gt;");

    // Bold/italic runs containing literal *, **, trailing \, and raw HTML tags must not break delimiters
    const std::vector<uint32_t> boldRun = { PackStyleRunV2(ExportStyle::Bold, 0) };
    EXPECT_EQ(
        SerializeNote("a**b*c\\", boldRun, { ExportFormat::Markdown, false }),
        "**a\\*\\*b\\*c\\\\**");
    EXPECT_EQ(
        SerializeNote("<b>tag</b>", boldRun, { ExportFormat::Markdown, false }),
        "**&lt;b&gt;tag&lt;/b&gt;**");

    const std::vector<uint32_t> italicRun = { PackStyleRunV2(ExportStyle::ItalicGrey, 0) };
    EXPECT_EQ(
        SerializeNote("x*y", italicRun, { ExportFormat::Markdown, false }),
        "*x\\*y*");

    // Heading containing raw HTML and literal *
    const std::vector<uint32_t> titleRun = { PackStyleRunV2(ExportStyle::Title, 0) };
    EXPECT_EQ(
        SerializeNote("Title <tag> *star*", titleRun, { ExportFormat::Markdown, false }),
        "# Title &lt;tag&gt; \\*star\\*");
}

void TestExportFormatExtensions() {
    EXPECT_EQ(std::string(ExportFormatExtension(ExportFormat::PlainText)), "txt");
    EXPECT_EQ(std::string(ExportFormatExtension(ExportFormat::Markdown)), "md");
    EXPECT_EQ(std::string(ExportFormatExtension(ExportFormat::Html)), "html");
}

} // namespace

int main() {
    TestEmptyTextAndEmptyStyles();
    TestAllTenStylesHtmlAndMarkdown();
    TestV1AndV2BlobDecoding();
    TestOutOfBoundsAndMalformedOffsets();
    TestHtmlEscaping();
    TestMultiByteUtf8CjkByteOffsetSlicing();
    TestMetadataHeadersAndWhitespaceEdgeCases();
    TestMarkdownRawHtmlAndLiteralAsterisks();
    TestExportFormatExtensions();

    if (g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All export serializer tests passed.\n";
    return EXIT_SUCCESS;
}
