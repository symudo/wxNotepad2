#include "pch.h"
#include "mainFrame.h"
#include "App.h"
#include "BacklinksPanel.h"
#include "FindReplaceBar.h"
#include "FontStylePanel.h"
#include "HelperCore.h"
#include "ThemeColours.h"
#include "Win32ThemeHelper.h"
#include "WxStringHelper.h"
#include "MyCardViewPanel.h"
#include "MyTreeCtrl.h"
#include "SVG_ICON.h"
#include "SettingDialog.h"
#include "ThemeHelper.h"
#include "resource.h"

#include <picojson/picojson.h>
#include <uxtheme.h>
#include <wx/webrequest.h>

void MainFrame::SyncSystemThemeIfNeeded() {
    if (m_exiting || IsBeingDeleted()) {
        return;
    }
    auto* app = GetMyAppInstance();
    if (!app) {
        return;
    }
    const bool sysDark = IsWindowsSystemDarkMode();
    if (ShouldSyncSystemTheme(app->GetThemeMode(), app->GetDarkMode(), sysDark)) {
        ApplyTheme(sysDark, false);
    }
}

void MainFrame::OnSysColorChange2(wxSysColourChangedEvent& event) {
    SyncSystemThemeIfNeeded();
    event.Skip();
}

void MainFrame::ApplyToolBarTheme(bool isDark) {
    wxToolBar* toolBar = GetToolBar();
    if (!toolBar) return;
    wxColour tbBg = isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgSecondary;
    toolBar->SetBackgroundColour(tbBg);

    HWND hwndTB = (HWND)toolBar->GetHWND();
    if (hwndTB) {
        ::SetWindowTheme(hwndTB, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
        ::SendMessageW(hwndTB, WM_THEMECHANGED, 0, 0);
    }

    if (m_labelNav) {
        m_labelNav->SetForegroundColour(isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary);
        m_labelNav->SetBackgroundColour(tbBg);
    }
    if (m_Choice) {
        HWND hwndChoice = (HWND)m_Choice->GetHWND();
        if (hwndChoice) {
            ::SetWindowTheme(hwndChoice, isDark ? L"DarkMode_CFD" : L"Explorer", NULL);
            ::SendMessageW(hwndChoice, WM_THEMECHANGED, 0, 0);
        }
        m_Choice->SetBackgroundColour(isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);
        m_Choice->SetForegroundColour(isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary);
        m_Choice->Refresh();
    }
    toolBar->Refresh();
}

void MainFrame::UpdateToolBarIcons() {
    wxToolBar* toolBar = GetToolBar();
    if (!toolBar) return;
    wxConfigBase* config = wxConfigBase::Get();
    auto ToolbariconSize = config->ReadLong("Toolbar/IconSize", 32);
    if (ToolbariconSize < 16 || ToolbariconSize > 256) ToolbariconSize = 32;
    auto Size_i = wxSize(ToolbariconSize, ToolbariconSize);
    const char* color = GetMyAppInstance()->GetThemeColor();
    char buff[4096];

    toolBar->SetToolNormalBitmap(MENU_TOGGLE_TREE, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_toggle_sidebar, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_NEW_NOTE, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_new_note, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_NEW_FOLDER, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_new_folder, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_EDIT_TAGS, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_tag, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_COPY_ALL, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_copy_all, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_REPLACE_PASTE, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_replace_paste, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_APPEND_CLIPBOARD, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_clipboard_watch, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(TOOLBAR_SET_STYLE, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_font_style, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_UNDO, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_undo, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_REDO, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_redo, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_PREV_VIEW, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_last_view, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_NEXT_VIEW, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_next_view, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_ALWAYS_TOP, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_pin, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_SEARCH_REPLACE, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_search, color, 73), Size_i));
    toolBar->SetToolNormalBitmap(MENU_FIND_SQL, wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_database_search, color, 73), Size_i));

    ApplyToolBarTheme(GetMyAppInstance()->GetDarkMode());
    toolBar->Realize();
    toolBar->Refresh();
}

void MainFrame::ApplyTheme(bool isDark, bool isStartup) {
    if (!isStartup) {
        GetMyAppInstance()->SetDarkMode(isDark);
    }

    // 1. 设置主窗口背景与标题栏 DWM 沉浸式暗色
    SetWindowDarkMode(m_hMainFrame, isDark);
    SetBackgroundColour(isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);

    // 2. 更新工具栏及下拉框（启动阶段图标刚在 CreateMyToolBar 光栅化过，无需重复渲染）
    if (isStartup) {
        ApplyToolBarTheme(isDark);
    } else {
        UpdateToolBarIcons();
    }

    // 3. 树形控件主题与图标刷新（构造期已完成则启动跳过）
    if (m_tree && !isStartup) {
        m_tree->ApplyTheme(isDark);
    }

    // 4. 编辑器容器与内嵌查找替换栏主题刷新（MySTC 构造期已完成则启动跳过）
    if (m_editorPage) {
        m_editorPage->SetBackgroundColour(isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);
        m_editorPage->Refresh();
    }
    if (m_findBar) {
        m_findBar->ApplyTheme(isDark);
    }
    if (m_backlinksPanel) {
        m_backlinksPanel->ApplyTheme(isDark);
    }
    if (m_trashBanner) {
        const wxColour bannerBg = isDark ? wxColour(0x3B, 0x33, 0x22) : wxColour(0xFF, 0xF4, 0xCE);
        const wxColour bannerFg = isDark ? wxColour(0xF5, 0xD0, 0x8A) : wxColour(0x5C, 0x3D, 0x00);
        const wxColour btnBg = isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgSecondary;
        const wxColour btnFg = isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary;

        m_trashBanner->SetBackgroundColour(bannerBg);
        m_trashBanner->SetForegroundColour(bannerFg);
        if (m_trashBannerLabel) {
            if (HWND labelHwnd = (HWND)m_trashBannerLabel->GetHWND()) {
                ::SetWindowTheme(labelHwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
            }
            m_trashBannerLabel->SetBackgroundColour(bannerBg);
            m_trashBannerLabel->SetForegroundColour(bannerFg);
        }
        if (m_trashRestoreBtn) {
            if (HWND btnHwnd = (HWND)m_trashRestoreBtn->GetHWND()) {
                ::SetWindowTheme(btnHwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
            }
            m_trashRestoreBtn->SetBackgroundColour(btnBg);
            m_trashRestoreBtn->SetForegroundColour(btnFg);
        }
        m_trashBanner->Refresh();
    }
    if (m_scintilla && !isStartup) {
        m_scintilla->ApplyTheme(isDark);
    }

    // 5. 卡片视图刷新（启动时不空载光栅化卡片图标）
    if (m_cardViewPanel) {
        m_cardViewPanel->ApplyTheme(isDark, !isStartup);
    }

    // 6. 容器层（m_simplebook、m_splitter）
    if (m_simplebook) {
        m_simplebook->SetBackgroundColour(isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);
        m_simplebook->Refresh();
    }
    if (m_splitter) {
        m_splitter->SetBackgroundColour(isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgSecondary);
        m_splitter->Refresh();
    }

    // 7. 状态栏
    if (m_statusBar) {
        m_statusBar->SetBackgroundColour(isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgSecondary);
        m_statusBar->SetForegroundColour(isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary);
        m_statusBar->Refresh();
    }

    if (m_stylePopup) {
        m_stylePopup->ApplyTheme(isDark);
    }

    // 8. 顶层窗口刷新（启动期尚处于隐藏状态，由 ShowPreRendered 统一绘制首帧）
    if (!isStartup) {
        if (m_hMainFrame) {
            ::SendMessageW(m_hMainFrame, WM_THEMECHANGED, 0, 0);
            ::SetWindowPos(m_hMainFrame, NULL, 0, 0, 0, 0,
                           SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            ::RedrawWindow(m_hMainFrame, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME | RDW_UPDATENOW);
        }
        Refresh();
        Update();
    }
}

void MainFrame::OnGlobalSettings(wxCommandEvent& event) {
    SettingDialog settingsDialog(this);
    UnregisterGlobalHotKey();
    int modalRes = settingsDialog.ShowModal();
    if (m_exiting || IsBeingDeleted()) {
        return;
    }
    if (modalRes == wxID_OK) {
        if (settingsDialog.originData == settingsDialog.changedData) {
            RegisterGlobalHotkey();
            return;
        }
        //调用相应的应用设置方法
        m_closeToTray = settingsDialog.changedData.dm_CloseToTray;
        m_minimizeToTray = settingsDialog.changedData.dm_MinimizeToTray;
        m_ClipboardGetMoreInfo = settingsDialog.changedData.dm_ClipboardGetMoreInfo;
        m_recentMaxCount = settingsDialog.changedData.dm_RecentItemMaxValue;
        m_autoSaveDelayMs = settingsDialog.changedData.dm_autoSaveDelayMs;
        m_revisionConfig.snapshotIntervalMinutes = settingsDialog.changedData.dm_revisionIntervalMinutes;
        m_revisionConfig.maxRevisionsPerNote = settingsDialog.changedData.dm_revisionMaxCount;
        m_revisionConfig.retentionDays = settingsDialog.changedData.dm_revisionRetentionDays;
        if (m_autoSaveDelayMs <= 0) {
            m_autoSaveTimer.Stop();
        } else if (m_autoSaveTimer.IsRunning()) {
            m_autoSaveTimer.Start(m_autoSaveDelayMs, wxTIMER_ONE_SHOT);
        }
        SetClipboardBlackList();

        m_scintilla->InitHotLinks();

        const ThemeSettingsSnapshot beforeTheme{
            settingsDialog.originData.dm_themeMode,
            settingsDialog.originData.dm_darkmode,
            settingsDialog.originData.dm_DefaultThemeColor.GetAsString(wxC2S_HTML_SYNTAX).ToStdString(),
            settingsDialog.originData.dm_DarkModeThemeColor.GetAsString(wxC2S_HTML_SYNTAX).ToStdString(),
            settingsDialog.originData.dm_toolbarIconSize,
            settingsDialog.originData.dm_treeIconSize,
            settingsDialog.originData.dm_hideNavbar
        };
        const ThemeSettingsSnapshot afterTheme{
            settingsDialog.changedData.dm_themeMode,
            settingsDialog.changedData.dm_darkmode,
            settingsDialog.changedData.dm_DefaultThemeColor.GetAsString(wxC2S_HTML_SYNTAX).ToStdString(),
            settingsDialog.changedData.dm_DarkModeThemeColor.GetAsString(wxC2S_HTML_SYNTAX).ToStdString(),
            settingsDialog.changedData.dm_toolbarIconSize,
            settingsDialog.changedData.dm_treeIconSize,
            settingsDialog.changedData.dm_hideNavbar
        };
        const ThemeSettingsDiff themeDiff = ClassifyThemeAndRestartChanges(beforeTheme, afterTheme);

        if (themeDiff.liveThemeChanged) {
            auto* app = GetMyAppInstance();
            const ThemeMode newMode = NormalizeThemeMode(settingsDialog.changedData.dm_themeMode);
            app->SetThemeMode(newMode);
            const bool targetDark = ResolveEffectiveDarkMode(newMode, IsWindowsSystemDarkMode());
            ApplyTheme(targetDark, false);
        }

        if (!themeDiff.liveThemeChanged &&
            (settingsDialog.originData.dm_useCustomEditorColors != settingsDialog.changedData.dm_useCustomEditorColors ||
             settingsDialog.originData.dm_stcBGcolor != settingsDialog.changedData.dm_stcBGcolor ||
             settingsDialog.originData.dm_stcFGcolor != settingsDialog.changedData.dm_stcFGcolor)) {
            m_scintilla->ApplyTheme(GetMyAppInstance()->GetDarkMode());
        }

        if (settingsDialog.originData.dm_stcFont != settingsDialog.changedData.dm_stcFont) {
            m_scintilla->ChangeEditorFont(settingsDialog.changedData.dm_stcFont);
        };

        m_scintilla->SetPreviewPicLength(settingsDialog.changedData.dm_ImagePreviewMaxSize);

        if (m_enableNetServer &&
            (settingsDialog.originData.dm_port != settingsDialog.changedData.dm_port ||
             settingsDialog.originData.dm_token != settingsDialog.changedData.dm_token)) {
            if (!RestartServer(settingsDialog.originData.dm_port, settingsDialog.originData.dm_token)) {
                auto app = GetMyAppInstance();
                app->SetPort(settingsDialog.originData.dm_port);
                app->SetToken(settingsDialog.originData.dm_token);
                wxFileConfig config{ wxEmptyString, wxEmptyString, app->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };
                config.Write("Network/Port", settingsDialog.originData.dm_port);
                config.Write("Network/APIToken", settingsDialog.originData.dm_token);
                config.Flush();
            }
        }

        if (themeDiff.needsRestart) {
            if (wxMessageBox(L"部分设置（如图标尺寸或工具栏大纲跳转栏）需要重启软件后生效。\n是否立即重启？",
                             L"设置已更新", wxYES_NO | wxICON_QUESTION, this) == wxYES) {
                OnRestart();
                return;
            }
        }
    }
    RegisterGlobalHotkey();
}

void MainFrame::OnCheckUpdate(wxCommandEvent& event) {
    if (m_updateRequest.IsOk() && m_updateRequest.GetState() == wxWebRequest::State_Active) {
        return;
    }
    auto menuBar = GetMenuBar();
    if (menuBar) {
        menuBar->Enable(MENU_CHECK_UPDATE, false);
    }
    SetStatusText(L"正在检查更新...");
    wxString url = "https://api.github.com/repos/symudo/wxNotepad2/releases/latest";
    m_updateRequest = wxWebSession::GetDefault().CreateRequest(this, url);
    if (!m_updateRequest.IsOk()) {
        wxMessageBox(L"无法初始化网络请求，请检查网络连接。", L"错误", wxOK | wxICON_ERROR, this);
        if (menuBar) menuBar->Enable(MENU_CHECK_UPDATE, true);
        SetStatusText(L"就绪");
        return;
    }

    m_updateRequest.SetHeader("User-Agent", "wxNotepad2");
    m_updateRequest.SetHeader("Accept", "application/vnd.github+json");
    m_updateRequest.Start();
}

void MainFrame::OnCheckUpdateResponse(wxWebRequestEvent& evt) {
    if (m_exiting || IsBeingDeleted()) return;
    auto menuBar = GetMenuBar();
    if (evt.GetState() == wxWebRequest::State_Completed) {
        wxScopedCharBuffer utf8 = evt.GetResponse().AsString().ToUTF8();
        std::string json_str(utf8.data() ? utf8.data() : "", utf8.length());
        picojson::value v;
        std::string err = picojson::parse(v, json_str);

        if (err.empty() && v.is<picojson::object>() &&
            v.contains("tag_name") && v.get("tag_name").is<std::string>()) {
            wxString latestVersion = wxString::FromUTF8(v.get("tag_name").get<std::string>());
            wxString currentVersion = wxString::Format(L"%d.%d.%d", MAJOR_VERSION, MINOR_VERSION, RELEASE_NUMBER);

            if (CompareSemVer(latestVersion, currentVersion) > 0) {
                if (wxMessageBox(L"发现新版本: " + latestVersion + L"\n当前版本: v" + currentVersion + L"\n是否打开下载页面？",
                    L"更新提示", wxYES_NO | wxICON_INFORMATION, this) == wxYES) {
                    wxLaunchDefaultBrowser("https://github.com/symudo/wxNotepad2/releases");
                }
            } else {
                wxMessageBox(L"当前已是最新版本 (v" + currentVersion + L")。", L"检查更新", wxOK | wxICON_INFORMATION, this);
            }
        } else {
            wxMessageBox(L"解析服务器返回的数据失败。", L"错误", wxOK | wxICON_WARNING, this);
        }
    } else if (evt.GetState() == wxWebRequest::State_Failed) {
        wxMessageBox(L"无法连接到 GitHub 服务器：\n" + evt.GetErrorDescription(),
            L"错误", wxOK | wxICON_ERROR, this);
    } else if (evt.GetState() == wxWebRequest::State_Unauthorized) {
        wxMessageBox(L"检查更新请求需要网络认证，无法完成检查。", L"错误", wxOK | wxICON_ERROR, this);
    }

    if (evt.GetState() == wxWebRequest::State_Completed ||
        evt.GetState() == wxWebRequest::State_Failed ||
        evt.GetState() == wxWebRequest::State_Cancelled ||
        evt.GetState() == wxWebRequest::State_Unauthorized) {
        m_updateRequest = wxWebRequest();
        if (menuBar) menuBar->Enable(MENU_CHECK_UPDATE, true);
        SetStatusText(L"就绪");
    }
}
