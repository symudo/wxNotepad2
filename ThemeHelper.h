#pragma once

#include <string>

enum class ThemeMode {
    System = 0, // 跟随系统
    Light  = 1, // 浅色模式
    Dark   = 2  // 深色模式
};

struct ThemeSettingsSnapshot {
    int themeMode = 0;
    bool darkMode = false;
    std::string defaultThemeColor;
    std::string darkModeThemeColor;
    int toolbarIconSize = 32;
    int treeIconSize = 64;
    bool hideNavbar = false;
};

struct ThemeSettingsDiff {
    bool liveThemeChanged = false;
    bool needsRestart = false;
};

inline ThemeMode NormalizeThemeMode(int modeValue) {
    if (modeValue >= 0 && modeValue <= 2) {
        return static_cast<ThemeMode>(modeValue);
    }
    return ThemeMode::System;
}

inline bool ResolveEffectiveDarkMode(ThemeMode mode, bool systemIsDark) {
    switch (mode) {
        case ThemeMode::Dark:
            return true;
        case ThemeMode::Light:
            return false;
        case ThemeMode::System:
        default:
            return systemIsDark;
    }
}

inline bool ShouldSyncSystemTheme(ThemeMode mode, bool currentDarkMode, bool systemIsDark) {
    if (mode != ThemeMode::System) {
        return false;
    }
    return ResolveEffectiveDarkMode(mode, systemIsDark) != currentDarkMode;
}

inline ThemeSettingsDiff ClassifyThemeAndRestartChanges(
    const ThemeSettingsSnapshot& before,
    const ThemeSettingsSnapshot& after
) {
    ThemeSettingsDiff diff;
    diff.liveThemeChanged =
        before.themeMode != after.themeMode ||
        before.darkMode != after.darkMode ||
        before.defaultThemeColor != after.defaultThemeColor ||
        before.darkModeThemeColor != after.darkModeThemeColor;
    diff.needsRestart =
        before.toolbarIconSize != after.toolbarIconSize ||
        before.treeIconSize != after.treeIconSize ||
        before.hideNavbar != after.hideNavbar;
    return diff;
}
