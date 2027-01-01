#include "HelperCore.h"

#include <algorithm>
#include <cstdlib>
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

template <typename T, typename U>
void ExpectEq(const T& actual, const U& expected, const char* expr, int line) {
    if (!(actual == expected)) {
        std::cerr << "[FAIL] line " << line << ": mismatch for " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT_TRUE(x) ExpectTrue((x), #x, __LINE__)
#define EXPECT_EQ(a, b) ExpectEq((a), (b), #a " == " #b, __LINE__)

void TestCutStringForPreviewBoundary() {
    // 246-character first line + '\n' + "abc" -> total length 250 == MAX_PREVIEW_LEN (no truncation)
    // Add extra chars so total > MAX_PREVIEW_LEN and hits the limit = MAX_PREVIEW_LEN - 3 (247) boundary
    {
        const std::wstring line246(246, L'a');
        const std::wstring input = line246 + L"\nabcdef";
        const std::wstring preview = HelperCore::CutStringForPreview(input);
        EXPECT_TRUE(preview.size() <= MAX_PREVIEW_LEN);
        EXPECT_TRUE(preview.ends_with(L"..."));
        EXPECT_EQ(preview, line246 + L"...");
    }

    // 247-character first line (exact MAX_PREVIEW_LEN - 3) + '\n' + "abc" -> must not underflow size_t
    {
        const std::wstring line247(247, L'b');
        const std::wstring input = line247 + L"\nabc";
        const std::wstring preview = HelperCore::CutStringForPreview(input);
        EXPECT_TRUE(preview.size() <= MAX_PREVIEW_LEN);
        EXPECT_TRUE(preview.ends_with(L"..."));
        EXPECT_EQ(preview, line247 + L"...");
    }

    // 245-character first line + '\n' + "abcdef" -> fits 1 char of second line before "..."
    {
        const std::wstring line245(245, L'c');
        const std::wstring input = line245 + L"\nabcdef";
        const std::wstring preview = HelperCore::CutStringForPreview(input);
        EXPECT_TRUE(preview.size() <= MAX_PREVIEW_LEN);
        EXPECT_TRUE(preview.ends_with(L"..."));
        EXPECT_EQ(preview, line245 + L"\na...");
    }

    // Empty and short strings returned unchanged
    EXPECT_EQ(HelperCore::CutStringForPreview(L""), std::wstring{});
    EXPECT_EQ(HelperCore::CutStringForPreview(L"short note"), std::wstring(L"short note"));
}

void TestSanitizeFileName() {
    EXPECT_EQ(HelperCore::SanitizeFileName(L"CON"), std::wstring(L"CON_"));
    EXPECT_EQ(HelperCore::SanitizeFileName(L"con.txt"), std::wstring(L"con.txt_"));
    EXPECT_EQ(HelperCore::SanitizeFileName(L"COM9"), std::wstring(L"COM9_"));
    EXPECT_EQ(HelperCore::SanitizeFileName(L"foo\x01:bar.. "), std::wstring(L"foo_bar"));
    EXPECT_EQ(HelperCore::SanitizeFileName(L"..."), std::wstring(L"\u672A\u547D\u540D"));

    // Additional Windows reserved names and normal filenames
    EXPECT_EQ(HelperCore::SanitizeFileName(L"lpt1.md"), std::wstring(L"lpt1.md_"));
    EXPECT_EQ(HelperCore::SanitizeFileName(L"NUL"), std::wstring(L"NUL_"));
    EXPECT_EQ(HelperCore::SanitizeFileName(L"  notes/2026?  "), std::wstring(L"notes_2026_"));
}

void TestPathInfoOrdering() {
    struct Entry {
        std::wstring fullpath;
        bool isDir;
        bool operator<(const Entry& other) const noexcept {
            return HelperCore::ComparePathInfoLess(fullpath, isDir, other.fullpath, other.isDir);
        }
    };

    std::vector<Entry> entries = {
        { L"dir-2", true },
        { L"dir\\a.txt", false },
        { L"dir", true },
        { L"dir1", true },
    };
    std::sort(entries.begin(), entries.end());

    EXPECT_EQ(entries.size(), 4u);
    EXPECT_EQ(entries[0].fullpath, std::wstring(L"dir"));
    EXPECT_EQ(entries[1].fullpath, std::wstring(L"dir\\a.txt"));
    EXPECT_EQ(entries[2].fullpath, std::wstring(L"dir-2"));
    EXPECT_EQ(entries[3].fullpath, std::wstring(L"dir1"));

    // Forward-slash variant and isDir tie-breaker (directory before file with identical path)
    EXPECT_TRUE(HelperCore::ComparePathInfoLess(L"dir/a.txt", false, L"dir-2", true));
    EXPECT_TRUE(HelperCore::ComparePathInfoLess(L"same", true, L"same", false));
    EXPECT_TRUE(!HelperCore::ComparePathInfoLess(L"same", false, L"same", true));
}

void TestExprAndBlankCharHelpers() {
    // te_is_num
    EXPECT_TRUE(te_is_num("0") != 0);
    EXPECT_TRUE(te_is_num("9") != 0);
    EXPECT_TRUE(te_is_num("5abc") != 0);
    EXPECT_EQ(te_is_num("/"), 0u);
    EXPECT_EQ(te_is_num(":"), 0u);
    EXPECT_EQ(te_is_num("a"), 0u);
    EXPECT_EQ(te_is_num(""), 0u);
    EXPECT_EQ(te_is_num(nullptr), 0u);

    // te_is_op
    EXPECT_TRUE(te_is_op(nullptr) != 0);
    EXPECT_TRUE(te_is_op("") != 0);
    EXPECT_TRUE(te_is_op("+") != 0);
    EXPECT_TRUE(te_is_op("-") != 0);
    EXPECT_TRUE(te_is_op("*") != 0);
    EXPECT_TRUE(te_is_op("/") != 0);
    EXPECT_TRUE(te_is_op("(") != 0);
    EXPECT_TRUE(te_is_op(")") != 0);
    EXPECT_TRUE(te_is_op(" ") != 0);
    EXPECT_TRUE(te_is_op("\t") != 0);
    EXPECT_TRUE(te_is_op("==") != 0);
    EXPECT_TRUE(te_is_op("&&") != 0);
    EXPECT_TRUE(te_is_op("||") != 0);
    EXPECT_EQ(te_is_op("="), 0);
    EXPECT_EQ(te_is_op("&"), 0);
    EXPECT_EQ(te_is_op("|"), 0);
    EXPECT_EQ(te_is_op("x"), 0);
    EXPECT_EQ(te_is_op("3"), 0);

    // IsBlankChar
    EXPECT_TRUE(IsBlankChar(' '));
    EXPECT_TRUE(IsBlankChar('\t'));
    EXPECT_TRUE(IsBlankChar('\n'));
    EXPECT_TRUE(IsBlankChar('\r'));
    EXPECT_TRUE(!IsBlankChar('a'));
    EXPECT_TRUE(!IsBlankChar('\0'));
}

void TestChangeSVGColor() {
    // Overload 1: case-insensitive replace returning std::string
    {
        const char* svg = "<svg><path fill=\"#12abEF\" stroke=\"#12ABef\"/></svg>";
        EXPECT_EQ(
            ChangeSVGColor(svg, "#12abef", "#ff00aa"),
            std::string("<svg><path fill=\"#ff00aa\" stroke=\"#ff00aa\"/></svg>"));
        EXPECT_EQ(ChangeSVGColor(nullptr, "#000", "#fff"), std::string{});
        EXPECT_EQ(ChangeSVGColor(svg, nullptr, "#fff"), std::string(svg));
        EXPECT_EQ(ChangeSVGColor(svg, "#12abef", nullptr), std::string(svg));
        EXPECT_EQ(ChangeSVGColor(svg, "", "#fff"), std::string(svg));
    }

    // Overload 2: in-place buffer copy with index or fill="# fallback
    {
        const char* svg = "<svg><path fill=\"#112233\"/></svg>";
        char buff[128] = {};

        // Valid index pointing directly after '#'
        const int hashColorIdx = 18;
        EXPECT_EQ(
            std::string(ChangeSVGColor(buff, svg, "aabbcc", hashColorIdx)),
            std::string("<svg><path fill=\"#aabbcc\"/></svg>"));

        // Invalid index falls back to searching for fill="#
        EXPECT_EQ(
            std::string(ChangeSVGColor(buff, svg, "ddeeff", 0)),
            std::string("<svg><path fill=\"#ddeeff\"/></svg>"));

        // Short or null color leaves copied SVG unchanged
        EXPECT_EQ(
            std::string(ChangeSVGColor(buff, svg, "123", hashColorIdx)),
            std::string(svg));
        EXPECT_EQ(
            std::string(ChangeSVGColor(buff, svg, nullptr, hashColorIdx)),
            std::string(svg));
    }
}

void TestNormalizeAutoSaveDelayMs() {
    EXPECT_EQ(NormalizeAutoSaveDelayMs(-100), 0);
    EXPECT_EQ(NormalizeAutoSaveDelayMs(0), 0);
    EXPECT_EQ(NormalizeAutoSaveDelayMs(1), 200);
    EXPECT_EQ(NormalizeAutoSaveDelayMs(199), 200);
    EXPECT_EQ(NormalizeAutoSaveDelayMs(200), 200);
    EXPECT_EQ(NormalizeAutoSaveDelayMs(1500), 1500);
    EXPECT_EQ(NormalizeAutoSaveDelayMs(60000), 60000);
    EXPECT_EQ(NormalizeAutoSaveDelayMs(60001), 60000);
    EXPECT_EQ(NormalizeAutoSaveDelayMs(999999), 60000);
}

} // namespace

int main() {
    TestCutStringForPreviewBoundary();
    TestSanitizeFileName();
    TestPathInfoOrdering();
    TestExprAndBlankCharHelpers();
    TestChangeSVGColor();
    TestNormalizeAutoSaveDelayMs();

    if (g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All helper regression tests passed.\n";
    return EXIT_SUCCESS;
}
