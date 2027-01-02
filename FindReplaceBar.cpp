#include "pch.h"
#include "FindReplaceBar.h"
#include "CardViewHelpers.h"
#include "ThemeColours.h"
#include "WxStringHelper.h"
#include "MySTC.h"
#include "ReplaceAllFastPath.h"
#include "ThemeHelper.h"

#include <algorithm>
#include <string_view>
#include <uxtheme.h>

FindReplaceBar::FindReplaceBar(wxWindow* parent, MySTC* stc)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_SIMPLE), m_stc(stc) {
    wxBoxSizer* rootSizer = new wxBoxSizer(wxVERTICAL);

    // 第一行：查找输入框 + 上/下导航 + 关闭
    wxBoxSizer* findRow = new wxBoxSizer(wxHORIZONTAL);
    m_findLabel = new wxStaticText(this, wxID_ANY, L"查找:");
    m_findCtrl = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(80), -1), wxTE_PROCESS_ENTER);
    m_prevBtn = new wxButton(this, wxID_ANY, L"上一个", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_prevBtn->SetToolTip(L"上一个匹配 (Shift+F3)");
    m_nextBtn = new wxButton(this, wxID_ANY, L"下一个", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_nextBtn->SetToolTip(L"下一个匹配 (F3)");
    m_closeBtn = new wxButton(this, wxID_ANY, L"✕", wxDefaultPosition, wxSize(FromDIP(26), -1), wxBU_EXACTFIT);
    m_closeBtn->SetToolTip(L"关闭查找栏 (Esc)");

    findRow->Add(m_findLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    findRow->Add(m_findCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    findRow->Add(m_prevBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    findRow->Add(m_nextBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    findRow->Add(m_closeBtn, 0, wxALIGN_CENTER_VERTICAL);

    // 第二行：替换输入框 + 替换 / 全部替换
    wxBoxSizer* replaceRow = new wxBoxSizer(wxHORIZONTAL);
    m_replaceLabel = new wxStaticText(this, wxID_ANY, L"替换:");
    m_replaceCtrl = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(80), -1), wxTE_PROCESS_ENTER);
    m_replaceBtn = new wxButton(this, wxID_ANY, L"替换", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_replaceAllBtn = new wxButton(this, wxID_ANY, L"全部替换", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);

    replaceRow->Add(m_replaceLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    replaceRow->Add(m_replaceCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    replaceRow->Add(m_replaceBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    replaceRow->Add(m_replaceAllBtn, 0, wxALIGN_CENTER_VERTICAL);

    // 第三行：匹配选项 + 匹配计数/状态
    wxBoxSizer* optionRow = new wxBoxSizer(wxHORIZONTAL);
    m_caseCheck = new wxCheckBox(this, wxID_ANY, L"区分大小写");
    m_wholeCheck = new wxCheckBox(this, wxID_ANY, L"全词");
    m_statusLabel = new wxStaticText(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(100), -1), wxALIGN_RIGHT | wxST_NO_AUTORESIZE);

    optionRow->Add(m_caseCheck, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    optionRow->Add(m_wholeCheck, 0, wxALIGN_CENTER_VERTICAL);
    optionRow->AddStretchSpacer(1);
    optionRow->Add(m_statusLabel, 0, wxALIGN_CENTER_VERTICAL);

    rootSizer->Add(findRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));
    rootSizer->Add(replaceRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));
    rootSizer->Add(optionRow, 0, wxEXPAND | wxALL, FromDIP(5));
    SetSizer(rootSizer);

    // 事件绑定
    m_findDebounceTimer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { OnFindTextChanged(); });
    m_findCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { ScheduleFind(); });
    m_prevBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { FindNext(false); });
    m_nextBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { FindNext(true); });
    m_caseCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        m_findDebounceTimer.Stop();
        UpdateMatchCount();
    });
    m_wholeCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        m_findDebounceTimer.Stop();
        UpdateMatchCount();
    });
    m_replaceBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ReplaceCurrent(); });
    m_replaceAllBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ReplaceAll(); });
    m_closeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { CloseBar(); });

    Bind(wxEVT_CHAR_HOOK, &FindReplaceBar::OnCharHook, this);
    SyncReadOnlyState();
}

FindReplaceBar::~FindReplaceBar() {
    m_findDebounceTimer.Stop();
}

void FindReplaceBar::InvalidateCache() {
    m_findDebounceTimer.Stop();
    m_matchCache.Invalidate();
}

void FindReplaceBar::SyncReadOnlyState() {
    const bool isReadOnly = m_stc && m_stc->GetReadOnly();
    const bool canReplace = !isReadOnly;
    auto applyReadOnlyControl = [canReplace, isReadOnly](wxWindow* ctrl) {
        if (!ctrl) return;
        ctrl->Enable(canReplace);
        if (isReadOnly) {
            ctrl->SetToolTip(L"当前笔记为只读模式，无法替换");
        } else {
            ctrl->UnsetToolTip();
        }
    };
    applyReadOnlyControl(m_replaceCtrl);
    applyReadOnlyControl(m_replaceBtn);
    applyReadOnlyControl(m_replaceAllBtn);
    if (m_replaceLabel) {
        if (isReadOnly) {
            m_replaceLabel->SetToolTip(L"当前笔记为只读模式，无法替换");
        } else {
            m_replaceLabel->UnsetToolTip();
        }
    }
    if (isReadOnly && IsShown() && m_replaceCtrl && wxWindow::FindFocus() == m_replaceCtrl && m_findCtrl) {
        m_findCtrl->SetFocus();
    }
}

void FindReplaceBar::OnDocumentChanged() {
    InvalidateCache();
    SyncReadOnlyState();
    if (!m_statusLabel) return;
    if (IsShown() && m_findCtrl && !m_findCtrl->GetValue().IsEmpty()) {
        UpdateMatchCount();
    } else {
        m_statusLabel->SetLabel(wxEmptyString);
    }
}

void FindReplaceBar::Open(const wxString& initialText) {
    m_findDebounceTimer.Stop();
    if (!IsShown()) {
        Show();
        if (GetParent()) {
            GetParent()->Layout();
        }
    }
    if (!initialText.IsEmpty() && initialText.Find('\n') == wxNOT_FOUND && initialText.Find('\r') == wxNOT_FOUND) {
        m_findCtrl->ChangeValue(initialText);
    }
    SyncReadOnlyState();
    m_findCtrl->SetFocus();
    m_findCtrl->SelectAll();
    UpdateMatchCount();
}

void FindReplaceBar::OpenAndJumpToFirstMatch(const wxString& initialText) {
    m_findDebounceTimer.Stop();
    m_matchCache.Invalidate();
    if (!IsShown()) {
        Show();
        if (GetParent()) {
            GetParent()->Layout();
        }
    }
    // FTS5 搜索不区分大小写且支持子串/分词命中，重置查找标志避免继承陈旧的区分大小写或全词匹配设置
    if (m_caseCheck) {
        m_caseCheck->SetValue(false);
    }
    if (m_wholeCheck) {
        m_wholeCheck->SetValue(false);
    }

    wxString query = initialText;
    query.Trim(true).Trim(false);
    int nlPos = query.Find('\n');
    if (nlPos != wxNOT_FOUND) {
        query = query.Left(nlPos);
    }
    int crPos = query.Find('\r');
    if (crPos != wxNOT_FOUND) {
        query = query.Left(crPos);
    }

    if (!query.IsEmpty()) {
        m_findCtrl->ChangeValue(query);
    }

    if (m_stc && !query.IsEmpty()) {
        const int docLen = m_stc->GetLength();
        constexpr int flags = 0;
        int foundEnd = -1;
        int foundPos = m_stc->FindText(0, docLen, query, flags, &foundEnd);

        // 多词 FTS5 搜索若整串未连续出现，则回退定位到文档中最早命中的分词
        if (foundPos == -1) {
            const auto tokens = CardViewHelpers::ExtractSearchJumpTokens(WxStringToUtf8StdString(query));
            if (tokens.size() > 1) {
                int earliestPos = -1;
                int earliestEnd = -1;
                for (const auto& tok : tokens) {
                    wxString tokWx = wxString::FromUTF8(tok.data(), tok.size());
                    int tokEnd = -1;
                    int pos = m_stc->FindText(0, docLen, tokWx, flags, &tokEnd);
                    if (pos != -1 && (earliestPos == -1 || pos < earliestPos)) {
                        earliestPos = pos;
                        earliestEnd = tokEnd;
                    }
                }
                if (earliestPos != -1) {
                    foundPos = earliestPos;
                    foundEnd = earliestEnd;
                }
            }
        }

        if (foundPos != -1 && foundEnd > foundPos) {
            const int matchLine = m_stc->LineFromPosition(foundPos);
            m_stc->EnsureVisible(matchLine);
            m_stc->ScrollToLine(std::max(0, matchLine - 3));
            m_stc->SetSelection(foundPos, foundEnd);
            m_stc->EnsureCaretVisible();
        }
    }

    m_findCtrl->SetFocus();
    m_findCtrl->SelectAll();
    UpdateMatchCount();
}

void FindReplaceBar::CloseBar() {
    m_findDebounceTimer.Stop();
    if (IsShown()) {
        Hide();
        if (GetParent()) {
            GetParent()->Layout();
        }
        if (m_stc) {
            m_stc->SetFocus();
        }
    }
}

void FindReplaceBar::ApplyTheme(bool isDark) {
    wxColour barBg = isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgSecondary;
    wxColour inputBg = isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
    wxColour fg = isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary;
    wxColour subFg = isDark ? ThemeColours::DarkTextSecondary : ThemeColours::LightTextSecondary;

    SetBackgroundColour(barBg);
    SetForegroundColour(fg);

    auto styleCtrl = [&](wxWindow* w, const wxColour& bg, const wxColour& textFg) {
        if (!w) return;
        HWND hwnd = (HWND)w->GetHWND();
        if (hwnd) {
            ::SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
        }
        w->SetBackgroundColour(bg);
        w->SetForegroundColour(textFg);
    };

    styleCtrl(m_findLabel, barBg, fg);
    styleCtrl(m_replaceLabel, barBg, fg);
    styleCtrl(m_statusLabel, barBg, subFg);
    auto styleCheck = [&](wxCheckBox* chk) {
        if (!chk) return;
        HWND hwnd = (HWND)chk->GetHWND();
        if (hwnd) {
            ::SetWindowTheme(hwnd, isDark ? L"" : L"Explorer", isDark ? L"" : NULL);
        }
        chk->SetBackgroundColour(barBg);
        chk->SetForegroundColour(fg);
    };
    styleCheck(m_caseCheck);
    styleCheck(m_wholeCheck);
    styleCtrl(m_findCtrl, inputBg, fg);
    styleCtrl(m_replaceCtrl, inputBg, fg);
    styleCtrl(m_prevBtn, barBg, fg);
    styleCtrl(m_nextBtn, barBg, fg);
    styleCtrl(m_replaceBtn, barBg, fg);
    styleCtrl(m_replaceAllBtn, barBg, fg);
    styleCtrl(m_closeBtn, barBg, fg);

    Refresh();
}

void FindReplaceBar::FindNext(bool forward) {
    const bool hadPendingDebounce = m_findDebounceTimer.IsRunning();
    m_findDebounceTimer.Stop();
    if (!m_stc) return;
    wxString findText = m_findCtrl->GetValue();
    if (findText.IsEmpty()) {
        m_matchCache.Invalidate();
        m_statusLabel->SetLabel(wxEmptyString);
        return;
    }
    const int flags = GetSearchFlags();
    if (!EnsureMatchCache(findText, flags)) return;
    const long docLen = m_stc->GetLength();
    const long startPos = forward
        ? (hadPendingDebounce ? m_stc->GetSelectionStart() : m_stc->GetSelectionEnd())
        : m_stc->GetSelectionStart();
    const long foundPos = m_matchCache.FindNextOffset(
        startPos,
        forward,
        docLen,
        [this](long minPos, long maxPos, const wxString& text, int searchFlags) {
            return m_stc->FindText(minPos, maxPos, text, searchFlags);
        });

    if (foundPos != -1) {
        m_stc->SetSelection(foundPos, foundPos + m_matchCache.queryByteLen);
        m_stc->EnsureCaretVisible();
    }
    UpdateMatchCount();
}

int FindReplaceBar::GetSearchFlags() const {
    int flags = 0;
    if (m_caseCheck && m_caseCheck->GetValue()) flags |= wxSTC_FIND_MATCHCASE;
    if (m_wholeCheck && m_wholeCheck->GetValue()) flags |= wxSTC_FIND_WHOLEWORD;
    return flags;
}

void FindReplaceBar::OnCharHook(wxKeyEvent& event) {
    int key = event.GetKeyCode();
    if (key == WXK_ESCAPE) {
        CloseBar();
        return;
    }
    if (key == WXK_F3 && IsShown()) {
        const int mods = event.GetModifiers();
        if (mods == wxMOD_NONE || mods == wxMOD_SHIFT) {
            FindNext(mods != wxMOD_SHIFT);
            return;
        }
    }
    if (key == WXK_RETURN || key == WXK_NUMPAD_ENTER) {
        wxWindow* focused = wxWindow::FindFocus();
        if (focused == m_findCtrl) {
            FindNext(!event.ShiftDown());
            return;
        }
        if (focused == m_replaceCtrl) {
            ReplaceCurrent();
            return;
        }
    }
    event.Skip();
}

void FindReplaceBar::ScheduleFind() {
    if (!m_stc) return;
    wxString findText = m_findCtrl->GetValue();
    if (findText.IsEmpty()) {
        m_findDebounceTimer.Stop();
        m_matchCache.Invalidate();
        m_statusLabel->SetLabel(wxEmptyString);
        return;
    }
    m_findDebounceTimer.Start(kFindDebounceMs, wxTIMER_ONE_SHOT);
}

bool FindReplaceBar::EnsureMatchCache(const wxString& findText, int flags) {
    if (!m_stc) return false;
    return m_matchCache.EnsureValid(
        findText,
        flags,
        m_stc->GetDocumentRevision(),
        m_stc->GetLength(),
        [this](long minPos, long maxPos, const wxString& text, int searchFlags) {
            return m_stc->FindText(minPos, maxPos, text, searchFlags);
        });
}

void FindReplaceBar::OnFindTextChanged() {
    m_findDebounceTimer.Stop();
    if (!m_stc) return;
    wxString findText = m_findCtrl->GetValue();
    if (findText.IsEmpty()) {
        m_matchCache.Invalidate();
        m_statusLabel->SetLabel(wxEmptyString);
        return;
    }
    const int flags = GetSearchFlags();
    if (!EnsureMatchCache(findText, flags)) {
        m_statusLabel->SetLabel(wxEmptyString);
        return;
    }
    const long docLen = m_stc->GetLength();
    const long startPos = m_stc->GetSelectionStart();
    const long foundPos = m_matchCache.FindNextOffset(
        startPos,
        true,
        docLen,
        [this](long minPos, long maxPos, const wxString& text, int searchFlags) {
            return m_stc->FindText(minPos, maxPos, text, searchFlags);
        });
    if (foundPos != -1) {
        m_stc->SetSelection(foundPos, foundPos + m_matchCache.queryByteLen);
        m_stc->EnsureCaretVisible();
    }
    UpdateMatchCount();
}

void FindReplaceBar::UpdateMatchCount() {
    if (!m_stc) return;
    wxString findText = m_findCtrl->GetValue();
    if (findText.IsEmpty()) {
        m_matchCache.Invalidate();
        m_statusLabel->SetLabel(wxEmptyString);
        return;
    }
    const int flags = GetSearchFlags();
    if (!EnsureMatchCache(findText, flags)) {
        m_statusLabel->SetLabel(wxEmptyString);
        return;
    }
    const long selStart = m_stc->GetSelectionStart();
    const long selEnd = m_stc->GetSelectionEnd();
    m_statusLabel->SetLabel(m_matchCache.FormatStatusLabel(selStart, selEnd));
}

void FindReplaceBar::ReplaceCurrent() {
    m_findDebounceTimer.Stop();
    if (!m_stc) return;
    if (m_stc->GetReadOnly()) {
        m_statusLabel->SetLabel(L"只读模式");
        return;
    }
    wxString findText = m_findCtrl->GetValue();
    if (findText.IsEmpty()) return;
    wxString replaceText = m_replaceCtrl->GetValue();
    bool caseSensitive = m_caseCheck && m_caseCheck->GetValue();

    // 根据区分大小写状态准确比对当前选区（修复忽略大小写时无法替换的 Bug）
    wxString selected = m_stc->GetSelectedText();
    if (selected.IsSameAs(findText, caseSensitive)) {
        m_stc->ReplaceSelection(replaceText);
        InvalidateCache();
    }
    FindNext(true);
}

void FindReplaceBar::ReplaceAll() {
    m_findDebounceTimer.Stop();
    if (!m_stc) return;
    if (m_stc->GetReadOnly()) {
        m_statusLabel->SetLabel(L"只读模式");
        return;
    }
    wxString findText = m_findCtrl->GetValue();
    if (findText.IsEmpty()) return;
    wxString replaceText = m_replaceCtrl->GetValue();

    const wxScopedCharBuffer findUtf8Buf = findText.ToUTF8();
    const wxScopedCharBuffer replaceUtf8Buf = replaceText.ToUTF8();
    const long findByteLen = static_cast<long>(findUtf8Buf.length());
    const long replaceByteLen = static_cast<long>(replaceUtf8Buf.length());
    if (findByteLen <= 0) return;

    const std::string_view findUtf8(findUtf8Buf.data(), static_cast<size_t>(findByteLen));
    const std::string_view replaceUtf8(
        replaceUtf8Buf.data() ? replaceUtf8Buf.data() : "",
        static_cast<size_t>(replaceByteLen));

    const int flags = GetSearchFlags();
    const ReplaceAllFastPath::ExecutionResult fastRes = ReplaceAllFastPath::TryExecute(
        m_stc,
        m_stc->HasCustomStyle(),
        findUtf8,
        replaceUtf8,
        flags,
        [this]() { return MySTC::ScopedBatchEdit(m_stc); });

    int replaceCount = fastRes.replaceCount;
    if (!fastRes.usedFastPath) {
        MySTC::ScopedBatchEdit batchGuard(m_stc);
        long currentPos = 0;
        long endPos = m_stc->GetLength();

        while (currentPos < endPos) {
            long foundPos = m_stc->FindText(currentPos, endPos, findText, flags);
            if (foundPos == -1) break;

            m_stc->SetTargetStart(foundPos);
            m_stc->SetTargetEnd(foundPos + findByteLen);
            m_stc->ReplaceTarget(replaceText);

            // 严格使用 UTF-8 字节长度推进游标，彻底杜绝中文替换死循环
            currentPos = foundPos + replaceByteLen;
            endPos = m_stc->GetLength();
            ++replaceCount;
        }
    }

    InvalidateCache();
    m_statusLabel->SetLabel(wxString::Format(L"已替换 %d 处", replaceCount));
}
