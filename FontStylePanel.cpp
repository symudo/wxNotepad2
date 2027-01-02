#include "pch.h"
#include "FontStylePanel.h"
#include "App.h"
#include "HelperCore.h"
#include "ThemeColours.h"
#include "SVG_ICON.h"
#include "ThemeHelper.h"
#include "mainFrame.h"

#include <uxtheme.h>

wxBitmapBundle FontStylePanel::BuildStyleBundle(int index, bool isDark) const {
    const char* tileBg = isDark ? "#252526" : "#ffffff";
    std::string svg;
    switch (index) {
    case 0:
        svg = ChangeSVGColor(icon_font_style_default, "#ffffff", tileBg);
        if (isDark) svg = ChangeSVGColor(svg.c_str(), "#000000", "#e0e0e0");
        break;
    case 1:
        svg = ChangeSVGColor(icon_font_style_bold, "#ffffff", tileBg);
        if (isDark) svg = ChangeSVGColor(svg.c_str(), "#1f1f1f", "#e0e0e0");
        break;
    case 2:
        svg = ChangeSVGColor(icon_font_style_italic, "#ffffff", tileBg);
        if (isDark) svg = ChangeSVGColor(svg.c_str(), "#c0c0c0", "#a0a0a0");
        break;
    case 3:
        svg = ChangeSVGColor(icon_font_style_default, "#ffffff", tileBg);
        svg = ChangeSVGColor(svg.c_str(), "#000000", isDark ? "#ff5555" : "#ff0000");
        break;
    case 4:
        svg = ChangeSVGColor(icon_font_style_default, "#ffffff", tileBg);
        svg = ChangeSVGColor(svg.c_str(), "#000000", isDark ? "#5ca4ff" : "#0000ff");
        break;
    case 5:
        svg = ChangeSVGColor(icon_font_style_default, "#ffffff", "#ffff00");
        break;
    case 6:
        svg = ChangeSVGColor(icon_font_style_default, "#ffffff", "#ff00ff");
        break;
    case 7:
        svg = ChangeSVGColor(icon_font_style_default, "#ffffff", "#00ffff");
        break;
    case 8:
        svg = ChangeSVGColor(icon_font_style_title, "#ffffff", tileBg);
        if (isDark) svg = ChangeSVGColor(svg.c_str(), "#1f1f1f", "#e0e0e0");
        break;
    case 9:
        svg = ChangeSVGColor(icon_font_style_level1, "#ffffff", tileBg);
        if (isDark) svg = ChangeSVGColor(svg.c_str(), "#1f1f1f", "#e0e0e0");
        break;
    case 10:
        svg = ChangeSVGColor(icon_font_style_level2, "#ffffff", tileBg);
        if (isDark) svg = ChangeSVGColor(svg.c_str(), "#1f1f1f", "#e0e0e0");
        break;
    default:
        svg = ChangeSVGColor(icon_font_style_default, "#ffffff", tileBg);
        break;
    }
    return wxBitmapBundle::FromSVG(svg.c_str(), m_svgSize);
}

void FontStylePanel::ApplyTheme(bool isDark, bool updateBitmaps) {
    wxColour panelBg = isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgSecondary;
    wxColour btnFg = isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary;
    const wchar_t* themeName = isDark ? L"DarkMode_Explorer" : L"Explorer";

    SetBackgroundColour(panelBg);
    if (HWND hwndPopup = (HWND)GetHWND()) {
        ::SetWindowTheme(hwndPopup, themeName, NULL);
        ::SendMessageW(hwndPopup, WM_THEMECHANGED, 0, 0);
    }

    if (m_mainPanel) {
        if (HWND hwndPanel = (HWND)m_mainPanel->GetHWND()) {
            ::SetWindowTheme(hwndPanel, themeName, NULL);
            ::SendMessageW(hwndPanel, WM_THEMECHANGED, 0, 0);
        }
        m_mainPanel->SetBackgroundColour(panelBg);
        m_mainPanel->SetForegroundColour(btnFg);
    }

    for (int i = 0; i < 11; i++) {
        if (!m_buttons[i]) continue;
        if (updateBitmaps) {
            m_buttons[i]->SetBitmap(BuildStyleBundle(i, isDark));
        }
        if (HWND hwndBtn = (HWND)m_buttons[i]->GetHWND()) {
            ::SetWindowTheme(hwndBtn, themeName, NULL);
            ::SendMessageW(hwndBtn, WM_THEMECHANGED, 0, 0);
        }
        m_buttons[i]->SetBackgroundColour(panelBg);
        m_buttons[i]->SetForegroundColour(btnFg);
        m_buttons[i]->Refresh();
    }

    if (m_mainPanel) {
        m_mainPanel->Refresh();
    }
    Refresh();
}

FontStylePanel::FontStylePanel(MainFrame* parent, wxSize size)
    : wxPopupTransientWindow((wxWindow*)parent), iconSize(size), m_parent(parent) {
    bool isDark = GetMyAppInstance()->GetDarkMode();
    m_mainPanel = new wxPanel(this);
    wxGridSizer* sizer = new wxGridSizer(3, 4, 2, 2);
    wxConfigBase* config = wxConfigBase::Get();
    auto ToolbariconSize = config->ReadLong("Toolbar/IconSize", 32);
    if (ToolbariconSize < 16 || ToolbariconSize > 256) ToolbariconSize = 32;
    m_svgSize = wxSize(ToolbariconSize, ToolbariconSize);

    wxString toolTips[11] = { L"清除格式",L"粗体",L"不醒目标记",L"红色",L"蓝色",L"黄色背景",L"洋红色背景",L"浅蓝色背景",L"标题",L"大纲级别一",L"大纲级别二" };

    for (int i = 0; i < 11; i++) {
        m_buttons[i] = new wxBitmapButton(m_mainPanel, MainFrame::MENU_SET_STYLE_DEFAULT + i,
            BuildStyleBundle(i, isDark), wxDefaultPosition, iconSize);
        m_buttons[i]->SetToolTip(toolTips[i]);
        sizer->Add(m_buttons[i], 0, wxALL, 1);
    }

    ApplyTheme(isDark, false);

    m_mainPanel->SetSizer(sizer);
    sizer->Fit(m_mainPanel);
    SetClientSize(m_mainPanel->GetSize());
    Bind(wxEVT_BUTTON, [this](wxCommandEvent& event) {
        if (m_parent) {
            event.SetEventType(wxEVT_MENU);
            m_parent->ProcessWindowEvent(event);
        }
        Dismiss();
        });
}
