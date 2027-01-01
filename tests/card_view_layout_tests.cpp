#include "CardViewLayout.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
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

#define EXPECT_TRUE(x) ExpectTrue((x), #x, __LINE__)
#define EXPECT_FALSE(x) ExpectFalse((x), #x, __LINE__)
#define EXPECT_EQ(a, b) ExpectEq((a), (b), #a " == " #b, __LINE__)

// Deterministic pixel width measurer: ASCII = 8px, CJK/wide = 16px, other = 8px.
int MockMeasureWidth(std::string_view sv) {
    int width = 0;
    size_t pos = 0;
    while (pos < sv.size()) {
        char32_t cp = 0;
        const size_t len = CardViewLayout::DecodeUtf8Char(sv, pos, cp);
        if (len == 0) {
            break;
        }
        width += CardViewLayout::IsCjkOrWideBreakable(cp) ? 16 : 8;
        pos += len;
    }
    return width;
}

bool IsValidUtf8(std::string_view sv) {
    size_t pos = 0;
    while (pos < sv.size()) {
        const unsigned char c0 = static_cast<unsigned char>(sv[pos]);
        if (c0 < 0x80) {
            ++pos;
        } else if ((c0 & 0xE0) == 0xC0) {
            if (pos + 1 >= sv.size() || (static_cast<unsigned char>(sv[pos + 1]) & 0xC0) != 0x80) return false;
            pos += 2;
        } else if ((c0 & 0xF0) == 0xE0) {
            if (pos + 2 >= sv.size() ||
                (static_cast<unsigned char>(sv[pos + 1]) & 0xC0) != 0x80 ||
                (static_cast<unsigned char>(sv[pos + 2]) & 0xC0) != 0x80) return false;
            pos += 3;
        } else if ((c0 & 0xF8) == 0xF0) {
            if (pos + 3 >= sv.size() ||
                (static_cast<unsigned char>(sv[pos + 1]) & 0xC0) != 0x80 ||
                (static_cast<unsigned char>(sv[pos + 2]) & 0xC0) != 0x80 ||
                (static_cast<unsigned char>(sv[pos + 3]) & 0xC0) != 0x80) return false;
            pos += 4;
        } else {
            return false;
        }
    }
    return true;
}

void TestWrapLatinExact() {
    // Empty text
    {
        auto emptyLines = CardViewLayout::WrapCardText("", 100, MockMeasureWidth);
        EXPECT_TRUE(emptyLines.empty());
    }

    // 80px fits 10 ASCII chars
    auto lines = CardViewLayout::WrapCardText("Hello world foo", 80, MockMeasureWidth);
    EXPECT_EQ(lines.size(), 2u);
    EXPECT_EQ(lines[0], "Hello");
    EXPECT_EQ(lines[1], "world foo");

    // 3 lines
    auto lines3 = CardViewLayout::WrapCardText("Hello world foo bar", 80, MockMeasureWidth);
    EXPECT_EQ(lines3.size(), 3u);
    EXPECT_EQ(lines3[0], "Hello");
    EXPECT_EQ(lines3[1], "world foo");
    EXPECT_EQ(lines3[2], "bar");
}

void TestWrapCjkAndMixed() {
    // 64px fits 4 CJK chars (16px each)
    const std::string cjk = "\xE8\xBF\x99\xE6\x98\xAF\xE4\xB8\x80\xE6\xAE\xB5\xE6\xB5\x8B\xE8\xAF\x95\xE6\x96\x87\xE6\x9C\xAC"; // 这是一段测试文本 (8 chars)
    auto lines = CardViewLayout::WrapCardText(cjk, 64, MockMeasureWidth);
    EXPECT_EQ(lines.size(), 2u);
    EXPECT_EQ(lines[0], "\xE8\xBF\x99\xE6\x98\xAF\xE4\xB8\x80\xE6\xAE\xB5"); // 这是一段
    EXPECT_EQ(lines[1], "\xE6\xB5\x8B\xE8\xAF\x95\xE6\x96\x87\xE6\x9C\xAC"); // 测试文本
    for (const auto& l : lines) {
        EXPECT_TRUE(IsValidUtf8(l));
        EXPECT_TRUE(MockMeasureWidth(l) <= 64);
    }

    // Mixed ASCII + CJK: "Hello" (40px) + "世" (16px) = 56px <= 64px; next is "界测试" (48px)
    const std::string mixed = "Hello\xE4\xB8\x96\xE7\x95\x8C\xE6\xB5\x8B\xE8\xAF\x95"; // Hello世界测试
    auto mixedLines = CardViewLayout::WrapCardText(mixed, 64, MockMeasureWidth);
    EXPECT_EQ(mixedLines.size(), 2u);
    EXPECT_EQ(mixedLines[0], "Hello\xE4\xB8\x96");
    EXPECT_EQ(mixedLines[1], "\xE7\x95\x8C\xE6\xB5\x8B\xE8\xAF\x95");
}

void TestWrapEdgeCases() {
    // Explicit newlines including \r\n and blank lines
    auto lines = CardViewLayout::WrapCardText("line1\r\n\r\nline3\nline4", 200, MockMeasureWidth);
    EXPECT_EQ(lines.size(), 4u);
    EXPECT_EQ(lines[0], "line1");
    EXPECT_EQ(lines[1], "");
    EXPECT_EQ(lines[2], "line3");
    EXPECT_EQ(lines[3], "line4");

    // Overlong unbreakable token hard-breaks cleanly
    auto longWord = CardViewLayout::WrapCardText("ABCDEFGHIJKLMN", 40, MockMeasureWidth); // 5 chars per line
    EXPECT_EQ(longWord.size(), 3u);
    EXPECT_EQ(longWord[0], "ABCDE");
    EXPECT_EQ(longWord[1], "FGHIJ");
    EXPECT_EQ(longWord[2], "KLMN");

    // Very narrow maxWidth (< 1 char) still terminates
    auto narrow = CardViewLayout::WrapCardText("ABC", 4, MockMeasureWidth);
    EXPECT_EQ(narrow.size(), 3u);
    EXPECT_EQ(narrow[0], "A");
    EXPECT_EQ(narrow[1], "B");
    EXPECT_EQ(narrow[2], "C");

    // Zero or negative maxWidth returns paragraphs unwrapped
    auto zeroW = CardViewLayout::WrapCardText("Hello world\nSecond line", 0, MockMeasureWidth);
    EXPECT_EQ(zeroW.size(), 2u);
    EXPECT_EQ(zeroW[0], "Hello world");
    EXPECT_EQ(zeroW[1], "Second line");
}

void TestEllipsizeEnd() {
    // Fits without truncation
    EXPECT_EQ(CardViewLayout::EllipsizeTextEnd("Short", 80, MockMeasureWidth), "Short");

    // ASCII truncation: 64px = 8 chars -> 5 chars + "..."
    EXPECT_EQ(CardViewLayout::EllipsizeTextEnd("HelloWorld123", 64, MockMeasureWidth), "Hello...");

    // CJK truncation: "..." = 24px; 64px leaves 40px -> 2 CJK chars (32px) + "..." (24px) = 56px <= 64px
    const std::string cjk = "\xE7\xAC\x94\xE8\xAE\xB0\xE6\xA0\x87\xE9\xA2\x98\xE5\xBE\x88\xE9\x95\xBF"; // 笔记标题很长
    const std::string ellipsized = CardViewLayout::EllipsizeTextEnd(cjk, 64, MockMeasureWidth);
    EXPECT_TRUE(IsValidUtf8(ellipsized));
    EXPECT_EQ(ellipsized, "\xE7\xAC\x94\xE8\xAE\xB0...");
    EXPECT_TRUE(MockMeasureWidth(ellipsized) <= 64);

    // Too narrow even for "..."
    EXPECT_EQ(CardViewLayout::EllipsizeTextEnd("Hello", 16, MockMeasureWidth), "");
}

void TestHeightCacheInvalidation() {
    CardViewLayout::CardLayoutMetrics metrics;
    metrics.outerMargin = 5;
    metrics.borderWidth = 1;
    metrics.titleBarHeight = 32;
    metrics.contentPadding = 5;
    metrics.lineHeight = 18;

    constexpr size_t kTotalCards = 10000;
    std::vector<std::string> previews;
    previews.reserve(kTotalCards);
    for (size_t i = 0; i < kTotalCards; ++i) {
        previews.push_back("This is a sample note preview text for card number " + std::to_string(i));
    }

    CardViewLayout::CardLayoutCache cache;
    cache.Reset(kTotalCards, 600);
    EXPECT_EQ(cache.GetComputeCount(), 0u);

    // Only measure visible rows 0..19 (lazy measurement)
    int initialHeight0 = 0;
    for (size_t i = 0; i < 20; ++i) {
        const auto& layout = cache.GetOrCompute(i, previews[i], metrics, MockMeasureWidth);
        EXPECT_TRUE(layout.valid);
        EXPECT_TRUE(layout.height > 0);
        if (i == 0) {
            initialHeight0 = layout.height;
        }
    }
    EXPECT_EQ(cache.GetComputeCount(), 20u);

    // Off-screen row is still uncached
    EXPECT_FALSE(cache.GetCachedHeight(5000).has_value());

    // Height-only resize (same panelWidth = 600) must NOT invalidate cache
    EXPECT_FALSE(cache.OnPanelWidthChanged(600));
    EXPECT_TRUE(cache.GetCachedHeight(0).has_value());
    EXPECT_EQ(*cache.GetCachedHeight(0), initialHeight0);

    // Re-querying cached visible rows performs 0 recomputations
    for (size_t i = 0; i < 20; ++i) {
        cache.GetOrCompute(i, previews[i], metrics, MockMeasureWidth);
    }
    EXPECT_EQ(cache.GetComputeCount(), 20u);

    // Width-change resize (600 -> 200) invalidates cache
    EXPECT_TRUE(cache.OnPanelWidthChanged(200));
    EXPECT_FALSE(cache.GetCachedHeight(0).has_value());

    // Lazy recomputation at narrower width produces more wrapped lines & taller card
    cache.ResetComputeCount();
    const auto& narrowLayout0 = cache.GetOrCompute(0, previews[0], metrics, MockMeasureWidth);
    EXPECT_EQ(cache.GetComputeCount(), 1u);
    EXPECT_TRUE(narrowLayout0.height > initialHeight0);
    EXPECT_TRUE(narrowLayout0.wrappedLines.size() > 1u);
    EXPECT_FALSE(cache.GetCachedHeight(1).has_value());
}

void TestSubfolderPreviewCapping() {
    // 1. Empty folder
    {
        CardViewLayout::SubfolderPreviewBuilder builder(10, 250);
        EXPECT_FALSE(builder.IsCapped());
        EXPECT_EQ(builder.GetResult(), "");
        EXPECT_EQ(builder.GetLineCount(), 0u);
    }

    // 2. Small folder with subfolder and note
    {
        CardViewLayout::SubfolderPreviewBuilder builder(10, 250);
        EXPECT_TRUE(builder.AddChild(true, "SubA"));
        EXPECT_TRUE(builder.AddChild(false, "Note1"));
        EXPECT_FALSE(builder.IsCapped());
        EXPECT_EQ(builder.GetLineCount(), 2u);
        EXPECT_EQ(builder.GetResult(), "[SubA]\n\xC2\xB7 Note1");
    }

    // 3. Mega-folder (5,000 children) capped at MAX_PREVIEW_LINES = 10
    {
        CardViewLayout::SubfolderPreviewBuilder builder(10, 250);
        size_t visited = 0;
        for (size_t i = 0; i < 5000; ++i) {
            ++visited;
            if (!builder.AddChild(false, "N" + std::to_string(i))) {
                break;
            }
        }
        EXPECT_EQ(visited, 11u); // Stops immediately on the 11th child!
        EXPECT_TRUE(builder.IsCapped());
        EXPECT_EQ(builder.GetLineCount(), 10u);
        EXPECT_TRUE(builder.GetCodePointLength() <= 250u);
        EXPECT_TRUE(builder.GetResult().ends_with("..."));
        EXPECT_TRUE(IsValidUtf8(builder.GetResult()));
    }

    // 4. Long CJK child names capped at MAX_PREVIEW_LEN = 250 code points
    {
        CardViewLayout::SubfolderPreviewBuilder builder(10, 250);
        // 100 CJK chars per child name
        std::string longCjk;
        for (int i = 0; i < 100; ++i) {
            longCjk += "\xE6\xB5\x8B"; // 测
        }
        size_t visited = 0;
        for (int i = 0; i < 10; ++i) {
            ++visited;
            if (!builder.AddChild(false, longCjk)) {
                break;
            }
        }
        EXPECT_EQ(visited, 3u); // 102 + 1 + 102 = 205, 3rd child overflows 250 and caps
        EXPECT_TRUE(builder.IsCapped());
        EXPECT_TRUE(builder.GetCodePointLength() <= 250u);
        EXPECT_EQ(CardViewLayout::CountUtf8CodePoints(builder.GetResult()), builder.GetCodePointLength());
        EXPECT_TRUE(builder.GetResult().ends_with("..."));
        EXPECT_TRUE(IsValidUtf8(builder.GetResult()));
    }

    // 5. Exact maxLen fit followed by another child trims cleanly to maxLen with "..."
    {
        CardViewLayout::SubfolderPreviewBuilder builder(10, 20);
        EXPECT_TRUE(builder.AddChild(true, "123456789012345678")); // "[123456789012345678]" = 20 chars
        EXPECT_FALSE(builder.IsCapped());
        EXPECT_EQ(builder.GetCodePointLength(), 20u);
        EXPECT_FALSE(builder.AddChild(false, "More"));
        EXPECT_TRUE(builder.IsCapped());
        EXPECT_EQ(builder.GetCodePointLength(), 20u);
        EXPECT_EQ(builder.GetResult(), "[1234567890123456...");
    }
}

void TestWrapHighlightedSnippet() {
    // Highlighted phrase spanning across a soft line wrap (80px = 10 ASCII chars)
    const std::string marked = "Hello \x1Eworld foo\x1F bar";
    auto lines = CardViewLayout::WrapHighlightedCardText(marked, 80, MockMeasureWidth);
    EXPECT_EQ(lines.size(), 3u);
    // Line 0: "Hello" (unhighlighted)
    EXPECT_EQ(lines[0].size(), 1u);
    EXPECT_EQ(lines[0][0].text, "Hello");
    EXPECT_FALSE(lines[0][0].highlighted);
    // Line 1: "world foo" (highlighted)
    EXPECT_EQ(lines[1].size(), 1u);
    EXPECT_EQ(lines[1][0].text, "world foo");
    EXPECT_TRUE(lines[1][0].highlighted);
    // Line 2: "bar" (unhighlighted)
    EXPECT_EQ(lines[2].size(), 1u);
    EXPECT_EQ(lines[2][0].text, "bar");
    EXPECT_FALSE(lines[2][0].highlighted);

    // Highlighted CJK token split across line wrap (64px = 4 CJK chars)
    // "这是\x1E一段测试\x1F文本" -> Line 0: "这是" (normal) + "一段" (hl); Line 1: "测试" (hl) + "文本" (normal)
    const std::string cjkMarked =
        "\xE8\xBF\x99\xE6\x98\xAF\x1E\xE4\xB8\x80\xE6\xAE\xB5\xE6\xB5\x8B\xE8\xAF\x95\x1F\xE6\x96\x87\xE6\x9C\xAC";
    auto cjkLines = CardViewLayout::WrapHighlightedCardText(cjkMarked, 64, MockMeasureWidth);
    EXPECT_EQ(cjkLines.size(), 2u);
    EXPECT_EQ(cjkLines[0].size(), 2u);
    EXPECT_EQ(cjkLines[0][0].text, "\xE8\xBF\x99\xE6\x98\xAF");
    EXPECT_FALSE(cjkLines[0][0].highlighted);
    EXPECT_EQ(cjkLines[0][1].text, "\xE4\xB8\x80\xE6\xAE\xB5");
    EXPECT_TRUE(cjkLines[0][1].highlighted);
    EXPECT_EQ(cjkLines[1].size(), 2u);
    EXPECT_EQ(cjkLines[1][0].text, "\xE6\xB5\x8B\xE8\xAF\x95");
    EXPECT_TRUE(cjkLines[1][0].highlighted);
    EXPECT_EQ(cjkLines[1][1].text, "\xE6\x96\x87\xE6\x9C\xAC");
    EXPECT_FALSE(cjkLines[1][1].highlighted);

    // Verify binary-search wrapping does far fewer measureWidth calls than per-character looping
    std::string longSnippet = "prefix ";
    for (int i = 0; i < 40; ++i) {
        longSnippet += "\x1Eword\x1F ";
    }
    size_t measureCalls = 0;
    auto countingMeasure = [&](std::string_view sv) -> int {
        ++measureCalls;
        return MockMeasureWidth(sv);
    };
    auto wrappedLong = CardViewLayout::WrapHighlightedCardText(longSnippet, 200, countingMeasure);
    EXPECT_TRUE(wrappedLong.size() >= 3u);
    // Plain length is ~207 chars; binary search over ~9 lines takes well under 100 calls (vs >200 per-char)
    EXPECT_TRUE(measureCalls < 120u);

    // Verify CardLayoutCache::GetOrComputeHighlighted caches height & invalidates on width change
    CardViewLayout::CardLayoutMetrics metrics;
    CardViewLayout::CardLayoutCache cache;
    cache.Reset(1, 300);
    const auto& hlLayout = cache.GetOrComputeHighlighted(0, marked, metrics, MockMeasureWidth);
    EXPECT_TRUE(hlLayout.valid);
    EXPECT_TRUE(hlLayout.height > 0);
    EXPECT_FALSE(hlLayout.highlightedLines.empty());
    EXPECT_TRUE(cache.GetCachedHeight(0).has_value());
    EXPECT_TRUE(cache.OnPanelWidthChanged(120));
    EXPECT_FALSE(cache.GetCachedHeight(0).has_value());
}

} // namespace

int main() {
    TestWrapLatinExact();
    TestWrapCjkAndMixed();
    TestWrapEdgeCases();
    TestEllipsizeEnd();
    TestHeightCacheInvalidation();
    TestSubfolderPreviewCapping();
    TestWrapHighlightedSnippet();

    if (g_failures > 0) {
        std::cerr << g_failures << " test(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All card_view_layout_tests passed.\n";
    return EXIT_SUCCESS;
}
