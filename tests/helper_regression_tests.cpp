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

void TestIsDarkRgbAndInversion() {
    // Pure extremes and theme base colors
    EXPECT_TRUE(HelperCore::IsDarkRgb(0, 0, 0));
    EXPECT_TRUE(!HelperCore::IsDarkRgb(255, 255, 255));
    EXPECT_TRUE(HelperCore::IsDarkRgb(HelperCore::kDarkDefaultBg));
    EXPECT_TRUE(!HelperCore::IsDarkRgb(HelperCore::kLightDefaultBg));

    // Exact luminance threshold at 128.0: in IEEE-754 double arithmetic,
    // 0.299*128 + 0.587*128 + 0.114*128 evaluates just below 128.0, whereas 129 is >= 128.0
    EXPECT_TRUE(HelperCore::IsDarkRgb(127, 127, 127));
    EXPECT_TRUE(HelperCore::IsDarkRgb(128, 128, 128));
    EXPECT_TRUE(!HelperCore::IsDarkRgb(129, 129, 129));

    // Weighted RGB channel verification
    EXPECT_TRUE(HelperCore::IsDarkRgb(255, 0, 0));   // 76.245 < 128
    EXPECT_TRUE(!HelperCore::IsDarkRgb(0, 255, 0));  // 149.685 >= 128
    EXPECT_TRUE(HelperCore::IsDarkRgb(0, 0, 255));   // 29.07 < 128

    // Inversion returns pure white on dark and pure black on light
    const HelperCore::RgbColor white{ 255, 255, 255 };
    const HelperCore::RgbColor black{ 0, 0, 0 };
    EXPECT_EQ(HelperCore::GetInvertedRgb(0, 0, 0), white);
    EXPECT_EQ(HelperCore::GetInvertedRgb(127, 127, 127), white);
    EXPECT_EQ(HelperCore::GetInvertedRgb(128, 128, 128), white);
    EXPECT_EQ(HelperCore::GetInvertedRgb(129, 129, 129), black);
    EXPECT_EQ(HelperCore::GetInvertedRgb(255, 255, 255), black);
    EXPECT_EQ(HelperCore::GetInvertedRgb(HelperCore::kDarkDefaultBg), white);
    EXPECT_EQ(HelperCore::GetInvertedRgb(HelperCore::kLightDefaultBg), black);
}

void TestResolveEditorColorsMigrationAndFlags() {
    const HelperCore::RgbColor legacyBlack{ 0x00, 0x00, 0x00 };
    const HelperCore::RgbColor legacyWhite{ 0xFF, 0xFF, 0xFF };
    const HelperCore::RgbColor customFg{ 0x11, 0x22, 0x33 };
    const HelperCore::RgbColor customBg{ 0xFA, 0xF0, 0xE6 };

    // 1. Legacy config without UseCustom: #000000/#FFFFFF migrates to theme defaults (non-custom)
    {
        HelperCore::EditorColorInput darkLegacy;
        darkLegacy.isDark = true;
        darkLegacy.hasUseCustom = false;
        darkLegacy.hasValidFg = true;
        darkLegacy.parsedFg = legacyBlack;
        darkLegacy.hasValidBg = true;
        darkLegacy.parsedBg = legacyWhite;

        const auto resolved = HelperCore::ResolveEditorColors(darkLegacy);
        EXPECT_TRUE(!resolved.useCustom);
        EXPECT_EQ(resolved.foreground, HelperCore::kDarkDefaultFg);
        EXPECT_EQ(resolved.background, HelperCore::kDarkDefaultBg);
    }
    {
        HelperCore::EditorColorInput lightLegacy;
        lightLegacy.isDark = false;
        lightLegacy.hasUseCustom = false;
        lightLegacy.hasValidFg = true;
        lightLegacy.parsedFg = legacyBlack;
        lightLegacy.hasValidBg = true;
        lightLegacy.parsedBg = legacyWhite;

        const auto resolved = HelperCore::ResolveEditorColors(lightLegacy);
        EXPECT_TRUE(!resolved.useCustom);
        EXPECT_EQ(resolved.foreground, HelperCore::kLightDefaultFg);
        EXPECT_EQ(resolved.background, HelperCore::kLightDefaultBg);
    }

    // 2. Legacy config without UseCustom: missing both or only one legacy default stays non-custom
    {
        HelperCore::EditorColorInput emptyDark;
        emptyDark.isDark = true;
        const auto resolved = HelperCore::ResolveEditorColors(emptyDark);
        EXPECT_TRUE(!resolved.useCustom);
        EXPECT_EQ(resolved.foreground, HelperCore::kDarkDefaultFg);
        EXPECT_EQ(resolved.background, HelperCore::kDarkDefaultBg);
    }
    {
        HelperCore::EditorColorInput onlyLegacyFg;
        onlyLegacyFg.isDark = true;
        onlyLegacyFg.hasValidFg = true;
        onlyLegacyFg.parsedFg = legacyBlack;
        const auto resolved = HelperCore::ResolveEditorColors(onlyLegacyFg);
        EXPECT_TRUE(!resolved.useCustom);
        EXPECT_EQ(resolved.foreground, HelperCore::kDarkDefaultFg);
        EXPECT_EQ(resolved.background, HelperCore::kDarkDefaultBg);
    }
    {
        HelperCore::EditorColorInput onlyLegacyBg;
        onlyLegacyBg.isDark = true;
        onlyLegacyBg.hasValidBg = true;
        onlyLegacyBg.parsedBg = legacyWhite;
        const auto resolved = HelperCore::ResolveEditorColors(onlyLegacyBg);
        EXPECT_TRUE(!resolved.useCustom);
        EXPECT_EQ(resolved.foreground, HelperCore::kDarkDefaultFg);
        EXPECT_EQ(resolved.background, HelperCore::kDarkDefaultBg);
    }

    // 3. Legacy config without UseCustom: non-default fg or bg preserves custom intent
    {
        HelperCore::EditorColorInput legacyCustomFg;
        legacyCustomFg.isDark = true;
        legacyCustomFg.hasUseCustom = false;
        legacyCustomFg.hasValidFg = true;
        legacyCustomFg.parsedFg = customFg;
        legacyCustomFg.hasValidBg = true;
        legacyCustomFg.parsedBg = legacyWhite;

        const auto resolved = HelperCore::ResolveEditorColors(legacyCustomFg);
        EXPECT_TRUE(resolved.useCustom);
        EXPECT_EQ(resolved.foreground, customFg);
        EXPECT_EQ(resolved.background, legacyWhite);
    }
    {
        HelperCore::EditorColorInput legacyCustomFgMissingBg;
        legacyCustomFgMissingBg.isDark = true;
        legacyCustomFgMissingBg.hasUseCustom = false;
        legacyCustomFgMissingBg.hasValidFg = true;
        legacyCustomFgMissingBg.parsedFg = customFg;
        legacyCustomFgMissingBg.hasValidBg = false;

        const auto resolved = HelperCore::ResolveEditorColors(legacyCustomFgMissingBg);
        EXPECT_TRUE(resolved.useCustom);
        EXPECT_EQ(resolved.foreground, customFg);
        EXPECT_EQ(resolved.background, HelperCore::kDarkDefaultBg);
    }

    // 4. Explicit UseCustom = false ignores custom saved colors
    {
        HelperCore::EditorColorInput explicitOff;
        explicitOff.isDark = true;
        explicitOff.hasUseCustom = true;
        explicitOff.useCustomValue = false;
        explicitOff.hasValidFg = true;
        explicitOff.parsedFg = customFg;
        explicitOff.hasValidBg = true;
        explicitOff.parsedBg = customBg;

        const auto resolved = HelperCore::ResolveEditorColors(explicitOff);
        EXPECT_TRUE(!resolved.useCustom);
        EXPECT_EQ(resolved.foreground, HelperCore::kDarkDefaultFg);
        EXPECT_EQ(resolved.background, HelperCore::kDarkDefaultBg);
    }

    // 5. Explicit UseCustom = true honors #000000/#FFFFFF even in dark mode
    {
        HelperCore::EditorColorInput explicitOnBlackOnWhite;
        explicitOnBlackOnWhite.isDark = true;
        explicitOnBlackOnWhite.hasUseCustom = true;
        explicitOnBlackOnWhite.useCustomValue = true;
        explicitOnBlackOnWhite.hasValidFg = true;
        explicitOnBlackOnWhite.parsedFg = legacyBlack;
        explicitOnBlackOnWhite.hasValidBg = true;
        explicitOnBlackOnWhite.parsedBg = legacyWhite;

        const auto resolved = HelperCore::ResolveEditorColors(explicitOnBlackOnWhite);
        EXPECT_TRUE(resolved.useCustom);
        EXPECT_EQ(resolved.foreground, legacyBlack);
        EXPECT_EQ(resolved.background, legacyWhite);
    }

    // 6. Explicit UseCustom = true falls back to theme defaults when fg or bg is missing/invalid
    {
        HelperCore::EditorColorInput missingFg;
        missingFg.isDark = true;
        missingFg.hasUseCustom = true;
        missingFg.useCustomValue = true;
        missingFg.hasValidFg = false;
        missingFg.hasValidBg = true;
        missingFg.parsedBg = customBg;

        const auto resolved = HelperCore::ResolveEditorColors(missingFg);
        EXPECT_TRUE(resolved.useCustom);
        EXPECT_EQ(resolved.foreground, HelperCore::kDarkDefaultFg);
        EXPECT_EQ(resolved.background, customBg);
    }
    {
        HelperCore::EditorColorInput missingBg;
        missingBg.isDark = false;
        missingBg.hasUseCustom = true;
        missingBg.useCustomValue = true;
        missingBg.hasValidFg = true;
        missingBg.parsedFg = customFg;
        missingBg.hasValidBg = false;

        const auto resolved = HelperCore::ResolveEditorColors(missingBg);
        EXPECT_TRUE(resolved.useCustom);
        EXPECT_EQ(resolved.foreground, customFg);
        EXPECT_EQ(resolved.background, HelperCore::kLightDefaultBg);
    }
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
    TestIsDarkRgbAndInversion();
    TestResolveEditorColorsMigrationAndFlags();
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
