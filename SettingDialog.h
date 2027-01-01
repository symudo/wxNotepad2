#pragma once

#include <array>
#include <cstddef>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/clrpicker.h>
#include <wx/font.h>
#include <wx/fontpicker.h>
#include <wx/gdicmn.h>
#include <wx/propdlg.h>
#include <wx/slider.h>
#include <wx/textctrl.h>

class MainFrame;
class SettingDialog : public wxPropertySheetDialog {
public:
    SettingDialog(wxWindow* parent, wxWindowID id = wxID_ANY, const wxString& title =
        wxT("设置"), const wxPoint& pos = wxDefaultPosition, const wxSize& size = wxDefaultSize,
        long style = wxDEFAULT_DIALOG_STYLE, const wxString& name = wxDialogNameStr) {
        Create(parent, id, title, pos, size, style, name);
    }

    bool Create(wxWindow* parent, wxWindowID id = wxID_ANY, const wxString& title =
        wxT("设置"), const wxPoint& pos = wxDefaultPosition, const wxSize& size = wxDefaultSize,
        long style = wxDEFAULT_DIALOG_STYLE, const wxString& name = wxDialogNameStr);
    static constexpr size_t kCustomLinkCount = 5;

    //从配置文件中获取准确值，然后
//1.写入到配置文件;2.修改内存中变量;3.调用相关方法设置变化
    struct SettingsData {
        bool dm_ClipboardGetMoreInfo;
        bool dm_CloseToTray;
        bool dm_MinimizeToTray;
        int dm_themeMode;
        bool dm_darkmode;
        bool dm_hideNavbar;
        std::array<int, kCustomLinkCount> dm_link;
        int dm_port;
        wxString dm_token;
        std::array<wxString, kCustomLinkCount> dm_linkName;
        std::array<wxString, kCustomLinkCount> dm_linkContent;
        wxColour dm_DefaultThemeColor;
        wxColour dm_DarkModeThemeColor;
        bool dm_useCustomEditorColors;
        wxColour dm_stcBGcolor;
        wxColour dm_stcFGcolor;
        wxFont dm_stcFont;
        int dm_toolbarIconSize;
        int dm_treeIconSize;
        wxString dm_ClipboardBlackList;
        int dm_ImagePreviewMaxSize;
        int dm_RecentItemMaxValue;
        int dm_autoSaveDelayMs;
        int dm_revisionIntervalMinutes;
        int dm_revisionMaxCount;
        int dm_revisionRetentionDays;
        wxString dm_hotkey;

        bool operator==(const SettingsData& other) const {
            return dm_ClipboardGetMoreInfo == other.dm_ClipboardGetMoreInfo &&
                dm_CloseToTray == other.dm_CloseToTray &&
                dm_MinimizeToTray == other.dm_MinimizeToTray &&
                dm_themeMode == other.dm_themeMode &&
                dm_darkmode == other.dm_darkmode &&
                dm_hideNavbar == other.dm_hideNavbar &&
                dm_link == other.dm_link &&
                dm_port == other.dm_port &&
                dm_token == other.dm_token &&
                dm_linkName == other.dm_linkName &&
                dm_linkContent == other.dm_linkContent &&
                dm_DefaultThemeColor == other.dm_DefaultThemeColor &&
                dm_DarkModeThemeColor == other.dm_DarkModeThemeColor &&
                dm_useCustomEditorColors == other.dm_useCustomEditorColors &&
                dm_stcBGcolor == other.dm_stcBGcolor &&
                dm_stcFGcolor == other.dm_stcFGcolor &&
                dm_stcFont == other.dm_stcFont &&
                dm_toolbarIconSize == other.dm_toolbarIconSize &&
                dm_treeIconSize == other.dm_treeIconSize &&
                dm_ClipboardBlackList == other.dm_ClipboardBlackList &&
                dm_ImagePreviewMaxSize == other.dm_ImagePreviewMaxSize &&
                dm_RecentItemMaxValue == other.dm_RecentItemMaxValue &&
                dm_autoSaveDelayMs == other.dm_autoSaveDelayMs &&
                dm_revisionIntervalMinutes == other.dm_revisionIntervalMinutes &&
                dm_revisionMaxCount == other.dm_revisionMaxCount &&
                dm_revisionRetentionDays == other.dm_revisionRetentionDays &&
                dm_hotkey == other.dm_hotkey;
        }
        bool operator!=(const SettingsData& other) {
            return !(*this == other);
        }
    };
    SettingsData originData = {};
    SettingsData changedData = {};
private:
    void LoadConfig();
    void SaveConfig() const;
    void SetControlState();
    void GetControlState();
    void OnOK(wxCommandEvent& event);
    void OnHotkeyPressed(wxKeyEvent& event);
    bool ApplyNetworkSettings(bool openBrowser);
    void OnNetApply(wxCommandEvent& event);
    void OnCopyToken(wxCommandEvent& event);
    void OnGenerateToken(wxCommandEvent& event);
    void OnOpenSetupPage(wxCommandEvent& event);
    void OnEditorColorChanged(wxColourPickerEvent& event);
    // Validator variables

    unsigned int ImagePreviewMaxSize;
    unsigned int RecentItemMaxValue;

    struct LinkRowControls {
        wxTextCtrl* name = nullptr;
        wxChoice* type = nullptr;
        wxTextCtrl* content = nullptr;
    };

    // Class member variables
    wxButton* m_netApply;
    wxButton* m_copyTokenBtn = nullptr;
    wxButton* m_generateTokenBtn = nullptr;
    wxButton* m_openSetupPageBtn = nullptr;
    wxCheckBox* m_ClipboardGetMoreInfo;
    wxCheckBox* m_CloseToTray;
    wxCheckBox* m_MinimizeToTray;
    wxChoice* m_themeModeChoice;
    wxCheckBox* m_hideNavbar;
    std::array<LinkRowControls, kCustomLinkCount> m_linkControls;
    wxColourPickerCtrl* m_DefaultThemeColor;
    wxColourPickerCtrl* m_DarkModeThemeColor;
    wxCheckBox* m_useCustomEditorColors;
    wxColourPickerCtrl* m_stcBGcolor;
    wxColourPickerCtrl* m_stcFGcolor;
    wxFontPickerCtrl* m_stcFont;
    wxSlider* m_toolbarIconSize;
    wxSlider* m_treeIconSize;
    wxSpinCtrl* m_AutoSaveDelaySpin;
    wxSpinCtrl* m_RevisionIntervalSpin;
    wxSpinCtrl* m_RevisionMaxCountSpin;
    wxSpinCtrl* m_RevisionRetentionDaysSpin;
    wxSpinCtrl* m_portSpin;
    wxTextCtrl* m_ClipboardBlackList;
    wxTextCtrl* m_ImagePreviewMaxSize;
    wxTextCtrl* m_RecentItemMaxValue;
    wxTextCtrl* m_hotkey;
    wxTextCtrl* m_token;
    
    MainFrame* m_parent;
};
