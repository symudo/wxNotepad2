#pragma once
#include "ThemeColours.h"
#include <Windows.h>
#include <dwmapi.h>
#include <uxtheme.h>
#pragma comment(lib, "dwmapi.lib")
#include <wx/brush.h>
#include <wx/dc.h>
#include <wx/dialog.h>
#include <wx/icon.h>
#include <wx/iconbndl.h>
#include <wx/msw/private.h>
#include <wx/panel.h>
#include <wx/pen.h>
#include <wx/settings.h>
#include <wx/window.h>

inline wxIconBundle LoadAppIconBundle() {
    wxIconBundle bundle;
    HINSTANCE hInst = wxGetInstance();
    for (int sz : { 16, 24, 32, 48, 64, 128, 256 }) {
        HICON hIcon = static_cast<HICON>(::LoadImageW(
            hInst, L"MAINICON", IMAGE_ICON, sz, sz, LR_DEFAULTCOLOR));
        if (hIcon) {
            wxIcon ic;
            ic.CreateFromHICON(hIcon);
            if (ic.IsOk()) {
                bundle.AddIcon(ic);
            } else {
                ::DestroyIcon(hIcon);
            }
        }
    }
    return bundle;
}

inline bool IsWindowsSystemDarkMode() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    LSTATUS status = ::RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        nullptr,
        &value,
        &size
    );
    if (status == ERROR_SUCCESS) {
        return value == 0;
    }
    return wxSystemSettings::GetAppearance().IsDark();
}

inline void SetWindowDarkMode(HWND hwnd, bool isDark) {
    if (!hwnd) return;

    // 1. 设置 Windows 10/11 uxtheme 内部暗色支持与刷新
    enum PreferredAppMode {
        Default = 0,
        AllowDark = 1,
        ForceDark = 2,
        ForceLight = 3,
        Max = 4
    };
    HMODULE hUxtheme = ::GetModuleHandleW(L"uxtheme.dll");
    if (!hUxtheme) hUxtheme = ::LoadLibraryW(L"uxtheme.dll");
    if (hUxtheme) {
        // ordinal 135: SetPreferredAppMode (Win10 1903+)
        auto fnSetPreferredAppMode = reinterpret_cast<PreferredAppMode(WINAPI*)(PreferredAppMode)>(
            ::GetProcAddress(hUxtheme, MAKEINTRESOURCEA(135)));
        if (fnSetPreferredAppMode) {
            fnSetPreferredAppMode(isDark ? ForceDark : ForceLight);
        }
        // ordinal 133: AllowDarkModeForWindow (Win10 1809+)
        auto fnAllowDarkModeForWindow = reinterpret_cast<BOOL(WINAPI*)(HWND, BOOL)>(
            ::GetProcAddress(hUxtheme, MAKEINTRESOURCEA(133)));
        if (fnAllowDarkModeForWindow) {
            fnAllowDarkModeForWindow(hwnd, isDark ? TRUE : FALSE);
        }
        // ordinal 136: FlushMenuThemes
        auto fnFlushMenuThemes = reinterpret_cast<void(WINAPI*)()>(
            ::GetProcAddress(hUxtheme, MAKEINTRESOURCEA(136)));
        if (fnFlushMenuThemes) {
            fnFlushMenuThemes();
        }
    }

    // 2. 设置窗口主题为 DarkMode_Explorer
    ::SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);

    // 3. 设置 DWM 沉浸式暗色属性 (20: Win10 2004+ / Win11, 19: Win10 1903/1909)
    BOOL useDarkMode = isDark ? TRUE : FALSE;
    if (FAILED(::DwmSetWindowAttribute(hwnd, 20, &useDarkMode, sizeof(useDarkMode)))) {
        ::DwmSetWindowAttribute(hwnd, 19, &useDarkMode, sizeof(useDarkMode));
    }

    // 4. Windows 11 DWM 标题栏、文字及边框色彩直接设定，彻底消除文字黑块或白底残留
    constexpr DWORD DWMWA_BORDER_COLOR_ID = 34;
    constexpr DWORD DWMWA_CAPTION_COLOR_ID = 35;
    constexpr DWORD DWMWA_TEXT_COLOR_ID = 36;
    constexpr COLORREF DWM_COLOR_DEFAULT = 0xFFFFFFFE;

    if (isDark) {
        COLORREF captionColor = RGB(0x1E, 0x1E, 0x1E); // #1E1E1E 标题栏背景完全涂黑
        COLORREF textColor = RGB(0xD4, 0xD4, 0xD4);    // #D4D4D4 标题栏文字浅灰
        COLORREF borderColor = RGB(0x3E, 0x3E, 0x42);  // #3E3E42 窗口边框暗色
        ::DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR_ID, &captionColor, sizeof(captionColor));
        ::DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR_ID, &textColor, sizeof(textColor));
        ::DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR_ID, &borderColor, sizeof(borderColor));
    } else {
        COLORREF defaultColor = DWM_COLOR_DEFAULT;
        ::DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR_ID, &defaultColor, sizeof(defaultColor));
        ::DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR_ID, &defaultColor, sizeof(defaultColor));
        ::DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR_ID, &defaultColor, sizeof(defaultColor));
    }

    // 5. 触发非客户区与系统主题完全重绘
    ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    ::SendMessageW(hwnd, WM_THEMECHANGED, 0, 0);
    ::SendMessageW(hwnd, WM_NCPAINT, 1, 0);
    ::RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

inline void ApplyControlThemeRecursive(wxWindow* win, bool isDark) {
    if (!win) return;
    wxString cls = win->GetClassInfo()->GetClassName();
    if (cls == "wxColourPickerCtrl" || cls == "wxFontPickerCtrl") {
        return;
    }

    HWND hwnd = (HWND)win->GetHWND();
    if (isDark) {
        if (cls == "wxCheckBox" || cls == "wxRadioButton" || cls == "wxStaticBox") {
            // 关闭系统浅色主题覆写，确保复选框/分组框在深色背景下正常绘制深底浅字
            if (hwnd) ::SetWindowTheme(hwnd, L"", L"");
            win->SetBackgroundColour(ThemeColours::DarkBgBase);
            win->SetForegroundColour(ThemeColours::DarkTextPrimary);
        } else if (cls == "wxHyperlinkCtrl") {
            if (hwnd) ::SetWindowTheme(hwnd, L"DarkMode_Explorer", NULL);
            win->SetBackgroundColour(ThemeColours::DarkBgBase);
            win->SetForegroundColour(wxColour(0x4E, 0xA1, 0xFF));
        } else if (cls == "wxButton" || cls == "wxBitmapButton") {
            if (hwnd) ::SetWindowTheme(hwnd, L"DarkMode_Explorer", NULL);
            win->SetBackgroundColour(ThemeColours::DarkBgSecondary);
            win->SetForegroundColour(ThemeColours::DarkTextPrimary);
        } else if (cls == "wxTextCtrl" || cls == "wxChoice" || cls == "wxComboBox" || cls == "wxSpinCtrl") {
            if (hwnd) ::SetWindowTheme(hwnd, L"DarkMode_Explorer", NULL);
            win->SetBackgroundColour(ThemeColours::DarkBgSecondary);
            win->SetForegroundColour(ThemeColours::DarkTextPrimary);
        } else {
            if (hwnd) ::SetWindowTheme(hwnd, L"DarkMode_Explorer", NULL);
            win->SetBackgroundColour(ThemeColours::DarkBgBase);
            win->SetForegroundColour(ThemeColours::DarkTextPrimary);
            // 阻断 wxNotebook Tab 页、wxScrolledWindow 与 wxDialog 子类被 Windows 主题刷回纯白背景
            if (wxDynamicCast(win, wxPanel) != nullptr || wxDynamicCast(win, wxDialog) != nullptr) {
                win->Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent& evt) {
                    wxDC* dc = evt.GetDC();
                    if (!dc) return;
                    wxWindow* target = wxDynamicCast(evt.GetEventObject(), wxWindow);
                    if (!target) return;
                    dc->SetBrush(wxBrush(ThemeColours::DarkBgBase));
                    dc->SetPen(*wxTRANSPARENT_PEN);
                    dc->DrawRectangle(target->GetClientRect());
                });
            }
        }
    } else if (hwnd) {
        ::SetWindowTheme(hwnd, L"Explorer", NULL);
    }

    for (wxWindow* child : win->GetChildren()) {
        ApplyControlThemeRecursive(child, isDark);
    }
}

inline void ApplyDialogTheme(wxWindow* dlg, bool isDark) {
    if (!dlg) return;
    SetWindowDarkMode((HWND)dlg->GetHWND(), isDark);
    if (isDark) {
        ApplyControlThemeRecursive(dlg, true);
        dlg->Refresh();
    }
}
