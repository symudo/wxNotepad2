#include "pch.h"
#include "mainFrame.h"
#include "App.h"
#include "Win32ClipboardHelper.h"
#include "Win32HotkeyHelper.h"
#include "MyTreeCtrl.h"

#include <cwchar>

void MainFrame::OnClipboardUpdate() {
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage)return;
    if (!m_scintilla || m_scintilla->GetReadOnly())return;
    HWND activeHwnd = ::GetForegroundWindow();
    if (activeHwnd && activeHwnd == m_hMainFrame)return;

    wxString windowTitle;
    if (activeHwnd) {
        wchar_t wTitle[256];
        if (::GetWindowTextW(activeHwnd, wTitle, 256) > 0) {
            windowTitle = wxString(wTitle);
        }
    }
    wxString lowerTitle = windowTitle.Lower();

    if (m_ClipboardBlackList) {
        for (const wxString& rawWord : *m_ClipboardBlackList) {
            wxString bannedWord = rawWord;
            bannedWord.Trim(true).Trim(false);
            // 跳过空词条（如配置末尾多写分号），避免 Contains("") 恒为 true 导致剪贴板监听永久失效
            if (bannedWord.IsEmpty()) continue;
            if (lowerTitle.Contains(bannedWord.Lower())) {
                return;
            }
        }
    }

    wxString textContent;
    ReadClipboardUnicodeText(m_hMainFrame, textContent);
    if (textContent.IsEmpty())return;
    wxString CurrentClipboardInfo;

    if (m_ClipboardGetMoreInfo) {
        wxString currentTime = wxDateTime::Now().Format("%Y-%m-%d %H:%M:%S");
        CurrentClipboardInfo = "\r\n" + windowTitle + "\t\t" + currentTime + "\r\n" + textContent;
    } else {
        CurrentClipboardInfo = "\r\n" + textContent;
    }
    m_scintilla->AppendText(CurrentClipboardInfo);
}

bool MainFrame::MSWHandleMessage(WXLRESULT* result, WXUINT message, WXWPARAM wParam, WXLPARAM lParam) {
    // 跨进程唤醒消息处理
    if (message == WM_RESTORE_FRAME) {
        if (IsIconized()) {
            Iconize(false);
        }
        if (!IsShown()) {
            Show(true);
        }
        if (m_hMainFrame && !::IsWindowVisible(m_hMainFrame)) {
            ::ShowWindow(m_hMainFrame, SW_SHOW);
        }
        Raise();
        if (m_scintilla && m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage) {
            m_scintilla->SetFocus();
        }
        *result = 0;
        return true;
    }

    // 剪贴板监听消息 (如果 m_EnableClipboardToSTC 为真)
    if (message == WM_CLIPBOARDUPDATE && m_EnableClipboardToSTC) {
        OnClipboardUpdate();
        *result = 0;
        return true;
    }
    if (message == WM_HOTKEY) {
        int hotkeyId = (int)wParam;
        if (hotkeyId == HOTKEY_ID_GLOBAL_FUNC) {
            // 全局快捷键消息：隐藏、最小化或被其他窗口遮挡时优先唤出置前；已在前台可见时保存后隐藏/最小化
            const bool winVisible = m_hMainFrame ? (::IsWindowVisible(m_hMainFrame) != FALSE) : IsShown();
            if (IsIconized() || !IsShown() || !winVisible || ::GetForegroundWindow() != m_hMainFrame) {
                if (!IsShown()) Show(true);
                if (m_hMainFrame && !::IsWindowVisible(m_hMainFrame)) {
                    ::ShowWindow(m_hMainFrame, SW_SHOW);
                }
                if (IsIconized()) Iconize(false);
                Raise();
                if (m_hMainFrame) {
                    ::SetForegroundWindow(m_hMainFrame);
                }
                if (m_scintilla && m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage) {
                    m_scintilla->SetFocus();
                }
            } else {
                if (m_tree) {
                    m_tree->CommitPendingLabelEdit();
                }
                FlushAutoSave();
                if (m_minimizeToTray) {
                    Hide();
                } else {
                    Iconize(true);
                }
            }
            *result = 0;
            return true;
        }
    }

    if (message == WM_SETTINGCHANGE && lParam != 0) {
        const wchar_t* settingName = reinterpret_cast<const wchar_t*>(lParam);
        if (wcscmp(settingName, L"ImmersiveColorSet") == 0) {
            SyncSystemThemeIfNeeded();
        }
    }

    return wxFrame::MSWHandleMessage(result, message, wParam, lParam);
}

void MainFrame::RegisterGlobalHotkey() {
    wxFileConfig config{ wxEmptyString,wxEmptyString,GetMyAppInstance()->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };
    wxString hotkeyString;
    config.Read("MainWindow/GlobalHotkey", &hotkeyString, L"Ctrl+Shift+F1");
    if (hotkeyString.IsEmpty() || hotkeyString.CmpNoCase(L"None") == 0 || hotkeyString == L"无") {
        return;
    }

    wxAcceleratorEntry entry;
    bool parseSuccess = entry.FromString(hotkeyString);
    if (parseSuccess && entry.GetKeyCode() != 0) {
        // 解析成功，获取 wxWidgets 值
        int wxFlags = entry.GetFlags();
        int wxKey = entry.GetKeyCode();

        //转换为 WinAPI 值
        int winMods = ConvertWxFlagsToWinMods(wxFlags);
        int winVK = ConvertWxKeyToWinVK(wxKey);

        if (winVK != 0) {
            // 调用 Windows API 注册快捷键
            if (!::RegisterHotKey((HWND)GetHWND(), HOTKEY_ID_GLOBAL_FUNC, winMods, winVK)) {
                // 注册失败，弹窗提示
                wxMessageBox(
                    wxString::Format(L"全局快捷键 [%s] 注册失败！可能已被其他程序占用。", hotkeyString),
                    L"快捷键注册错误",
                    wxOK | wxICON_ERROR,
                    this
                );
            } else {
                wxLogDebug(L"全局快捷键注册成功: %s", hotkeyString);
            }
        } else {
            // 键码转换失败
            wxMessageBox(
                wxString::Format(L"快捷键 [%s] 中的主键无法识别或不支持。", hotkeyString),
                L"快捷键解析错误",
                wxOK | wxICON_WARNING,
                this
            );
        }
    } else {
        // 字符串解析失败或没有找到主键
        wxMessageBox(
            wxString::Format(L"配置文件中的快捷键字符串 [%s] 格式错误。", hotkeyString),
            L"快捷键解析错误",
            wxOK | wxICON_WARNING,
            this
        );
    }
}

void MainFrame::UnregisterGlobalHotKey() {
    ::UnregisterHotKey((HWND)GetHWND(), HOTKEY_ID_GLOBAL_FUNC);
}

void MainFrame::EnableClipboardListener(bool enable) {
    if (enable) {
        if (::AddClipboardFormatListener(GetHWND())) {
            m_EnableClipboardToSTC = true;
            SetStatusText(L"已开启剪贴板监听（复制文本将自动追加到当前笔记）", 0);
        } else {
            _wxLogError(L"无法开启剪贴板监听。");
        }
    } else {
        if (::RemoveClipboardFormatListener(GetHWND())) {
            m_EnableClipboardToSTC = false;
            SetStatusText(L"已关闭剪贴板监听", 0);
        } else {
            _wxLogError(L"无法关闭剪贴板监听。");
        }
    }
    if (wxToolBar* tb = GetToolBar()) {
        tb->ToggleTool(MENU_APPEND_CLIPBOARD, m_EnableClipboardToSTC);
    }
}

void MainFrame::SetClipboardBlackList() {
    auto App = GetMyAppInstance();
    wxFileConfig config{ wxEmptyString,wxEmptyString,App->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };
    wxString combinedString = wxEmptyString;
    config.Read("Scintilla/ClipboardBlackList", &combinedString);
    auto SEP = ';';
    delete m_ClipboardBlackList;
    if (!combinedString.IsEmpty()) {
        m_ClipboardBlackList = new wxArrayString(wxSplit(combinedString, SEP, '\0'));
    } else {
        m_ClipboardBlackList = new wxArrayString();
    }
}
