#include "ThemeHelper.h"

#include <cstdlib>
#include <iostream>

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

void TestNormalizeAndResolveThemeMode() {
    EXPECT_EQ(NormalizeThemeMode(0), ThemeMode::System);
    EXPECT_EQ(NormalizeThemeMode(1), ThemeMode::Light);
    EXPECT_EQ(NormalizeThemeMode(2), ThemeMode::Dark);
    EXPECT_EQ(NormalizeThemeMode(-1), ThemeMode::System);
    EXPECT_EQ(NormalizeThemeMode(99), ThemeMode::System);

    EXPECT_FALSE(ResolveEffectiveDarkMode(ThemeMode::System, false));
    EXPECT_TRUE(ResolveEffectiveDarkMode(ThemeMode::System, true));
    EXPECT_FALSE(ResolveEffectiveDarkMode(ThemeMode::Light, false));
    EXPECT_FALSE(ResolveEffectiveDarkMode(ThemeMode::Light, true));
    EXPECT_TRUE(ResolveEffectiveDarkMode(ThemeMode::Dark, false));
    EXPECT_TRUE(ResolveEffectiveDarkMode(ThemeMode::Dark, true));
}

void TestSystemThemeSyncTransitions() {
    // Follow System reacts when OS switches between Light and Dark
    EXPECT_TRUE(ShouldSyncSystemTheme(ThemeMode::System, false, true));
    EXPECT_TRUE(ShouldSyncSystemTheme(ThemeMode::System, true, false));

    // Follow System is a no-op when resolved dark state already matches (prevents WM_THEMECHANGED loops)
    EXPECT_FALSE(ShouldSyncSystemTheme(ThemeMode::System, false, false));
    EXPECT_FALSE(ShouldSyncSystemTheme(ThemeMode::System, true, true));

    // Explicit Light mode ignores OS switches
    EXPECT_FALSE(ShouldSyncSystemTheme(ThemeMode::Light, false, true));
    EXPECT_FALSE(ShouldSyncSystemTheme(ThemeMode::Light, false, false));
    EXPECT_FALSE(ShouldSyncSystemTheme(ThemeMode::Light, true, false));

    // Explicit Dark mode ignores OS switches
    EXPECT_FALSE(ShouldSyncSystemTheme(ThemeMode::Dark, true, false));
    EXPECT_FALSE(ShouldSyncSystemTheme(ThemeMode::Dark, true, true));
    EXPECT_FALSE(ShouldSyncSystemTheme(ThemeMode::Dark, false, true));
}

void TestClassifyThemeAndRestartChanges() {
    const ThemeSettingsSnapshot base{
        0,          // themeMode (System)
        false,      // darkMode
        "#1F1F1F",  // defaultThemeColor
        "#B0B0B0",  // darkModeThemeColor
        32,         // toolbarIconSize
        64,         // treeIconSize
        false       // hideNavbar
    };

    // No changes
    {
        const ThemeSettingsDiff diff = ClassifyThemeAndRestartChanges(base, base);
        EXPECT_FALSE(diff.liveThemeChanged);
        EXPECT_FALSE(diff.needsRestart);
    }

    // Theme mode change applies live without restart
    {
        ThemeSettingsSnapshot next = base;
        next.themeMode = 2;
        next.darkMode = true;
        const ThemeSettingsDiff diff = ClassifyThemeAndRestartChanges(base, next);
        EXPECT_TRUE(diff.liveThemeChanged);
        EXPECT_FALSE(diff.needsRestart);
    }

    // Theme mode switch with same effective dark state (e.g. System(Light) -> Light) applies live without restart
    {
        ThemeSettingsSnapshot next = base;
        next.themeMode = 1;
        next.darkMode = false;
        const ThemeSettingsDiff diff = ClassifyThemeAndRestartChanges(base, next);
        EXPECT_TRUE(diff.liveThemeChanged);
        EXPECT_FALSE(diff.needsRestart);
    }

    // Default (light) accent color change applies live without restart
    {
        ThemeSettingsSnapshot next = base;
        next.defaultThemeColor = "#0055AA";
        const ThemeSettingsDiff diff = ClassifyThemeAndRestartChanges(base, next);
        EXPECT_TRUE(diff.liveThemeChanged);
        EXPECT_FALSE(diff.needsRestart);
    }

    // Dark mode accent color change applies live without restart
    {
        ThemeSettingsSnapshot next = base;
        next.darkModeThemeColor = "#D0D0D0";
        const ThemeSettingsDiff diff = ClassifyThemeAndRestartChanges(base, next);
        EXPECT_TRUE(diff.liveThemeChanged);
        EXPECT_FALSE(diff.needsRestart);
    }

    // Toolbar icon size change still requires restart only
    {
        ThemeSettingsSnapshot next = base;
        next.toolbarIconSize = 48;
        const ThemeSettingsDiff diff = ClassifyThemeAndRestartChanges(base, next);
        EXPECT_FALSE(diff.liveThemeChanged);
        EXPECT_TRUE(diff.needsRestart);
    }

    // Tree icon size change still requires restart only
    {
        ThemeSettingsSnapshot next = base;
        next.treeIconSize = 48;
        const ThemeSettingsDiff diff = ClassifyThemeAndRestartChanges(base, next);
        EXPECT_FALSE(diff.liveThemeChanged);
        EXPECT_TRUE(diff.needsRestart);
    }

    // Hide navbar change still requires restart only
    {
        ThemeSettingsSnapshot next = base;
        next.hideNavbar = true;
        const ThemeSettingsDiff diff = ClassifyThemeAndRestartChanges(base, next);
        EXPECT_FALSE(diff.liveThemeChanged);
        EXPECT_TRUE(diff.needsRestart);
    }

    // Combined theme + icon size change triggers both live theme update and restart prompt
    {
        ThemeSettingsSnapshot next = base;
        next.themeMode = 2;
        next.darkMode = true;
        next.toolbarIconSize = 40;
        const ThemeSettingsDiff diff = ClassifyThemeAndRestartChanges(base, next);
        EXPECT_TRUE(diff.liveThemeChanged);
        EXPECT_TRUE(diff.needsRestart);
    }
}

} // namespace

int main() {
    TestNormalizeAndResolveThemeMode();
    TestSystemThemeSyncTransitions();
    TestClassifyThemeAndRestartChanges();

    if (g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All theme helper tests passed.\n";
    return EXIT_SUCCESS;
}
