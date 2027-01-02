#include "pch.h"

#include "MySTC.h"
#include "WikiLinkPopup.h"
#include "FileUrlValidator.h"
#include "NoteLinkHelper.h"
#include "OperationFeedback.h"
#include "mainFrame.h"
#include "MyTreeCtrl.h"
#include "App.h"
#include "AppConfigHelper.h"
#include "WxStringHelper.h"
#include <wx/display.h>
#include <algorithm>
#include <type_traits>

void MySTC::InitHotLinks() {
    static_assert(std::extent_v<decltype(m_customLinks)> == kCustomLinkCount);
    auto App = GetMyAppInstance();
    wxFileConfig config{ wxEmptyString, wxEmptyString, App->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };
    wxString linkValue;
    for (size_t i = 0; i < kCustomLinkCount; ++i) {
        m_customLinks[i] = { 0 };
        if (!config.Read(wxString::Format("Scintilla/Link%d", static_cast<int>(i + 1)), &linkValue)) {
            continue;
        }
        const CustomLinkConfig parsed = ParseCustomLinkConfig(linkValue);
        if (parsed.id == 0) {
            continue;
        }
        m_customLinks[i].id = parsed.id;
        m_customLinks[i].name = parsed.name;
        m_customLinks[i].command = parsed.content;
    }
}

void MySTC::ShowImagePreview(int x, int y, const wxString& url) {
    const std::wstring urlWide = url.ToStdWstring();
    if (!FileUrlValidator::IsFileUrl(urlWide)) return;

    const auto& portableImagesFold = GetMyAppInstance()->GetPortableImageFold();
    const auto candidates = FileUrlValidator::ResolveLocalFileUrlCandidates(
        urlWide,
        portableImagesFold.ToStdWstring(),
        FileUrlValidator::ExtensionPolicy::ImagePreview);
    if (candidates.empty()) return;

    wxString finalPath;
    for (const auto& candidate : candidates) {
        wxString candidatePath(candidate);
        if (wxFileName::FileExists(candidatePath)) {
            finalPath = candidatePath;
            break;
        }
    }
    if (finalPath.IsEmpty()) return;

    if (!m_imagePreview) {
        m_imagePreview = new ImagePreviewPopup(this);
    }

    m_imagePreview->SetTarget(finalPath);
    _wxLogMessage(L"请求图片: %s", finalPath);
    m_imagePreview->RequestImage(finalPath);

    int screenX = x, screenY = y;
    ClientToScreen(&screenX, &screenY);
    m_imagePreview->SetPosition(wxPoint(screenX + 10, screenY + 10));
}

void MySTC::CustomLink(wxCommandEvent& event) {
    auto selected = GetSelectedText();
    int id = event.GetId() - MainFrame::MENU_CUSTOM_LINK_BASE;
    if (id < 0 || id >= static_cast<int>(kCustomLinkCount) || m_customLinks[id].id == 0) return;

    auto showCustomLinkError = [this](CustomLinkError err) {
        switch (err) {
        case CustomLinkError::EmptyTemplate:
            wxMessageBox(L"自定义链接模板不能为空。", L"安全提示", wxOK | wxICON_WARNING, this);
            break;
        case CustomLinkError::UnbalancedQuotes:
            wxMessageBox(L"自定义命令模板存在未闭合的引号，无法执行。", L"安全提示", wxOK | wxICON_WARNING, this);
            break;
        case CustomLinkError::EmptySelection:
            wxMessageBox(L"请先选中有效文本后再执行此自定义链接。", L"提示", wxOK | wxICON_INFORMATION, this);
            break;
        case CustomLinkError::ControlCharactersInSelection:
            wxMessageBox(L"选中文本包含换行符或控制字符，已阻止执行。", L"安全提示", wxOK | wxICON_WARNING, this);
            break;
        case CustomLinkError::ControlCharactersInUrl:
            wxMessageBox(L"生成的链接包含非法控制字符，已阻止打开。", L"安全提示", wxOK | wxICON_WARNING, this);
            break;
        case CustomLinkError::InvalidUrlScheme:
            wxMessageBox(L"仅允许打开 http:// 或 https:// 协议的链接。", L"安全提示", wxOK | wxICON_WARNING, this);
            break;
        case CustomLinkError::None:
        default:
            break;
        }
    };

    if (m_customLinks[id].id == 1) {
        wxString url;
        CustomLinkError err = CustomLinkError::None;
        if (!BuildCustomLinkUrlWx(m_customLinks[id].command, selected, url, err)) {
            showCustomLinkError(err);
            return;
        }
        wxLaunchDefaultBrowser(url);
    } else if (m_customLinks[id].id == 2) {
        std::vector<wxString> args;
        bool requiresConfirmation = false;
        CustomLinkError err = CustomLinkError::None;
        if (!BuildCustomCommandArgvWx(m_customLinks[id].command, selected, args, requiresConfirmation, err)) {
            showCustomLinkError(err);
            return;
        }
        if (requiresConfirmation) {
            int answer = wxMessageBox(
                wxString::Format(L"自定义命令将调用命令解释器 \"%s\"。\n请确认选中内容可信后再继续执行，是否继续？", args[0]),
                L"安全警告",
                wxYES_NO | wxNO_DEFAULT | wxICON_WARNING,
                this
            );
            if (answer != wxYES) {
                return;
            }
        }
        std::vector<std::wstring> wideArgs;
        wideArgs.reserve(args.size());
        for (const auto& arg : args) {
            wideArgs.push_back(arg.ToStdWstring());
        }
        std::vector<const wchar_t*> argv;
        argv.reserve(wideArgs.size() + 1);
        for (const auto& arg : wideArgs) {
            argv.push_back(arg.c_str());
        }
        argv.push_back(nullptr);
        wxExecute(argv.data());
    }
}

void MySTC::OnMouseMotion(wxMouseEvent& event) {
    event.Skip();
    wxPoint clientPt = event.GetPosition();
    int pos = PositionFromPoint(clientPt);
    bool ctrlPressed = event.ControlDown();
    // --- 1. 检查是否在有效的 URL 区域 ---
    if (IndicatorValueAt(INDIC_URL_HIGHLIGHT, pos) > 0) {
        if (pos >= GetTextLength()) {
            // 鼠标位置 pos 不在文件内容的末尾之后
            goto hide_preview;
        }
        int startPos = IndicatorStart(INDIC_URL_HIGHLIGHT, pos);
        // --- 2. 判断是否满足显示/切换条件 ---
        if (ctrlPressed) {
            if (m_lastHoverPos != startPos || (m_imagePreview && !m_imagePreview->IsShown())) {
                int endPos = IndicatorEnd(INDIC_URL_HIGHLIGHT, pos);
                wxString url = GetTextRange(startPos, endPos);

                m_lastHoverPos = startPos;
                ShowImagePreview(clientPt.x, clientPt.y, url);
                return;
            }
            return;
        } else {
            goto hide_preview;
        }
    }

    // --- 3. 隐藏预览的逻辑 ---
hide_preview:
    m_lastHoverPos = -1;
    if (m_imagePreview) {
        m_imagePreview->ClearTarget();
        if (m_imagePreview->IsShown()) {
            m_imagePreview->Hide();
        }
    }
}

void MySTC::OnMouseLeave(wxMouseEvent& event) {
    event.Skip();
    m_lastHoverPos = -1;

    if (m_imagePreview) {
        m_imagePreview->ClearTarget();
        if (m_imagePreview->IsShown()) {
            m_imagePreview->Hide();
        }
    }
}

void MySTC::OnKeyDown2(wxKeyEvent& event) {
    if (m_wikiLinkPopup && m_wikiLinkPopup->IsShown()) {
#ifdef __WXMSW__
        if (event.GetRawKeyCode() == VK_PROCESSKEY) {
            event.Skip();
            return;
        }
#endif
        int key = event.GetKeyCode();
        int mods = event.GetModifiers();
        if (mods == wxMOD_NONE) {
            if (key == WXK_DOWN) {
                m_wikiLinkPopup->MoveSelection(1);
                return;
            }
            if (key == WXK_UP) {
                m_wikiLinkPopup->MoveSelection(-1);
                return;
            }
            if (key == WXK_RETURN || key == WXK_NUMPAD_ENTER || key == WXK_TAB) {
                wxString chosen = m_wikiLinkPopup->GetSelectedTitle();
                HideWikiLinkPopup();
                if (!chosen.IsEmpty()) {
                    AcceptWikiLinkSelection(chosen);
                }
                return;
            }
            if (key == WXK_ESCAPE) {
                HideWikiLinkPopup();
                return;
            }
        }
    }

    if (event.GetKeyCode() != WXK_CONTROL) {
        event.Skip(); // 不是 Ctrl 键，继续处理
        return;
    }

    wxPoint screenPt = wxGetMousePosition();
    wxPoint clientPt = ScreenToClient(screenPt);
    int pos = PositionFromPoint(clientPt);
    int x = clientPt.x;
    int y = clientPt.y;

    if (IndicatorValueAt(INDIC_URL_HIGHLIGHT, pos) > 0) {
        //鼠标位置 pos 不在文件内容的末尾之后
        if (pos >= GetTextLength()) {
            event.Skip();
            return;
        }
        int startPos = IndicatorStart(INDIC_URL_HIGHLIGHT, pos);
        if (m_lastHoverPos != startPos || (m_imagePreview && !m_imagePreview->IsShown())) {
            // 窗口已显示，但 URL 位置已变更，更新预览
            int endPos = IndicatorEnd(INDIC_URL_HIGHLIGHT, pos);
            wxString url = GetTextRange(startPos, endPos);
            m_lastHoverPos = startPos;
            ShowImagePreview(clientPt.x, clientPt.y, url);
        }
        event.Skip();
        return;
    }
    // 如果按下 Ctrl 但不在 URL 上，或者不是图片 URL，则不做任何事
    event.Skip();
}

void MySTC::OnKeyUp(wxKeyEvent& event) {
    //ctrl键抬起强制隐藏预览窗口
    if (event.GetKeyCode() == WXK_CONTROL) {
        if (m_imagePreview) {
            m_imagePreview->ClearTarget();
            if (m_imagePreview->IsShown()) {
                m_imagePreview->Hide();
            }
        }
        m_lastHoverPos = -1;
        event.Skip();
        return;
    }
    event.Skip();
}

void MySTC::OnKillFocus(wxFocusEvent& event) {
    if (m_wikiLinkPopup && m_wikiLinkPopup->IsShown()) {
        wxPoint screenPt = wxGetMousePosition();
        if (!m_wikiLinkPopup->ContainsScreenPoint(screenPt)) {
            HideWikiLinkPopup();
        }
    }
    event.Skip();
}

void MySTC::HideWikiLinkPopup() {
    m_wikiLinkUpdatePending = false;
    if (m_wikiLinkPopup && m_wikiLinkPopup->IsShown()) {
        m_wikiLinkPopup->Hide();
    }
}

void MySTC::ScheduleWikiLinkPopupUpdate() {
    if (m_wikiLinkUpdatePending || !m_wikiLinkPopup || !m_wikiLinkPopup->IsShown()) {
        return;
    }
    m_wikiLinkUpdatePending = true;
    CallAfter([this]() {
        m_wikiLinkUpdatePending = false;
        if (!IsBeingDeleted() && m_wikiLinkPopup && m_wikiLinkPopup->IsShown()) {
            UpdateWikiLinkPopup(false);
        }
    });
}

bool MySTC::ApplyWikiLinkRenameInPlace(const wxString& oldTitle, const wxString& newTitle) {
    if (GetReadOnly() || oldTitle.IsEmpty() || newTitle.IsEmpty() || oldTitle == newTitle) {
        return false;
    }
    std::string oldTitleUtf8 = WxStringToUtf8StdString(oldTitle);
    std::string newTitleUtf8 = WxStringToUtf8StdString(newTitle);
    if (!NoteLinkHelper::IsSafeWikiLinkTitle(newTitleUtf8)) {
        return false;
    }

    wxString currentWx = GetValue();
    std::string currentUtf8 = WxStringToUtf8StdString(currentWx);
    auto rewritten = NoteLinkHelper::RewriteWikiLinksForRename(currentUtf8, oldTitleUtf8, newTitleUtf8);
    if (rewritten.replacementCount == 0 || rewritten.edits.empty()) {
        return false;
    }

    const bool wasModified = GetModify();
    const int savedPos = GetCurrentPos();
    const int savedAnchor = GetAnchor();
    const int savedFirstLine = GetFirstVisibleLine();

    std::vector<std::string> replacements;
    replacements.reserve(rewritten.edits.size());
    int64_t delta = 0;
    for (const auto& edit : rewritten.edits) {
        size_t newStart = static_cast<size_t>(static_cast<int64_t>(edit.byteStart) + delta);
        replacements.push_back(rewritten.content.substr(newStart, edit.newByteLen));
        delta += static_cast<int64_t>(edit.newByteLen) - static_cast<int64_t>(edit.oldByteLen);
    }

    HideWikiLinkPopup();
    if (!wasModified) {
        SetInitializingState(true);
    }
    BeginUndoAction();
    for (size_t idx = rewritten.edits.size(); idx > 0; --idx) {
        const auto& edit = rewritten.edits[idx - 1];
        const auto& replUtf8 = replacements[idx - 1];
        wxString replWx = wxString::FromUTF8(replUtf8.data(), replUtf8.size());
        SetTargetRange(static_cast<int>(edit.byteStart), static_cast<int>(edit.byteStart + edit.oldByteLen));
        ReplaceTarget(replWx);
    }
    EndUndoAction();

    if (!wasModified) {
        SetSavePoint();
        SetInitializingState(false);
    }

    int mappedPos = static_cast<int>(NoteLinkHelper::MapByteOffsetThroughEdits(
        static_cast<size_t>(std::max(0, savedPos)), rewritten.edits));
    int mappedAnchor = static_cast<int>(NoteLinkHelper::MapByteOffsetThroughEdits(
        static_cast<size_t>(std::max(0, savedAnchor)), rewritten.edits));
    SetSelection(mappedAnchor, mappedPos);
    SetFirstVisibleLine(savedFirstLine);
    UpdateNoteLinkIndicators();
    return true;
}

void MySTC::UpdateWikiLinkPopup(bool forceRefreshEntries) {
    if (GetReadOnly() || m_isInitializing || !m_mainFrame || !m_mainFrame->m_tree) {
        HideWikiLinkPopup();
        return;
    }

    int curPos = GetCurrentPos();
    int curLine = LineFromPosition(curPos);
    int lineStart = PositionFromLine(curLine);
    if (curPos < lineStart) {
        HideWikiLinkPopup();
        return;
    }

    wxString linePrefixWx = GetTextRange(lineStart, curPos);
    std::string linePrefixUtf8 = WxStringToUtf8StdString(linePrefixWx);
    auto trigger = NoteLinkHelper::FindWikiLinkAutocompleteQuery(linePrefixUtf8, linePrefixUtf8.size());
    if (!trigger.has_value()) {
        HideWikiLinkPopup();
        return;
    }

    if (!m_wikiLinkPopup) {
        m_wikiLinkPopup = new WikiLinkPopup(this, [this](const wxString& title) {
            AcceptWikiLinkSelection(title);
            SetFocus();
        });
    }

    if (forceRefreshEntries || !m_wikiLinkPopup->IsShown()) {
        auto entries = m_mainFrame->m_tree->CollectQuickSwitchEntries(50);
        m_wikiLinkPopup->SetEntries(std::move(entries));
    }

    if (!m_wikiLinkPopup->UpdateFilter(trigger->query)) {
        return;
    }

    wxPoint caretPt = PointFromPosition(curPos);
    int lineHeight = TextHeight(curLine);
    wxPoint screenPt = ClientToScreen(wxPoint(caretPt.x, caretPt.y + lineHeight + FromDIP(2)));

    wxSize popupSize = m_wikiLinkPopup->GetSize();
    int displayIdx = wxDisplay::GetFromWindow(this);
    wxRect displayRect = (displayIdx != wxNOT_FOUND)
        ? wxDisplay(displayIdx).GetClientArea()
        : wxGetClientDisplayRect();

    if (screenPt.y + popupSize.y > displayRect.GetBottom()) {
        wxPoint abovePt = ClientToScreen(wxPoint(caretPt.x, caretPt.y));
        screenPt.y = std::max(displayRect.GetTop(), abovePt.y - popupSize.y - FromDIP(2));
    }
    if (screenPt.x + popupSize.x > displayRect.GetRight()) {
        screenPt.x = std::max(displayRect.GetLeft(), displayRect.GetRight() - popupSize.x);
    }

    m_wikiLinkPopup->SetPosition(screenPt);
    if (!m_wikiLinkPopup->IsShown()) {
        m_wikiLinkPopup->Show();
    }
}

void MySTC::AcceptWikiLinkSelection(const wxString& noteTitle) {
    if (GetReadOnly() || noteTitle.IsEmpty()) {
        return;
    }

    int curPos = GetCurrentPos();
    int curLine = LineFromPosition(curPos);
    int lineStart = PositionFromLine(curLine);
    if (curPos < lineStart) {
        return;
    }

    wxString linePrefixWx = GetTextRange(lineStart, curPos);
    std::string linePrefixUtf8 = WxStringToUtf8StdString(linePrefixWx);
    auto trigger = NoteLinkHelper::FindWikiLinkAutocompleteQuery(linePrefixUtf8, linePrefixUtf8.size());
    if (!trigger.has_value()) {
        return;
    }

    int replaceStart = lineStart + static_cast<int>(trigger->openBracketOffset);
    int replaceEnd = curPos;
    // If closing "]]" already sits immediately after caret, consume it to avoid "[[Title]]]]"
    if (replaceEnd + 2 <= GetTextLength() &&
        GetCharAt(replaceEnd) == ']' && GetCharAt(replaceEnd + 1) == ']') {
        replaceEnd += 2;
    }

    wxString replacement = L"[[" + noteTitle + L"]]";
    std::string replUtf8 = WxStringToUtf8StdString(replacement);

    BeginUndoAction();
    SetTargetRange(replaceStart, replaceEnd);
    ReplaceTarget(replacement);
    GotoPos(replaceStart + static_cast<int>(replUtf8.size()));
    EndUndoAction();

    UpdateNoteLinkIndicators();
}

void MySTC::OnStcIndicatorReleased(wxStyledTextEvent& event) {
    int pos = event.GetPosition();
    wxMouseState mouseState = wxGetMouseState();
    //检查鼠标是否在 URL 指示器上，并且按下了 Ctrl 键
    if ((IndicatorValueAt(INDIC_URL_HIGHLIGHT, pos) > 0) && mouseState.ControlDown()) {
        int startPos = IndicatorStart(INDIC_URL_HIGHLIGHT, pos);
        int endPos = IndicatorEnd(INDIC_URL_HIGHLIGHT, pos);
        wxString url = GetTextRange(startPos, endPos);
        if (url.IsEmpty()) return;

        const std::wstring urlWide = url.ToStdWstring();
        if (FileUrlValidator::IsFileUrl(urlWide)) {
            const auto& portableImagesFold = GetMyAppInstance()->GetPortableImageFold();
            const auto candidates = FileUrlValidator::ResolveLocalFileUrlCandidates(
                urlWide,
                portableImagesFold.ToStdWstring(),
                FileUrlValidator::ExtensionPolicy::SafeOpen);

            wxString finalPath;
            for (const auto& candidate : candidates) {
                wxString candidatePath(candidate);
                if (wxFileName::FileExists(candidatePath)) {
                    finalPath = candidatePath;
                    break;
                }
            }

            if (!finalPath.IsEmpty()) {
                _wxLogMessage("打开本地文件: %s", finalPath);
                wxLaunchDefaultApplication(finalPath);
            } else {
                const auto reason = candidates.empty()
                    ? OperationFeedback::LinkFeedbackReason::FileBlocked
                    : OperationFeedback::LinkFeedbackReason::FileMissing;
                _wxLogMessage("已阻止或未找到本地文件链接: %s", url);
                if (m_mainFrame) {
                    m_mainFrame->SetStatusText(
                        wxString(OperationFeedback::FormatLinkFeedbackMessage(reason, urlWide)),
                        0);
                }
            }
            return;
        }

        if (FileUrlValidator::IsSafeWebUrl(urlWide)) {
            _wxLogMessage("URL clicked: %s", url);
            wxLaunchDefaultBrowser(url);
        } else {
            _wxLogMessage("已阻止不安全的链接协议: %s", url);
            if (m_mainFrame) {
                m_mainFrame->SetStatusText(
                    wxString(OperationFeedback::FormatLinkFeedbackMessage(
                        OperationFeedback::LinkFeedbackReason::UnsafeScheme, urlWide)),
                    0);
            }
        }
        return;
    }

    // 检查鼠标是否在内部笔记链接指示器上，并且按下了 Ctrl 键
    if ((IndicatorValueAt(INDIC_NOTELINK_HIGHLIGHT, pos) > 0) && mouseState.ControlDown()) {
        int startPos = IndicatorStart(INDIC_NOTELINK_HIGHLIGHT, pos);
        int endPos = IndicatorEnd(INDIC_NOTELINK_HIGHLIGHT, pos);
        wxString rawLink = GetTextRange(startPos, endPos);
        if (!rawLink.IsEmpty() && m_mainFrame) {
            m_mainFrame->NavigateToNoteLink(rawLink);
        }
    }
}
