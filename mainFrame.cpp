#include "pch.h"
#include <wx/webrequest.h>
#include "mainFrame.h"
#include "App.h"
#include "events.h"
#include "MyCardViewPanel.h"
#include "CardMenuActionHelper.h"
#include "CardViewHelpers.h"
#include "MyTreeCtrl.h"
#include "Dialogs.h"
#include "Tray.h"
#include "SettingDialog.h"
#include "Helper.h"
#include "StyleCodec.h"
#include "SVG_ICON.h"
#include <picojson/picojson.h>
#include "MongooseServer.h"
#include "WebClipperQuery.h"
#include "FindMatchCache.h"
#include "NoteLinkDb.h"
#include "QuickSwitchMatcher.h"
#include "ReplaceAllFastPath.h"
#include "HttpActionContract.h"
#include "HttpAppendGuard.h"
#include "SqliteGuard.h"
#include "SqliteTransactionGuard.h"
#include "ThemeHelper.h"
#include "resource.h"
#include <wx/vlbox.h>
#include <cwchar>
#include <functional>

class BacklinksListBox : public wxVListBox {
public:
    BacklinksListBox(wxWindow* parent, const std::vector<NoteLinkDb::BacklinkItem>* items)
        : wxVListBox(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
          m_items(items) {
        m_titleFont = GetFont().Bold();
        m_metaFont = GetFont();
        int lineH = std::max(GetCharHeight(), FromDIP(16));
        m_rowHeight = std::max(FromDIP(42), lineH * 2 + FromDIP(10));
    }

    void ApplyTheme(bool isDark) {
        m_isDark = isDark;
        SetBackgroundColour(m_isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);
        SetForegroundColour(m_isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary);
        HWND hwnd = (HWND)GetHWND();
        if (hwnd) {
            ::SetWindowTheme(hwnd, m_isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
            ::SendMessageW(hwnd, WM_THEMECHANGED, 0, 0);
        }
        Refresh();
    }

protected:
    wxCoord OnMeasureItem(size_t) const override {
        return m_rowHeight;
    }

    void OnDrawBackground(wxDC& dc, const wxRect& rect, size_t n) const override {
        wxColour bg;
        if (IsSelected(n)) {
            bg = m_isDark ? ThemeColours::DarkSelection : ThemeColours::LightSelection;
        } else {
            bg = m_isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
        }
        dc.SetBrush(wxBrush(bg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(rect);

        wxColour sep = m_isDark ? wxColour(0x2D, 0x2D, 0x30) : wxColour(0xEC, 0xEC, 0xEC);
        dc.SetPen(wxPen(sep, 1));
        dc.DrawLine(rect.GetLeft(), rect.GetBottom(), rect.GetRight(), rect.GetBottom());
    }

    void OnDrawItem(wxDC& dc, const wxRect& rect, size_t n) const override {
        if (!m_items || n >= m_items->size()) {
            return;
        }
        const auto& item = (*m_items)[n];
        wxDCClipper clipper(dc, rect);

        const int padX = FromDIP(10);
        const int padY = FromDIP(4);
        const int availW = std::max(0, rect.width - padX * 2);
        const bool selected = IsSelected(n);

        wxColour titleFg = (selected && m_isDark)
            ? *wxWHITE
            : (m_isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary);
        wxColour subFg = (selected && m_isDark)
            ? wxColour(0xC8, 0xDC, 0xF0)
            : (m_isDark ? ThemeColours::DarkTextSecondary : ThemeColours::LightTextSecondary);

        wxString titleWx = wxString::FromUTF8(item.sourceTitle.data(), item.sourceTitle.size());
        wxString crumbWx = wxString::FromUTF8(item.breadcrumb.data(), item.breadcrumb.size());
        wxString snippetWx = wxString::FromUTF8(item.snippet.data(), item.snippet.size());

        dc.SetFont(m_titleFont);
        dc.SetTextForeground(titleFg);
        int titleH = dc.GetCharHeight();

        int x = rect.x + padX;
        int y1 = rect.y + padY;
        wxSize titleSize = dc.GetTextExtent(titleWx);
        int maxTitleW = crumbWx.IsEmpty() ? availW : std::min(availW, std::max(FromDIP(120), availW * 2 / 3));
        wxString drawnTitle = wxControl::Ellipsize(titleWx, dc, wxELLIPSIZE_END, maxTitleW);
        dc.DrawText(drawnTitle, x, y1);

        if (!crumbWx.IsEmpty()) {
            int usedW = std::min(titleSize.x, maxTitleW) + FromDIP(8);
            int remW = availW - usedW;
            if (remW > FromDIP(40)) {
                dc.SetFont(m_metaFont);
                dc.SetTextForeground(subFg);
                wxString crumbDisplay = L"— " + crumbWx;
                wxString drawnCrumb = wxControl::Ellipsize(crumbDisplay, dc, wxELLIPSIZE_START, remW);
                dc.DrawText(drawnCrumb, x + usedW, y1 + std::max(0, (titleH - dc.GetCharHeight()) / 2));
            }
        }

        if (!snippetWx.IsEmpty()) {
            dc.SetFont(m_metaFont);
            dc.SetTextForeground(subFg);
            wxString drawnSnippet = wxControl::Ellipsize(snippetWx, dc, wxELLIPSIZE_END, availW);
            dc.DrawText(drawnSnippet, x, y1 + titleH + FromDIP(2));
        }
    }

private:
    const std::vector<NoteLinkDb::BacklinkItem>* m_items = nullptr;
    wxFont m_titleFont;
    wxFont m_metaFont;
    int m_rowHeight = 42;
    bool m_isDark = false;
};

class BacklinksPanel : public wxPanel {
public:
    BacklinksPanel(wxWindow* parent, std::function<void(int)> onSelectNote)
        : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_SIMPLE),
          m_onSelectNote(std::move(onSelectNote)) {
        wxBoxSizer* rootSizer = new wxBoxSizer(wxVERTICAL);

        m_headerPanel = new wxPanel(this, wxID_ANY);
        wxBoxSizer* headerSizer = new wxBoxSizer(wxHORIZONTAL);
        m_toggleBtn = new wxButton(
            m_headerPanel,
            wxID_ANY,
            L"▾ 反向链接 (0)",
            wxDefaultPosition,
            wxDefaultSize,
            wxBU_LEFT | wxBORDER_NONE);
        m_toggleBtn->SetFont(m_toggleBtn->GetFont().Bold());
        headerSizer->Add(m_toggleBtn, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(4));
        m_headerPanel->SetSizer(headerSizer);

        m_bodyPanel = new wxPanel(this, wxID_ANY);
        wxBoxSizer* bodySizer = new wxBoxSizer(wxVERTICAL);

        m_listBox = new BacklinksListBox(m_bodyPanel, &m_items);
        m_listBox->SetMinSize(wxSize(-1, FromDIP(128)));
        m_emptyLabel = new wxStaticText(m_bodyPanel, wxID_ANY, L"暂无指向当前笔记的反向链接");

        bodySizer->Add(m_listBox, 1, wxEXPAND);
        bodySizer->Add(m_emptyLabel, 0, wxALL, FromDIP(8));
        m_bodyPanel->SetSizer(bodySizer);

        rootSizer->Add(m_headerPanel, 0, wxEXPAND);
        rootSizer->Add(m_bodyPanel, 1, wxEXPAND);
        SetSizer(rootSizer);

        m_toggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            SetExpanded(!m_expanded);
        });
        m_listBox->Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent&) {
            OpenSelectedBacklink();
        });
        m_listBox->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& evt) {
            int key = evt.GetKeyCode();
            if ((key == WXK_RETURN || key == WXK_NUMPAD_ENTER) && evt.GetModifiers() == wxMOD_NONE) {
                OpenSelectedBacklink();
                return;
            }
            evt.Skip();
        });

        UpdateBodyVisibility();
    }

    void SetBacklinks(std::vector<NoteLinkDb::BacklinkItem> items) {
        m_items = std::move(items);
        if (m_listBox) {
            m_listBox->SetItemCount(m_items.size());
            m_listBox->SetSelection(wxNOT_FOUND);
            m_listBox->Refresh();
        }
        UpdateHeaderLabel();
        UpdateBodyVisibility();
    }

    void ClearBacklinks() {
        SetBacklinks({});
    }

    void SetExpanded(bool expanded) {
        m_expanded = expanded;
        UpdateHeaderLabel();
        UpdateBodyVisibility();
    }

    bool IsExpanded() const {
        return m_expanded;
    }

    void ApplyTheme(bool isDark) {
        wxColour headerBg = isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgSecondary;
        wxColour bodyBg = isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
        wxColour fg = isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary;
        wxColour subFg = isDark ? ThemeColours::DarkTextSecondary : ThemeColours::LightTextSecondary;

        SetBackgroundColour(headerBg);
        if (m_headerPanel) {
            m_headerPanel->SetBackgroundColour(headerBg);
        }
        if (m_toggleBtn) {
            m_toggleBtn->SetBackgroundColour(headerBg);
            m_toggleBtn->SetForegroundColour(fg);
            HWND hwndBtn = (HWND)m_toggleBtn->GetHWND();
            if (hwndBtn) {
                ::SetWindowTheme(hwndBtn, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
            }
        }
        if (m_bodyPanel) {
            m_bodyPanel->SetBackgroundColour(bodyBg);
        }
        if (m_emptyLabel) {
            m_emptyLabel->SetBackgroundColour(bodyBg);
            m_emptyLabel->SetForegroundColour(subFg);
        }
        if (m_listBox) {
            m_listBox->ApplyTheme(isDark);
        }
        Refresh();
    }

private:
    void UpdateHeaderLabel() {
        if (!m_toggleBtn) return;
        wxString arrow = m_expanded ? L"▾" : L"▸";
        m_toggleBtn->SetLabel(wxString::Format(L"%s 反向链接 (%zu)", arrow, m_items.size()));
    }

    void UpdateBodyVisibility() {
        if (!m_bodyPanel || !m_listBox || !m_emptyLabel) return;
        if (!m_expanded) {
            m_bodyPanel->Hide();
        } else {
            m_bodyPanel->Show();
            bool hasItems = !m_items.empty();
            m_listBox->Show(hasItems);
            m_emptyLabel->Show(!hasItems);
            m_bodyPanel->Layout();
        }
        Layout();
        if (GetParent()) {
            GetParent()->Layout();
        }
    }

    void OpenSelectedBacklink() {
        if (!m_listBox || !m_onSelectNote) return;
        int sel = m_listBox->GetSelection();
        if (sel == wxNOT_FOUND || sel < 0 || static_cast<size_t>(sel) >= m_items.size()) {
            return;
        }
        int targetPathId = m_items[static_cast<size_t>(sel)].sourcePathId;
        if (targetPathId > 0) {
            m_onSelectNote(targetPathId);
        }
    }

    std::function<void(int)> m_onSelectNote;
    std::vector<NoteLinkDb::BacklinkItem> m_items;
    wxPanel* m_headerPanel = nullptr;
    wxButton* m_toggleBtn = nullptr;
    wxPanel* m_bodyPanel = nullptr;
    BacklinksListBox* m_listBox = nullptr;
    wxStaticText* m_emptyLabel = nullptr;
    bool m_expanded = true;
};

class FindReplaceBar : public wxPanel {
public:
    FindReplaceBar(wxWindow* parent, MySTC* stc)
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

    ~FindReplaceBar() override {
        m_findDebounceTimer.Stop();
    }

    void InvalidateCache() {
        m_findDebounceTimer.Stop();
        m_matchCache.Invalidate();
    }

    void SyncReadOnlyState() {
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

    void OnDocumentChanged() {
        InvalidateCache();
        SyncReadOnlyState();
        if (!m_statusLabel) return;
        if (IsShown() && m_findCtrl && !m_findCtrl->GetValue().IsEmpty()) {
            UpdateMatchCount();
        } else {
            m_statusLabel->SetLabel(wxEmptyString);
        }
    }

    void Open(const wxString& initialText) {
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

    void OpenAndJumpToFirstMatch(const wxString& initialText) {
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

    void CloseBar() {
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

    void ApplyTheme(bool isDark) {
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

    void FindNext(bool forward) {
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

private:
    int GetSearchFlags() const {
        int flags = 0;
        if (m_caseCheck && m_caseCheck->GetValue()) flags |= wxSTC_FIND_MATCHCASE;
        if (m_wholeCheck && m_wholeCheck->GetValue()) flags |= wxSTC_FIND_WHOLEWORD;
        return flags;
    }

    void OnCharHook(wxKeyEvent& event) {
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

    void ScheduleFind() {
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

    bool EnsureMatchCache(const wxString& findText, int flags) {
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

    void OnFindTextChanged() {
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

    void UpdateMatchCount() {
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

    void ReplaceCurrent() {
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

    void ReplaceAll() {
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

    static constexpr int kFindDebounceMs = 180;
    MySTC* m_stc = nullptr;
    wxTimer m_findDebounceTimer;
    FindMatchCache m_matchCache;
    wxStaticText* m_findLabel = nullptr;
    wxStaticText* m_replaceLabel = nullptr;
    wxStaticText* m_statusLabel = nullptr;
    wxTextCtrl* m_findCtrl = nullptr;
    wxTextCtrl* m_replaceCtrl = nullptr;
    wxButton* m_prevBtn = nullptr;
    wxButton* m_nextBtn = nullptr;
    wxButton* m_replaceBtn = nullptr;
    wxButton* m_replaceAllBtn = nullptr;
    wxButton* m_closeBtn = nullptr;
    wxCheckBox* m_caseCheck = nullptr;
    wxCheckBox* m_wholeCheck = nullptr;
};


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

void MainFrame::CreatMenuBar() {
    // 文件菜单
    wxMenu* fileMenu = new wxMenu;
    fileMenu->Append(MENU_NEW_FOLDER, L"新建文件夹(&F)\tCtrl-Shift-N");
    fileMenu->Append(MENU_NEW_NOTE, L"新建笔记(&N)\tCtrl-N");
    fileMenu->Append(MENU_NEW_NOTE_FROM_CLIPBOARD, L"从剪贴板新建笔记(&C)\tCtrl-Alt-N", L"将剪贴板中的文本直接存为新笔记");
    fileMenu->Append(MENU_SAVE_NOTE, L"保存(&S)\tCtrl-S");
    fileMenu->AppendSeparator();
    fileMenu->Append(MENU_RENAME_ITEM, L"重命名(&R)\tF2");
    // fileMenu->Append(MENU_PROPERTIES, L"属性\tAlt-Enter");
    fileMenu->AppendSeparator();
    fileMenu->Append(MENU_MOVE_TO_RECYCLE_BIN, L"移动到回收站(&D)");
    fileMenu->Append(MENU_RESTORE_FROM_TRASH, L"从回收站还原(&U)", L"将回收站中的选中项还原到根目录");
    fileMenu->Append(MENU_EXPORT_ITEM, L"导出(&E)...", L"导出当前文件夹或笔记");
    fileMenu->Append(MENU_IMPORT_FOLDER, L"导入文件夹(&I)...");
    fileMenu->Append(MENU_IMPORT_NOTE, L"导入笔记(&M)...");
    fileMenu->AppendSeparator();
    fileMenu->Append(ID_Restart, L"重启(&T)");
    fileMenu->Append(ID_Quit, L"退出(&X)\tAlt-F4");

    // 编辑菜单
    wxMenu* editMenu = new wxMenu;
    editMenu->Append(MENU_UNDO, L"撤销(&U)\tCtrl-Z");
    editMenu->Append(MENU_REDO, L"恢复(&R)\tCtrl-Y");
    editMenu->Append(MENU_RESTORE, L"还原初始内容(&A)", L"还原当前笔记的初始内容");
    editMenu->Append(MENU_NOTE_HISTORY, L"历史版本(&H)...", L"查看、预览并恢复当前笔记的历史版本");
    editMenu->AppendSeparator();
    editMenu->Append(MENU_SELECTALL, L"全选(&S)\tCtrl-A");
    editMenu->Append(MENU_CUT, L"剪切(&T)\tCtrl-X");
    editMenu->Append(MENU_COPY, L"复制(&C)\tCtrl-C");
    editMenu->Append(MENU_PASTE, L"粘贴(&P)\tCtrl-V");
    editMenu->Append(MENU_COPY_ALL, L"复制全文(&W)\tCtrl-Shift-C", L"一键复制当前笔记的全部内容");
    editMenu->Append(MENU_REPLACE_PASTE, L"覆盖粘贴(&O)\tCtrl-Shift-V", L"清空当前笔记并替换为剪贴板内容");
    editMenu->Append(MENU_COPY_AS_TXT, L"复制为 TXT 文件(&K)\tCtrl-Shift-T", L"将当前笔记生成为临时 .txt 文件并复制到剪贴板");
    editMenu->Append(MENU_COPY_AS_MD, L"复制为 MD 文件(&M)\tCtrl-Shift-M", L"将当前笔记生成为临时 .md 文件并复制到剪贴板");
    editMenu->Append(MENU_COPY_WIKILINK, L"复制双链 ([[标题]])", L"复制当前笔记的 [[标题]] 双链到剪贴板");
    editMenu->Append(MENU_COPY_NOTE_URI, L"复制笔记链接 (note://ID)", L"复制当前笔记的 note://ID 链接到剪贴板");
    editMenu->AppendSeparator();
    wxMenu* encodingMenu = new wxMenu;
    // --- Unicode 系列 ---
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_UTF8, L"UTF-8");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_UTF16LE, L"UTF-16 LE");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_UTF16BE, L"UTF-16 BE");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_UTF32LE, L"UTF-32 LE");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_UTF32BE, L"UTF-32 BE");

    // --- 中日韩 (CJK) 系列 ---
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP936, L"GBK / Windows-936");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP950, L"Big5 / Windows-950");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP932, L"Shift-JIS / Windows-932");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_EUC_JP, L"EUC-JP");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP949, L"EUC-KR / Windows-949");

    // --- Windows (CP) 系列 ---
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1250, L"Windows-1250 (Central European)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1251, L"Windows-1251 (Cyrillic)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1252, L"Windows-1252 (Western)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1253, L"Windows-1253 (Greek)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1254, L"Windows-1254 (Turkish)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1255, L"Windows-1255 (Hebrew)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1256, L"Windows-1256 (Arabic)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1257, L"Windows-1257 (Baltic)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1258, L"Windows-1258 (Vietnamese)");

    // --- ISO-8859 系列 ---
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_1, L"ISO-8859-1 (Latin-1)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_2, L"ISO-8859-2 (Latin-2)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_5, L"ISO-8859-5 (Cyrillic)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_7, L"ISO-8859-7 (Greek)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_9, L"ISO-8859-9 (Turkish)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_11, L"ISO-8859-11 (Thai)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_15, L"ISO-8859-15 (Latin-9)");

    // --- 其他常用 ---
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP437, L"IBM-CP437 (OEM United States)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP850, L"IBM-CP850 (OEM Multilingual Latin-1)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_KOI8, L"KOI8-R (Russian)");

    wxMenuItem* encodingMenuItem = new wxMenuItem(editMenu, MENU_CHANGE_ENCODING, L"修复编码(&A)", L"如果导入文本乱码，并且原始编码已知", wxITEM_NORMAL, encodingMenu);
    editMenu->Append(encodingMenuItem);

    editMenu->AppendSeparator();
    editMenu->Append(MENU_APPEND_CLIPBOARD, L"监听剪贴板(&L)", L"剪贴板内容将被自动追加到当前笔记中", wxITEM_CHECK)->Check(m_EnableClipboardToSTC);
    editMenu->Append(MENU_SEARCH_REPLACE, L"查找和替换...(&F)\tCtrl-F");
    editMenu->Append(MENU_FIND_SQL, L"查找所有...(&E)\tCtrl-Shift-F", L"在所有笔记中查找");
    editMenu->AppendSeparator();
    wxMenu* lineMenu = new wxMenu;
    lineMenu->Append(MENU_LINE_UP, L"上移当前行(&M)\tCtrl-Shift-Up");
    lineMenu->Append(MENU_LINE_DOWN, L"下移当前行(&O)\tCtrl-Shift-Down");
    lineMenu->AppendSeparator();
    lineMenu->Append(MENU_REMOVE_EMPTYLINE, L"删除空行(&D)");
    lineMenu->Append(MENU_COLLAPSE_EMPTYLINE, L"合并连续空行(&K)");
    lineMenu->Append(MENU_TRIM_LINES, L"去除每行首尾空白(&T)");
    lineMenu->Append(MENU_JOIN_LINES, L"合并为单行(&J)");
    lineMenu->AppendSeparator();
    lineMenu->Append(MENU_LINE_DUPLICATE, L"复制当前行(&C)\tCtrl-D");
    lineMenu->Append(MENU_LINE_DELETE, L"删除当前行(&E)\tCtrl-L");
    wxMenuItem* lineMneuItem = new wxMenuItem(editMenu, MENU_LINE, L"行操作(&I)", "", wxITEM_NORMAL, lineMenu);
    editMenu->Append(lineMneuItem);
    // 插入子菜单
    wxMenu* insertMenu = new wxMenu;
    insertMenu->Append(MENU_INSERT_DATE_TIME1, L"日期和时间(短格式)(&D)", L"如：20/5/04 0:14");
    insertMenu->Append(MENU_INSERT_DATE_TIME2, L"日期和时间(长格式)(&A)\tCtrl-F5", L"如：2020-5-04 0:14");
    insertMenu->Append(MENU_INSERT_DATE_TIME3, L"日期和时间(中文日期)(&T)\tCtrl-Shift-F5", L"如：2020年5月04日 0:14");
    insertMenu->AppendSeparator();
    insertMenu->Append(wxID_ANY, L"插入序号", L"在列编辑模式下插入序号")->Enable(false);
    insertMenu->Append(MENU_INSERT_SERIALS, L"1.2.3.");
    insertMenu->Append(MENU_INSERT_SERIALS_1, L"一.二.三.");
    insertMenu->Append(MENU_INSERT_SERIALS_2, L"①②③");
    insertMenu->Append(MENU_INSERT_SERIALS_3, L"I.II.III.");
    insertMenu->Append(MENU_INSERT_SERIALS_4, L"a.b.c.");
    //insertMenu->Append(MENU_INSERT_SYMBOL, L"符号");

    wxMenuItem* insertMenuItem = new wxMenuItem(editMenu, MENU_INSERT, L"插入(&N)", "", wxITEM_NORMAL, insertMenu);
    editMenu->AppendSeparator();
    editMenu->Append(MENU_EDIT_TAGS, L"编辑标签(&D)...", L"查看和编辑标签");
    editMenu->Append(insertMenuItem);
    editMenu->AppendSeparator();

    wxMenu* styleMenu = new wxMenu;
    styleMenu->Append(MENU_SET_STYLE_DEFAULT, L"清除格式(&C)\tCtrl-`", L"恢复默认格式");
    styleMenu->Append(MENU_SET_STYLE_TITLE, L"标题(&T)\tCtrl-1", L"");
    styleMenu->Append(MENU_SET_STYLE_LEVEL1, L"大纲级别一(&O)\tCtrl-2", L"");
    styleMenu->Append(MENU_SET_STYLE_LEVEL2, L"大纲级别二(&U)\tCtrl-3", L"");
    styleMenu->Append(MENU_SET_STYLE_BOLD, L"粗体(&B)\tCtrl-4", L"");
    styleMenu->Append(MENU_SET_STYLE_ITALICGREY, L"不醒目标记(&N)\tCtrl-5", L"灰色斜体");
    styleMenu->Append(MENU_SET_STYLE_RED, L"红色(&R)\tCtrl-6", L"");
    styleMenu->Append(MENU_SET_STYLE_BLUE, L"蓝色(&L)\tCtrl-7", L"");
    styleMenu->Append(MENU_SET_STYLE_YELLOW_BG, L"黄色背景(&Y)\tCtrl-8", L"");
    styleMenu->Append(MENU_SET_STYLE_PINK_BG, L"洋红色背景(&P)\tCtrl-9", L"");
    styleMenu->Append(MENU_SET_STYLE_LIGHTBLUE_BG, L"浅蓝色背景(&S)\tCtrl-0", L"");
    wxMenuItem* styleMenuItem = new wxMenuItem(editMenu, MENU_SET_STYLE, L"样式(&Y)", "", wxITEM_NORMAL, styleMenu);
    editMenu->Append(styleMenuItem);
    // 导航菜单
    wxMenu* navMenu = new wxMenu;
    navMenu->Append(MENU_TOGGLE_TREE, L"显示目录树(&B)\tCtrl-B", L"折叠或展开左侧目录树面板", wxITEM_CHECK)->Check(m_treeVisible);
    navMenu->Append(MENU_PREV_VIEW, L"上一视图(&L)\tAlt-Left");
    navMenu->Append(MENU_NEXT_VIEW, L"下一视图(&X)\tAlt-Right");
    navMenu->Append(MENU_EXPAND_ALL, L"展开所有(&E)\tCtrl-Shift-E");
    navMenu->Append(MENU_COLLAPSE_ALL, L"折叠所有(&C)\tCtrl-Alt-C");
    navMenu->AppendSeparator();
    navMenu->Append(MENU_FUZZY_QUICK_SWITCH, L"快速跳转笔记(&O)\tCtrl-O", L"模糊搜索并快速跳转到任意笔记");

    // 快速切换功能
    wxMenu* quickSwitchMenu = new wxMenu;
    wxMenu* deleteHotkeyMenu = new wxMenu;
    wxMenu* assignHotkeyMenu = new wxMenu;
    for (int i = 0; i < 9; ++i) {
        quickSwitchMenu->Append(MENU_QUICK_SWITCH_BASE + i, wxString::Format(L"快速切换 %d\tAlt-%d", i + 1, i + 1));
        deleteHotkeyMenu->Append(MENU_DELETE_HOTKEY_BASE + i, wxString::Format(L"删除热键 %d", i + 1));
        assignHotkeyMenu->Append(MENU_ASSIGN_HOTKEY_BASE + i, wxString::Format(L" %d", i + 1));
        // 直接按 Alt+1..9 快捷键触发时可能未经过 OnUpdateQuickSwitchMenu，必须显式校验节点有效性
        Bind(wxEVT_MENU, [this, i](wxCommandEvent&) {
            int targetId = this->m_quickSwitchMenuIds[i];
            if (targetId <= 0 || !this->m_tree) return;
            auto it = this->m_tree->m_idToItem.find(targetId);
            if (it != this->m_tree->m_idToItem.end() && it->second.IsOk()) {
                this->m_tree->SelectItem(it->second);
            }
            }, MENU_QUICK_SWITCH_BASE + i);
        Bind(wxEVT_MENU, [this, i](wxCommandEvent&) {
            wxTreeItemId selectedItem = this->m_tree->GetSelection();
            if (selectedItem.IsOk()) {
                MyTreeItemData* data = static_cast<MyTreeItemData*>(this->m_tree->GetItemData(selectedItem));
                if (data && data->GetID() > 0) {
                    this->m_quickSwitchMenuIds[i] = data->GetID();
                }
            }
            }, MENU_ASSIGN_HOTKEY_BASE + i);
        Bind(wxEVT_MENU, [this, i](wxCommandEvent&) {this->m_quickSwitchMenuIds[i] = 0; }, MENU_DELETE_HOTKEY_BASE + i);
    }
    wxMenuItem* quckSwitchItem = new wxMenuItem(navMenu, MENU_QUICK_SWITCH, L"快速切换(&F)", L"快速切换到已分配热键的节点", wxITEM_NORMAL, quickSwitchMenu);
    wxMenuItem* assignHotkeyItem = new wxMenuItem(navMenu, MENU_ASSIGN_HOTKEY, L"分配热键(&A)", L"为当前所选节点分配一个热键", wxITEM_NORMAL, assignHotkeyMenu);
    wxMenuItem* deleteHotkeyItem = new wxMenuItem(navMenu, MENU_DELETE_HOTKEY, L"删除热键(&D)", L"删除已设置的热键", wxITEM_NORMAL, deleteHotkeyMenu);
    navMenu->Append(quckSwitchItem);
    navMenu->Append(assignHotkeyItem);
    navMenu->Append(deleteHotkeyItem);
    navMenu->AppendSeparator();
    navMenu->Append(MENU_SHOW_TAGS, L"显示标签(&N)", "", wxITEM_CHECK)->Check(m_showTags);
    navMenu->Append(MENU_SHOW_RECENT, L"显示最近(&R)", "", wxITEM_CHECK)->Check(m_showRecent);
    navMenu->AppendSeparator();
    navMenu->Append(MENU_EMPTY_RECYCLE_BIN, L"清空回收站(&M)");

    // 选项菜单
    wxMenu* toolsMenu = new wxMenu;
    toolsMenu->Append(MENU_AUTO_LINEBREAK, L"自动换行(&A)", "", wxITEM_CHECK)->Check(m_autoLineBreak);
    toolsMenu->Append(MENU_SHOW_MATCHES_INDICATOR, L"高亮选中匹配(&H)", L"在编辑器中高亮与选中匹配的文本，禁用此功能可以提高性能", wxITEM_CHECK)->Check(m_showMatchesIndicator);
    wxMenu* symbolMenu = new wxMenu;
    symbolMenu->Append(MENU_SHOW_WHITESPACE, L"显示空格和制表符(&S)", "", wxITEM_CHECK)->Check(false);
    symbolMenu->Append(MENU_SHOW_EOL, L"显示换行符(&H)", "", wxITEM_CHECK)->Check(false);
    wxMenuItem* symbolMenuItem = new wxMenuItem(toolsMenu, MENU_SHOW_SYMBOL, L"显示符号(&S)", "", wxITEM_NORMAL, symbolMenu);
    toolsMenu->Append(symbolMenuItem);

    toolsMenu->AppendSeparator();
    toolsMenu->Append(MENU_ALWAYS_TOP, L"切换总在最前(&P)", "", wxITEM_CHECK)->Check(m_PinToTop);
    toolsMenu->Append(MENU_NET_SERVER, L"启用网络功能(&N)", L"启用网络监听", wxITEM_CHECK)->Check(m_enableNetServer);
    toolsMenu->Append(MENU_OPEN_SETUP_PAGE, L"打开网页剪藏配置页(&W)", L"在默认浏览器中打开本地网页剪藏配置页面");
    toolsMenu->AppendSeparator();
    toolsMenu->Append(MENU_GLOBAL_SETTINGS, L"全局设置(&G)...");
    toolsMenu->Append(MENU_EDIT_CONFIGFILE, L"编辑配置文件(&E)");
    //toolsMenu->Append(MENU_WINDOW_SNAP, L"窗口吸附", "", wxITEM_CHECK);
    //toolsMenu->Append(MENU_TOOLBAR_DISPLAY, L"工具栏显示", "", wxITEM_CHECK);
    //toolsMenu->AppendSeparator();
    //toolsMenu->Append(MENU_SETTINGS, L"设置...");

    // 帮助菜单
    wxMenu* helpMenu = new wxMenu;
    helpMenu->Append(MENU_HELP_TOPICS, L"帮助主题(&H)\tF1");
    helpMenu->Append(MENU_CHECK_UPDATE, L"检查更新(&U)...");
    helpMenu->Append(ID_About, L"关于(&A)...");

    // 创建菜单栏
    wxMenuBar* menuBar = new wxMenuBar;
    menuBar->Append(fileMenu, L"文件(&F)");
    menuBar->Append(editMenu, L"编辑(&E)");
    menuBar->Append(navMenu, L"导航(&N)");
    menuBar->Append(toolsMenu, L"设置(&S)");
    menuBar->Append(helpMenu, L"帮助(&H)");

    SetMenuBar(menuBar);
}

void MainFrame::CreateMyToolBar() {
    wxConfigBase* config = wxConfigBase::Get();
    auto ToolbariconSize = config->ReadLong("Toolbar/IconSize", 32);
    if (ToolbariconSize < 16 || ToolbariconSize>256)ToolbariconSize = 32;
    auto Size_i = wxSize(ToolbariconSize, ToolbariconSize);

    wxToolBar* toolBar = CreateToolBar();
    wxBitmapBundle bundle;
    const char* color = GetMyAppInstance()->GetThemeColor();
    char buff[4096];

    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_toggle_sidebar, color, 73), Size_i);
    toolBar->AddTool(MENU_TOGGLE_TREE, L"显示目录树", bundle, L"折叠/展开左侧目录树 (Ctrl+B)", wxITEM_CHECK);
    toolBar->ToggleTool(MENU_TOGGLE_TREE, m_treeVisible);
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_new_note, color, 73), Size_i);
    toolBar->AddTool(MENU_NEW_NOTE, L"新建笔记", bundle, L"新建笔记");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_new_folder, color, 73), Size_i);
    toolBar->AddTool(MENU_NEW_FOLDER, L"新建文件夹", bundle, L"新建文件夹");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_tag, color, 73), Size_i);
    toolBar->AddTool(MENU_EDIT_TAGS, L"编辑标签...", bundle, L"查看和编辑标签");
    toolBar->AddSeparator();
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_clipboard_watch, color, 73), Size_i);
    toolBar->AddTool(MENU_APPEND_CLIPBOARD, L"监听剪贴板", bundle, L"自动将剪贴板新内容追加到当前笔记", wxITEM_CHECK);
    toolBar->ToggleTool(MENU_APPEND_CLIPBOARD, m_EnableClipboardToSTC);
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_font_style, color, 73), Size_i);
    toolBar->AddTool(TOOLBAR_SET_STYLE, L"设置样式", bundle, L"设置选中文本样式");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_undo, color, 73), Size_i);
    toolBar->AddTool(MENU_UNDO, L"撤销", bundle, L"撤销");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_redo, color, 73), Size_i);
    toolBar->AddTool(MENU_REDO, L"重做", bundle, L"重做");
    //bundle = wxBitmapBundle::FromSVG(icon_restore_note, Size_i);
    //toolBar->AddTool(MENU_RESTORE, L"还原初始内容", bundle, L"还原初始内容");
    toolBar->AddSeparator();
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_last_view, color, 73), Size_i);
    toolBar->AddTool(MENU_PREV_VIEW, L"上一视图", bundle, L"上一视图 (Alt+Left)");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_next_view, color, 73), Size_i);
    toolBar->AddTool(MENU_NEXT_VIEW, L"下一视图", bundle, L"下一视图 (Alt+Right)");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_pin, color, 73), Size_i);
    toolBar->AddTool(MENU_ALWAYS_TOP, L"总在最前", bundle, L"总在最前", wxITEM_CHECK);

    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_search, color, 73), Size_i);
    toolBar->AddTool(MENU_SEARCH_REPLACE, L"查找替换", bundle, L"查找和替换");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_database_search, color, 73), Size_i);
    toolBar->AddTool(MENU_FIND_SQL, L"查找所有", bundle, L"在所有笔记中查找");
    toolBar->AddSeparator();
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_copy_all, color, 73), Size_i);
    toolBar->AddTool(MENU_COPY_ALL, L"复制全文", bundle, L"一键复制当前笔记全文 (Ctrl+Shift+C)");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_replace_paste, color, 73), Size_i);
    toolBar->AddTool(MENU_REPLACE_PASTE, L"覆盖粘贴", bundle, L"清空当前笔记并替换为剪贴板内容 (Ctrl+Shift+V)");


    bool hideNavbar = config->ReadBool("Toolbar/HideNavbar", false);
    if (!hideNavbar) {
        toolBar->AddStretchableSpace();
        m_labelNav = new wxStaticText(toolBar, wxID_ANY, L"跳转到: ");
        toolBar->AddControl(m_labelNav);
        m_Choice = new wxChoice(toolBar, ID_Choice, wxDefaultPosition, wxSize(FromDIP(240), -1), wxArrayString());
        toolBar->AddControl(m_Choice);
    }

    toolBar->Realize(); // 确保工具栏被正确创建和显示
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

MainFrame::MainFrame(const wxString& title) : wxFrame(NULL, wxID_ANY, title) {
#if (defined(_DEBUG) || defined(DEBUG)) && !defined(NDEBUG)
    wxLogWindow* logWindow = new wxLogWindow(this, "Log", true, false);
    wxLog::SetActiveTarget(logWindow);
#endif

    wxConfigBase* config = wxConfigBase::Get();
    m_closeToTray = config->ReadBool("MainWindow/CloseToTray", true);
    m_minimizeToTray = config->ReadBool("MainWindow/MinimizeToTray", true);
    m_showRecent = config->ReadBool("Tree/ShowRecent", true);
    m_showTags = config->ReadBool("Tree/ShowTags", true);
    m_ClipboardGetMoreInfo = config->ReadBool("Scintilla/ClipboardGetMoreInfo", false);
    m_autoLineBreak = config->ReadBool("Scintilla/AutoLineBreak", true);
    m_showMatchesIndicator = config->ReadBool("Scintilla/ShowMatchesIndicator", true);
    m_recentMaxCount = config->ReadLong("Tree/RecentMaxCount", 10);
    if (m_recentMaxCount < 5)m_recentMaxCount = 5;
    m_autoSaveDelayMs = NormalizeAutoSaveDelayMs(config->ReadLong("Scintilla/AutoSaveDelayMs", 1000));
    m_revisionConfig.snapshotIntervalMinutes = NoteRevision::NormalizeRevisionIntervalMinutes(
        config->ReadLong("History/SnapshotIntervalMinutes", NoteRevision::kDefaultSnapshotIntervalMinutes));
    m_revisionConfig.maxRevisionsPerNote = NoteRevision::NormalizeRevisionMaxCount(
        config->ReadLong("History/MaxRevisionsPerNote", NoteRevision::kDefaultMaxRevisionsPerNote));
    m_revisionConfig.retentionDays = NoteRevision::NormalizeRevisionRetentionDays(
        config->ReadLong("History/RetentionDays", NoteRevision::kDefaultRetentionDays));
    for (int i = 0; i < 9; ++i) {
        m_quickSwitchMenuIds[i] = config->ReadLong("Shortcuts/Shortcut" + std::to_string(i + 1), 0);
    }
    //剪贴板监听黑名单
    SetClipboardBlackList();

    wxIconBundle appIcons = LoadAppIconBundle();
    if (!appIcons.IsEmpty()) {
        SetIcons(appIcons);
    }
    // 设置窗口大小和位置（校验目标矩形是否落在任一当前显示器可见区域内，避免拔掉副屏后窗口落到屏外）
    int x = config->ReadLong("MainWindow/X", 100);
    int y = config->ReadLong("MainWindow/Y", 100);
    int width = config->ReadLong("MainWindow/Width", 800);
    int height = config->ReadLong("MainWindow/Height", 600);
    if (width < 200) width = 800;
    if (height < 150) height = 600;
    RECT savedRect{ x, y, x + width, y + height };
    if (::MonitorFromRect(&savedRect, MONITOR_DEFAULTTONULL) != nullptr) {
        SetSize(x, y, width, height);
    } else {
        SetSize(width, height);
        Centre();
    }

    InitUI();
    InitBind();
    m_hMainFrame = (HWND)this->GetHandle();
    // 窗口显示前预先套用主框架与容器主题（跳过已由子控件构造期完成的图标光栅化与样式刷新）
    ApplyTheme(GetMyAppInstance()->GetDarkMode(), true);
    // 选中上次节点（事件将在 ShowPreRendered 的 DWM Cloak 保护下且完成最终布局后同步消费，避免大文件二次换行重排）
    m_tree->SelectItem(m_tree->GetCurrentItem());

    m_autoSaveTimer.SetOwner(this, ID_TIMER_AUTOSAVE);
    m_accessTimeTimer.SetOwner(this, ID_TIMER_ACCESS_TIME);
    RegisterGlobalHotkey();
    //快捷键
    wxAcceleratorEntry entry[5];
    entry[0].Set(wxACCEL_NORMAL, WXK_F10, ID_HOTKEY_SETNAME);
    entry[1].Set(wxACCEL_NORMAL, WXK_F3, ID_HOTKEY_FOCUSTREE);
    entry[2].Set(wxACCEL_NORMAL, WXK_F4, ID_HOTKEY_FOCUSEDITOR);
    entry[3].Set(wxACCEL_CTRL, static_cast<int>('O'), MENU_FUZZY_QUICK_SWITCH);
    entry[4].Set(wxACCEL_CTRL, static_cast<int>('P'), MENU_FUZZY_QUICK_SWITCH);
    wxAcceleratorTable accel(5, entry);
    SetAcceleratorTable(accel);
    m_server = new MongooseServer(this);
    CleanupClipboardTempFiles(3, 600);

    if (GetMyAppInstance()->GetEnableNetServer()) {
        m_enableNetServer = StartServer(false);
        if (wxMenuBar* mb = GetMenuBar()) {
            mb->Check(MENU_NET_SERVER, m_enableNetServer);
        }
    }
}

MainFrame::~MainFrame() {
    m_exiting = true;
    m_autoSaveTimer.Stop();
    m_accessTimeTimer.Stop();
    if (m_updateRequest.IsOk()) {
        m_updateRequest.Cancel();
        m_updateRequest = wxWebRequest();
    }
    UnregisterGlobalHotKey();
    // 析构期直接移除 Win32 剪贴板监听，避免访问正在销毁的状态栏/工具栏
    if (m_EnableClipboardToSTC && m_hMainFrame) {
        ::RemoveClipboardFormatListener(m_hMainFrame);
        m_EnableClipboardToSTC = false;
    }
    if (m_server) {
        delete m_server;
        m_server = nullptr;
    }
    delete m_trayIcon;
    delete m_ClipboardBlackList;
    delete m_stylePopup;
}

// 初始化UI元素
void MainFrame::InitUI() {
    wxConfigBase* config = wxConfigBase::Get();

    // --- 拆分窗口 ---
    m_splitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
    m_splitter->SetMinimumPaneSize(FromDIP(40)); // 设置最小窗格大小

    // 左侧：树形控件
    m_tree = new MyTreeCtrl(m_splitter, this, ID_TreeCtrl, wxDefaultPosition, wxDefaultSize,
        wxTR_HIDE_ROOT | wxTR_EDIT_LABELS | wxTR_HAS_BUTTONS | wxTR_LINES_AT_ROOT | wxTR_TWIST_BUTTONS);
    m_tree->InitFunctions();
    // 右侧：Simplebook
    m_simplebook = new wxSimplebook(m_splitter, ID_Notebook);
    m_editorPage = new wxPanel(m_simplebook, wxID_ANY);
    m_trashBanner = new wxPanel(m_editorPage, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_SIMPLE);
    m_trashBannerLabel = new wxStaticText(m_trashBanner, wxID_ANY, L"此笔记位于回收站中（只读），还原后即可编辑。");
    m_trashRestoreBtn = new wxButton(m_trashBanner, wxID_ANY, L"还原笔记", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    wxBoxSizer* trashBannerSizer = new wxBoxSizer(wxHORIZONTAL);
    trashBannerSizer->Add(m_trashBannerLabel, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, FromDIP(6));
    trashBannerSizer->Add(m_trashRestoreBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(4));
    m_trashBanner->SetSizer(trashBannerSizer);
    m_trashBanner->Hide();

    m_scintilla = new MySTC(m_editorPage, this, ID_Scintilla);
    m_findBar = new FindReplaceBar(m_editorPage, m_scintilla);
    m_findBar->Hide();
    m_backlinksPanel = new BacklinksPanel(m_editorPage, [this](int pathId) {
        NavigateToNoteById(pathId);
    });
    m_backlinksPanel->SetExpanded(config->ReadBool("Scintilla/BacklinksExpanded", true));
    wxBoxSizer* editorSizer = new wxBoxSizer(wxVERTICAL);
    editorSizer->Add(m_trashBanner, 0, wxEXPAND);
    editorSizer->Add(m_findBar, 0, wxEXPAND);
    editorSizer->Add(m_scintilla, 1, wxEXPAND);
    editorSizer->Add(m_backlinksPanel, 0, wxEXPAND);
    m_editorPage->SetSizer(editorSizer);

    m_cardViewPanel = new MyCardViewPanel(m_simplebook, ID_CardViewPanel);
    m_simplebook->AddPage(m_cardViewPanel, L"列表视图");
    m_simplebook->AddPage(m_editorPage, L"笔记编辑");

    // 设置拆分窗口的左右视图
    int width_splitter = config->ReadLong("MainWindow/Width_Splitter", 400);
    if (width_splitter < FromDIP(40)) width_splitter = FromDIP(240);
    m_savedSplitterPos = width_splitter;
    m_splitter->SplitVertically(m_tree, m_simplebook, width_splitter);

    // 设置主窗口的布局为拆分窗口
    wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(m_splitter, 1, wxEXPAND | wxALL, 0);
    SetSizer(sizer);
    sizer->Layout();

    CreatMenuBar();
    CreateMyToolBar();
    //m_statusBar = new MyStatBar(this);
    m_statusBar = new wxStatusBar(this);
    m_statusBar->SetFieldsCount(3);
    int widths[3] = { -2, -1,-1 };
    m_statusBar->SetStatusWidths(3, widths);
    SetStatusBar(m_statusBar);
    m_trayIcon = new MyTrayIcon(this);

}

void MainFrame::InitBind() {
    //控件事件
    Bind(EVT_SHOW_NOTE_CONTENT, &MainFrame::OnShowNoteContent, this);
    Bind(EVT_CARD_LEFT_DCLICK, &MyTreeCtrl::OnMyCardViewPanelDClick, m_tree);
    Bind(EVT_CARD_CONTEXT_MENU, &MyTreeCtrl::OnMyCardViewPanelContextMenu, m_tree);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnNewTag, m_tree, MENU_NEW_TAG);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnHideSearch, m_tree, MENU_HIDE_SEARCH);
    m_tree->InitBind();
    //工具栏控件事件
    if (m_Choice) {
        m_Choice->Bind(wxEVT_ENTER_WINDOW, &MainFrame::OnFocusChoice, this);
        m_Choice->Bind(wxEVT_SET_FOCUS, &MainFrame::OnChoiceSetFocus, this);
        m_Choice->Bind(wxEVT_LEFT_DOWN, &MainFrame::OnFocusChoice, this);
        m_Choice->Bind(wxEVT_CHOICE, &MainFrame::OnOutlineSelect, this);
    }
    Bind(wxEVT_TOOL, &MainFrame::OnToolbarStyleButtonClicked, this, TOOLBAR_SET_STYLE);
    //窗口事件
    Bind(wxEVT_CLOSE_WINDOW, &MainFrame::OnClose, this);
    Bind(wxEVT_ICONIZE, [this](wxIconizeEvent&) {if (IsIconized() && m_minimizeToTray) { if (m_tree) { m_tree->CommitPendingLabelEdit(); } FlushAutoSave(); FlushPendingAccessTime(); Hide(); }; });
    Bind(wxEVT_ACTIVATE, &MainFrame::OnActivate, this);
    Bind(wxEVT_TIMER, &MainFrame::OnAutoSaveTimer, this, ID_TIMER_AUTOSAVE);
    Bind(wxEVT_TIMER, &MainFrame::OnAccessTimeTimer, this, ID_TIMER_ACCESS_TIME);
    Bind(wxEVT_QUERY_END_SESSION, [this](wxCloseEvent& event) {
        PersistStateBeforeExit(false);
        event.Skip();
    });
    Bind(wxEVT_END_SESSION, [this](wxCloseEvent&) { OnExit(); });
    // 检查更新回调（只绑定一次，避免重复弹窗）
    Bind(wxEVT_WEBREQUEST_STATE, &MainFrame::OnCheckUpdateResponse, this);

    //文件菜单
    Bind(wxEVT_MENU, &MyTreeCtrl::OnNewFolder, m_tree, MENU_NEW_FOLDER);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnNewNote, m_tree, MENU_NEW_NOTE);
    Bind(wxEVT_MENU, &MainFrame::OnNewNoteFromClipboard, this, MENU_NEW_NOTE_FROM_CLIPBOARD);
    Bind(wxEVT_MENU, &MainFrame::OnSaveNote, this, MENU_SAVE_NOTE);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnRenameItem, m_tree, MENU_RENAME_ITEM);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnExportItem, m_tree, MENU_EXPORT_ITEM);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnImportFolder, m_tree, MENU_IMPORT_FOLDER);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnImportNote, m_tree, MENU_IMPORT_NOTE);
    //Bind(wxEVT_MENU, &MyTreeCtrl::OnProperties, this, MENU_PROPERTIES);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnRemoveToTrash, m_tree, MENU_MOVE_TO_RECYCLE_BIN);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnRestoreFromTrash, m_tree, MENU_RESTORE_FROM_TRASH);
    if (m_trashRestoreBtn) {
        m_trashRestoreBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent& evt) {
            if (m_tree) {
                m_tree->OnRestoreFromTrash(evt);
            }
        });
    }
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {OnRestart(); }, ID_Restart);
    Bind(wxEVT_MENU, &MainFrame::OnQuit, this, ID_Quit);

    //编辑菜单
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {if (!m_scintilla->CanUndo()) return; m_scintilla->Undo(); }, MENU_UNDO);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {if (!m_scintilla->CanRedo()) return; m_scintilla->Redo(); }, MENU_REDO);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_tree->RestoreNoteContent(); }, MENU_RESTORE);
    Bind(wxEVT_MENU, &MainFrame::OnNoteHistory, this, MENU_NOTE_HISTORY);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->SelectAll(); }, MENU_SELECTALL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {if (!m_scintilla->CanCut()) { m_scintilla->LineCut(); return; } m_scintilla->Cut(); }, MENU_CUT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->CopyAllowLine(); }, MENU_COPY);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {if (!m_scintilla->CanPaste()) return; m_scintilla->Paste(); }, MENU_PASTE);
    Bind(wxEVT_MENU, &MainFrame::OnCopyAll, this, MENU_COPY_ALL);
    Bind(wxEVT_MENU, &MainFrame::OnReplacePaste, this, MENU_REPLACE_PASTE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnCopyAsFile(L"txt"); }, MENU_COPY_AS_TXT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnCopyAsFile(L"md"); }, MENU_COPY_AS_MD);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnCopyNoteLink(true); }, MENU_COPY_WIKILINK);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnCopyNoteLink(false); }, MENU_COPY_NOTE_URI);
    Bind(wxEVT_MOVE, [this](wxMoveEvent& event) {
        if (m_scintilla) {
            m_scintilla->HideWikiLinkPopup();
        }
        event.Skip();
    });
    Bind(wxEVT_ICONIZE, [this](wxIconizeEvent& event) {
        if (m_scintilla) {
            m_scintilla->HideWikiLinkPopup();
        }
        event.Skip();
    });
    Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& event) {
        if (!event.GetActive() && m_scintilla) {
            m_scintilla->HideWikiLinkPopup();
        }
        event.Skip();
    });
    Bind(wxEVT_MENU, &MainFrame::OnRepairEncoding, this, MENU_ENCODING_BASE, MENU_ENCODING_TOP);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {EnableClipboardListener(!m_EnableClipboardToSTC); }, MENU_APPEND_CLIPBOARD);
    Bind(wxEVT_MENU, &MainFrame::OnSearchAndReplace, this, MENU_SEARCH_REPLACE);
    Bind(wxEVT_MENU, &MainFrame::OnFindSql, this, MENU_FIND_SQL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->RemoveEmptyLines(); }, MENU_REMOVE_EMPTYLINE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->CollapseEmptyLines(); }, MENU_COLLAPSE_EMPTYLINE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->TrimLines(); }, MENU_TRIM_LINES);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->JoinLines(); }, MENU_JOIN_LINES);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->SwitchLine(true); }, MENU_LINE_UP);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->SwitchLine(false); }, MENU_LINE_DOWN);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { if (m_scintilla && !m_scintilla->GetReadOnly()) m_scintilla->LineDuplicate(); }, MENU_LINE_DUPLICATE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { if (m_scintilla && !m_scintilla->GetReadOnly()) m_scintilla->LineDelete(); }, MENU_LINE_DELETE);
    Bind(wxEVT_MENU, [this](wxCommandEvent& event) {m_scintilla->InsertDateTime(event.GetId() - MENU_INSERT_DATE_TIME1 + 1); }, MENU_INSERT_DATE_TIME1, MENU_INSERT_DATE_TIME3);
    Bind(wxEVT_MENU, [this](wxCommandEvent& event) {
        wxArrayString serials;
        switch (event.GetId()) {
        case MENU_INSERT_SERIALS:
            serials = { L"1.",L"2.",L"3.",L"4.",L"5.",L"6.",L"7.",L"8.",L"9.",L"10.",L"11.",L"12.",L"13.",L"14.",L"15.",L"16.",L"17.",L"18.",L"19.",L"20." }; break;
        case MENU_INSERT_SERIALS_1:
            serials = { L"一.",L"二.",L"三.",L"四.",L"五.",L"六.",L"七.",L"八.",L"九.",L"十.",L"十一.",L"十二.",L"十三.",L"十四.",L"十五.",L"十六.",L"十七.",L"十八.",L"十九.",L"二十." }; break;
        case MENU_INSERT_SERIALS_2:
            serials = { L"①",L"②",L"③",L"④",L"⑤",L"⑥",L"⑦",L"⑧",L"⑨",L"⑩" }; break;
        case MENU_INSERT_SERIALS_3:
            serials = { L"I.", L"II.", L"III.", L"IV.", L"V.", L"VI.", L"VII.", L"VIII.", L"IX.", L"X.", L"XI.", L"XII.", L"XIII.", L"XIV.", L"XV.", L"XVI.", L"XVII.", L"XVIII.", L"XIX.", L"XX." }; break;
        case MENU_INSERT_SERIALS_4:
            serials = { L"a.",L"b.",L"c.",L"d.",L"e.",L"f.",L"g.",L"h.",L"i.",L"j.",L"k.",L"l.",L"m.",L"n.",L"o.",L"p.",L"q.",L"r.",L"s.",L"t.",L"u.",L"v.",L"w.",L"x.",L"y.",L"z." }; break;
        }
        m_scintilla->InsertSerials(serials);
        }, MENU_INSERT_SERIALS, MENU_INSERT_SERIALS_4);
    Bind(wxEVT_MENU, [this](wxCommandEvent& event) {m_scintilla->SetStyleForSelected(event); }, MENU_SET_STYLE_DEFAULT, MENU_SET_STYLE_LEVEL2);
    Bind(wxEVT_MENU, &MainFrame::OnEditTags, this, MENU_EDIT_TAGS);
    //导航菜单
    Bind(wxEVT_MENU, &MainFrame::OnToggleTree, this, MENU_TOGGLE_TREE);
    Bind(wxEVT_MENU, &MainFrame::OnFuzzyQuickSwitch, this, MENU_FUZZY_QUICK_SWITCH);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { if (m_tree) m_tree->SelectPrevItem(); }, MENU_PREV_VIEW);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { if (m_tree) m_tree->SelectNextItem(); }, MENU_NEXT_VIEW);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_tree->ExpandAll(); }, MENU_EXPAND_ALL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_tree->CollapseAll(); }, MENU_COLLAPSE_ALL);
    Bind(wxEVT_MENU, [this](wxCommandEvent& event) {if (m_showTags) { m_tree->OnHideTags(event); } else { m_tree->OnShowTags(event); }}, MENU_SHOW_TAGS);
    Bind(wxEVT_MENU, [this](wxCommandEvent& event) {if (m_showRecent) { m_tree->OnHideRecent(event); } else { m_tree->OnShowRecent(event); }}, MENU_SHOW_RECENT);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnEmptyRecycleBin, m_tree, MENU_EMPTY_RECYCLE_BIN);

    //工具菜单
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {SetWindowStyleFlag(GetWindowStyleFlag() ^ wxSTAY_ON_TOP); m_PinToTop = !m_PinToTop; }, MENU_ALWAYS_TOP);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->SetWrapMode(2 * !m_autoLineBreak); m_autoLineBreak = !m_autoLineBreak; }, MENU_AUTO_LINEBREAK);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_showMatchesIndicator = !m_showMatchesIndicator; }, MENU_SHOW_MATCHES_INDICATOR);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->SetViewWhiteSpace(m_scintilla->GetViewWhiteSpace() ^ 1); }, MENU_SHOW_WHITESPACE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->SetViewEOL(!m_scintilla->GetViewEOL()); }, MENU_SHOW_EOL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (!m_enableNetServer) {
            m_enableNetServer = StartServer(true);
        } else {
            m_enableNetServer = false;
            if (m_server) {
                m_server->Stop();
            }
            SetStatusText(L"网络服务已停止", 0);
        }
        PersistNetServerEnabled(m_enableNetServer);
        }, MENU_NET_SERVER);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        OpenWebClipperSetupPage(this);
        }, MENU_OPEN_SETUP_PAGE);
    Bind(wxEVT_MENU, &MainFrame::OnGlobalSettings, this, MENU_GLOBAL_SETTINGS);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {auto app = GetMyAppInstance(); wxLaunchDefaultApplication(app->GetConfigFilePath()); }, MENU_EDIT_CONFIGFILE);
    //帮助菜单
    Bind(wxEVT_MENU, &MainFrame::OnAbout, this, ID_About);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        wxFileName exePath(wxStandardPaths::Get().GetExecutablePath());
        wxString helpPath = exePath.GetPath() + wxFileName::GetPathSeparator() + L"wxNotepad2帮助.md";
        wxLaunchDefaultApplication(helpPath);
    }, MENU_HELP_TOPICS);
    Bind(wxEVT_MENU, &MainFrame::OnCheckUpdate, this, MENU_CHECK_UPDATE);
    //UpdateUI事件
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& event) {
        event.Enable(m_tree && m_tree->CanSelectPrevItem());
    }, MENU_PREV_VIEW);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& event) {
        event.Enable(m_tree && m_tree->CanSelectNextItem());
    }, MENU_NEXT_VIEW);
    Bind(wxEVT_UPDATE_UI, &MainFrame::OnUpdateQuickSwitchMenu, this, MENU_QUICK_SWITCH_BASE, MENU_ASSIGN_HOTKEY_BASE + 50);
    Bind(wxEVT_UPDATE_UI, &MainFrame::OnUpdateEditorMenu, this, MENU_UNDO, MENU_SET_STYLE_LEVEL2);//仅笔记节点（不包括回收站的），编辑菜单和sci显示设置
    Bind(wxEVT_UPDATE_UI, &MainFrame::OnUpdateItemMenu, this, MENU_RENAME_ITEM, MENU_EXPORT_ITEM);//笔记和文件夹（不包括回收站的）
    Bind(wxEVT_UPDATE_UI, &MainFrame::OnUpdateBoolMenu, this, MENU_SHOW_TAGS, MENU_TOGGLE_TREE);
    //快捷键
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (m_simplebook->GetSelection() != ID_ScintillaPage) return;
        wxString name = SanitizeName(m_scintilla->GetSelectedText());
        if (name.IsEmpty()) return;
        m_tree->RenameCurrentItem(name);
        }, ID_HOTKEY_SETNAME);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_tree->SetFocus(); }, ID_HOTKEY_FOCUSTREE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { if (m_simplebook->GetSelection() != ID_ScintillaPage) return; m_scintilla->SetFocus(); }, ID_HOTKEY_FOCUSEDITOR);

    Bind(wxEVT_CHAR_HOOK, &MainFrame::OnCharHook, this);
    //网络请求
    Bind(wxEVT_THREAD, &MainFrame::OnHttpRequest, this, EVT_HTTP_REQUEST);
}

void MainFrame::UpdateTrashBanner(bool show) {
    if (!m_trashBanner) return;
    if (m_trashBanner->IsShown() != show) {
        m_trashBanner->Show(show);
        if (m_editorPage) {
            m_editorPage->Layout();
        }
    }
}

void MainFrame::switchToCardViewPanel() {
    ResetAutoSaveSession();
    UpdateTrashBanner(false);
    if (m_findBar) {
        m_findBar->InvalidateCache();
        if (m_findBar->IsShown()) {
            m_findBar->Hide();
            if (m_editorPage) m_editorPage->Layout();
        }
    }
    if (m_scintilla) {
        m_scintilla->HideWikiLinkPopup();
    }
    if (m_backlinksPanel) {
        m_backlinksPanel->ClearBacklinks();
    }
    m_cardViewPanel->ClearView();
    m_simplebook->SetSelection(ID_CardViewPage);
    wxString tmp = " ";
    SetStatusText(tmp, 1);
    SetStatusText(tmp, 2);
    if (m_Choice)m_Choice->Disable();
}

void MainFrame::switchToScintillaCtrl() {
    m_simplebook->SetSelection(ID_ScintillaPage);
    if (m_Choice)m_Choice->Enable();
}

bool MainFrame::PersistStateBeforeExit(bool closeDialogs) {
    if (m_tree) {
        m_tree->CommitPendingLabelEdit();
    }
    FlushAutoSave(true);
    FlushPendingAccessTime();
    ResetAutoSaveSession();
    // 快照遍历并按模态/非模态区分关闭所有对话框，避免活链表迭代器失效与非模态 EndModal 断言
    bool hadModalDialog = false;
    if (closeDialogs) {
        std::vector<wxDialog*> dialogsToClose;
        for (wxWindow* win : wxTopLevelWindows) {
            wxDialog* dlg = wxDynamicCast(win, wxDialog);
            if (dlg && dlg != static_cast<wxWindow*>(this) && dlg->IsShown()) {
                dialogsToClose.push_back(dlg);
            }
        }
        for (wxDialog* dlg : dialogsToClose) {
            if (!dlg->IsShown()) continue;
            _wxLogMessage(L"主窗口关闭时强制关闭对话框: %s", dlg->GetTitle());
            if (dlg->IsModal()) {
                hadModalDialog = true;
                dlg->EndModal(wxID_CANCEL);
            } else {
                dlg->Close(true);
            }
        }
    }

    //使用临时config，避免覆盖程序运行过程中的对配置的手动修改
    auto App = GetMyAppInstance();
    wxFileConfig config{ wxEmptyString,wxEmptyString,App->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };

    // 最小化时 Windows 会返回 (-32000, -32000) 坐标，必须跳过保存以防下次启动窗口飞出屏幕外
    if (!IsIconized()) {
        wxPoint pos = GetPosition();
        wxSize size = GetSize();
        if (pos.x > -10000 && pos.y > -10000 && size.x >= 200 && size.y >= 150) {
            config.Write("MainWindow/X", pos.x);
            config.Write("MainWindow/Y", pos.y);
            config.Write("MainWindow/Width", size.x);
            config.Write("MainWindow/Height", size.y);
        }
    }
    int splitterWidth = m_treeVisible ? m_splitter->GetSashPosition() : m_savedSplitterPos;
    config.Write("MainWindow/Width_Splitter", splitterWidth);
    config.Write("Tree/ShowTags", m_showTags);
    config.Write("Tree/ShowRecent", m_showRecent);
    config.Write("Scintilla/AutoLineBreak", m_autoLineBreak);
    config.Write("Scintilla/ShowMatchesIndicator", m_showMatchesIndicator);
    if (m_backlinksPanel) {
        config.Write("Scintilla/BacklinksExpanded", m_backlinksPanel->IsExpanded());
    }
    for (int i = 0; i < 9; i++) {
        config.Write("Shortcuts/Shortcut" + std::to_string(i + 1), m_quickSwitchMenuIds[i]);
    }
    config.Flush(); // 确保数据写入文件
    return hadModalDialog;
}

void MainFrame::OnExit() {
    if (m_exiting) return;
    m_exiting = true;
    bool hadModalDialog = PersistStateBeforeExit(true);
    if (hadModalDialog) {
        // 等待嵌套的 ShowModal 调用栈安全返回后再销毁主窗口，避免返回后访问已析构 this
        CallAfter([this]() {
            if (!IsBeingDeleted()) {
                Destroy();
            }
        });
    } else {
        Destroy();
    }
}

void MainFrame::OnRestart() {
    if (m_exiting) return;
    m_exiting = true;
    // 先落盘未保存笔记与配置、停止服务并释放热键，避免新旧进程资源冲突
    PersistStateBeforeExit(true);
    if (m_server) {
        m_server->Stop();
    }
    UnregisterGlobalHotKey();

    wxString exeFile = wxStandardPaths::Get().GetExecutablePath();
    std::wstring appPath = exeFile.ToStdWstring();
    std::wstring cmdLine = wxString::Format(L"\"%s\"%s --wait-pid %lu",
        exeFile,
        GetMyAppInstance()->GetOriginalArgs(),
        static_cast<unsigned long>(::GetCurrentProcessId())).ToStdWstring();
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    GetMyAppInstance()->DelSingleInstanceChecker();

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    // 使用原生 CreateProcessW 且 bInheritHandles=FALSE，确保新进程绝不继承旧进程的数据库/互斥量句柄
    if (::CreateProcessW(appPath.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        ::CloseHandle(pi.hProcess);
        ::CloseHandle(pi.hThread);
        Destroy();
    } else {
        m_exiting = false;
        GetMyAppInstance()->EnsureSingleInstanceChecker();
        RegisterGlobalHotkey();
        _wxLogError(L"重启失败");
        wxMessageBox(L"启动新实例失败，请手动重新打开软件。", L"重启失败", wxOK | wxICON_ERROR, this);
    }
}

bool MainFrame::SaveNoteContent(int noteID, bool forceRevision) {
    if (!m_scintilla || noteID == -1) {
        return false;
    }
    const bool contentModified = m_scintilla->GetModify();
    const bool styleModified = m_scintilla->m_styleModified;

    // 若内容和样式均未改动，直接返回，避免无谓的磁盘写事务
    if (!contentModified && !styleModified) {
        if (noteID == m_currentNoteID) {
            m_autoSaveTimer.Stop();
        }
        return true;
    }

    sqlite3* db = GetMyAppInstance()->db;
    bool success = false;

    std::vector<uint32_t> styleData;
    m_scintilla->GetStyleData(styleData);
    const std::vector<unsigned char> styleBuffer = EncodeStyleBlob(styleData);

    auto bindStyleBlob = [&styleBuffer](sqlite3_stmt* targetStmt, int paramIndex) {
        if (styleBuffer.empty()) {
            sqlite3_bind_null(targetStmt, paramIndex);
            return;
        }
        sqlite3_bind_blob(targetStmt, paramIndex, styleBuffer.data(), static_cast<int>(styleBuffer.size()), SQLITE_TRANSIENT);
    };

    SqliteTransactionGuard tx(db);
    if (!tx.IsActive()) {
        _wxLogError("SQL begin transaction failed: %s", tx.LastErrorMessage().c_str());
        return false;
    }

    // 检查内容是否被修改
    if (contentModified) {
        wxString currentContent = m_scintilla->GetValue();
        wxScopedCharBuffer utf8Buf = currentContent.ToUTF8();
        const std::string newContentUtf8(
            utf8Buf.data() ? utf8Buf.data() : "",
            utf8Buf.data() ? utf8Buf.length() : 0);

        // 在覆盖 NOTES 前按节流策略（或切换/退出强制）记录历史快照
        bool revOk = true;
        NoteRevision::MaybeCaptureRevisionInTx(
            db,
            noteID,
            newContentUtf8,
            styleBuffer,
            forceRevision,
            m_revisionConfig,
            {},
            &revOk);
        if (!revOk) {
            _wxLogError("SQL capture revision failed: %s", sqlite3_errmsg(db));
            return false;
        }

        // 内容有改动，更新CONTENT、MODIFY_TIME和ACCESS_TIME
        const char* sql_update = "UPDATE NOTES SET CONTENT = ?, STYLEDATA = ?, MODIFY_TIME = CURRENT_TIMESTAMP, ACCESS_TIME = CURRENT_TIMESTAMP WHERE ID = ?;";
        SqliteStmt stmt(db, sql_update);
        if (!stmt.ok()) {
            _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
            return false;
        }

        sqlite3_bind_text(stmt.get(), 1, newContentUtf8.data(), static_cast<int>(newContentUtf8.size()), SQLITE_TRANSIENT);
        bindStyleBlob(stmt.get(), 2);
        stmt.bindInt(3, noteID);

        success = stmt.step() == SQLITE_DONE;
        if (!success) {
            _wxLogError(L"无法更新笔记内容: %s", wxString::FromUTF8(sqlite3_errmsg(db)));
        }

        if (success) {
            int sourcePathId = NoteLinkDb::LookupPathIdForNoteId(db, noteID);
            if (sourcePathId > 0) {
                if (!NoteLinkDb::SyncOutgoingLinksInTxn(db, sourcePathId, newContentUtf8)) {
                    _wxLogError(L"无法同步笔记链接关系: %s", wxString::FromUTF8(sqlite3_errmsg(db)));
                    success = false;
                }
            }
        }
    } else if (styleModified) {
        const char* sql_update = "UPDATE NOTES SET STYLEDATA = ?, MODIFY_TIME = CURRENT_TIMESTAMP, ACCESS_TIME = CURRENT_TIMESTAMP WHERE ID = ?;";
        SqliteStmt stmt(db, sql_update);
        if (!stmt.ok()) {
            _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
            return false;
        }

        bindStyleBlob(stmt.get(), 1);
        stmt.bindInt(2, noteID);

        success = stmt.step() == SQLITE_DONE;
        if (!success) {
            _wxLogError(L"无法更新样式内容: %s", wxString::FromUTF8(sqlite3_errmsg(db)));
        }
    }

    if (!success) {
        return false;
    }

    if (!tx.Commit()) {
        _wxLogError("SQL commit failed: %s", tx.LastErrorMessage().c_str());
        return false;
    }

    if (noteID == m_currentNoteID) {
        m_autoSaveTimer.Stop();
    }
    CancelPendingAccessTime(noteID);
    if (contentModified || styleModified) {
        m_scintilla->SetSavePoint();
        m_scintilla->m_styleModified = false;
        if (m_tree) {
            wxTreeItemId selItem = m_tree->GetSelection();
            if (selItem.IsOk()) {
                auto selData = static_cast<MyTreeItemData*>(m_tree->GetItemData(selItem));
                if (selData && selData->GetNoteID() == noteID) {
                    wxString name = m_tree->GetItemText(selItem);
                    if (name.EndsWith("*")) {
                        name.RemoveLast(1);
                        m_tree->SetItemText(selItem, name);
                    }
                }
            }
        }
        if (contentModified) {
            RefreshBacklinks();
        }
    }
    return true;
}

void MainFrame::ScheduleAutoSave() {
    if (m_autoSaveDelayMs <= 0 || m_currentNoteID == -1 || !m_scintilla || m_scintilla->GetReadOnly()) {
        return;
    }
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage) {
        return;
    }
    int effectiveDelay = m_autoSaveDelayMs;
    // 大文档（>= 256 KB）自适应放宽防抖延迟，减少编辑中途频繁全量写盘
    if (m_scintilla->GetTextLength() >= 256 * 1024 && effectiveDelay < 3000) {
        effectiveDelay = 3000;
    }
    m_autoSaveTimer.Start(effectiveDelay, wxTIMER_ONE_SHOT);
}

void MainFrame::ResetAutoSaveSession() {
    m_autoSaveTimer.Stop();
    m_currentNoteID = -1;
    m_currentPathID = -1;
}

bool MainFrame::SaveCurrentNoteIfModified(bool forceRevision) {
    if (m_currentNoteID == -1 || !m_scintilla || m_scintilla->GetReadOnly()) {
        return false;
    }
    if (!m_scintilla->GetModify() && !m_scintilla->m_styleModified) {
        return false;
    }
    return SaveNoteContent(m_currentNoteID, forceRevision);
}

void MainFrame::FlushAutoSave(bool forceRevision) {
    m_autoSaveTimer.Stop();
    SaveCurrentNoteIfModified(forceRevision);
}

void MainFrame::OnAutoSaveTimer(wxTimerEvent& WXUNUSED(event)) {
    SaveCurrentNoteIfModified();
}

void MainFrame::OnActivate(wxActivateEvent& event) {
    if (m_autoSaveDelayMs > 0 && !event.GetActive() && !IsBeingDeleted()) {
        FlushAutoSave();
    }
    event.Skip();
}

bool MainFrame::IsNetServerRunning() const {
    return m_enableNetServer && m_server && m_server->IsRunning();
}

void MainFrame::SyncNetServerMenuCheck() {
    if (wxMenuBar* mb = GetMenuBar()) {
        mb->Check(MENU_NET_SERVER, m_enableNetServer);
    }
}

void MainFrame::PersistNetServerEnabled(bool enabled) {
    auto app = GetMyAppInstance();
    app->SetEnableNetServer(enabled);
    wxFileConfig config{ wxEmptyString, wxEmptyString, app->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };
    config.Write("Network/EnableServer", enabled);
    config.Flush();
    SyncNetServerMenuCheck();
}

void MainFrame::OpenWebClipperSetupPage(wxWindow* dialogParent) {
    wxWindow* parent = dialogParent ? dialogParent : this;
    if (!IsNetServerRunning()) {
        int answer = wxMessageBox(
            L"本地网络服务当前未启动，是否立即启动并打开配置页面？",
            L"网络服务未启动",
            wxYES_NO | wxICON_QUESTION,
            parent);
        if (answer != wxYES) {
            return;
        }
        m_enableNetServer = StartServer(true);
        PersistNetServerEnabled(m_enableNetServer);
        if (!m_enableNetServer) {
            return;
        }
    }
    int port = GetMyAppInstance()->GetPort();
    wxLaunchDefaultBrowser(wxString::Format("http://localhost:%d", port));
}

bool MainFrame::RestartServer(int fallbackPort, const wxString& fallbackToken) {
    const bool wasRunning = IsNetServerRunning();
    auto app = GetMyAppInstance();
    const int restorePort = (fallbackPort > 0) ? fallbackPort : (m_server ? m_server->GetPort() : app->GetPort());
    const wxString restoreToken = !fallbackToken.IsEmpty() ? fallbackToken : app->GetToken();

    if (wasRunning && m_server) {
        m_server->Stop();
    }

    m_enableNetServer = StartServer(true);
    if (m_enableNetServer) {
        SyncNetServerMenuCheck();
        return true;
    }

    if (wasRunning) {
        app->SetPort(restorePort);
        app->SetToken(restoreToken);
        m_enableNetServer = StartServer(false);
        if (m_enableNetServer) {
            SetStatusText(wxString::Format(L"新端口启动失败，已恢复原网络服务 (127.0.0.1:%d)", restorePort), 0);
            SyncNetServerMenuCheck();
            return false;
        }
    }

    m_enableNetServer = false;
    PersistNetServerEnabled(false);
    return false;
}

void MainFrame::OnUpdateEditorMenu(wxUpdateUIEvent& event) {
    if (!m_simplebook || !m_scintilla) {
        event.Enable(false);
        return;
    }
    int id = event.GetId();
    bool isScintillaPage = (m_simplebook->GetSelection() == ID_ScintillaPage);
    if (!isScintillaPage) {
        bool targetIsNote = false;
        bool targetIsLocked = false;
        if (m_tree) {
            wxTreeItemId target = m_tree->GetMenuActionTarget();
            if (target.IsOk()) {
                int type = m_tree->GetTreeItemType(target);
                auto* data = static_cast<MyTreeItemData*>(m_tree->GetItemData(target));
                if (data) {
                    targetIsNote = CardMenuActionHelper::IsNoteActionTarget(
                        type,
                        data->IsFolder(),
                        data->GetID(),
                        data->GetNoteID(),
                        MyTreeCtrl::FolderItemID,
                        MyTreeCtrl::WebCollectionItemID);
                    targetIsLocked = CardMenuActionHelper::IsLockedNoteStateIcon(data->GetStateIcon());
                }
            }
        }
        event.Enable(CardMenuActionHelper::ShouldEnableEditorMenuOffScintilla(
            id,
            MENU_COPY_AS_TXT,
            MENU_COPY_AS_MD,
            MENU_COPY_WIKILINK,
            MENU_COPY_NOTE_URI,
            MENU_EDIT_TAGS,
            targetIsNote,
            targetIsLocked));
        return;
    }
    if (m_scintilla->GetReadOnly()) {
        bool allowedInReadOnly = (id == MENU_NOTE_HISTORY || id == MENU_SELECTALL || id == MENU_COPY || id == MENU_COPY_ALL ||
                                  id == MENU_COPY_AS_TXT || id == MENU_COPY_AS_MD ||
                                  id == MENU_COPY_WIKILINK || id == MENU_COPY_NOTE_URI ||
                                  id == MENU_SEARCH_REPLACE ||
                                  id == MENU_AUTO_LINEBREAK || id == MENU_SHOW_MATCHES_INDICATOR ||
                                  id == MENU_SHOW_SYMBOL || id == MENU_SHOW_WHITESPACE || id == MENU_SHOW_EOL);
        if (id == MENU_APPEND_CLIPBOARD) {
            event.Check(m_EnableClipboardToSTC);
        }
        event.Enable(allowedInReadOnly);
        return;
    }
    if (id == MENU_UNDO) {
        event.Enable(m_scintilla->CanUndo());
    } else if (id == MENU_REDO) {
        event.Enable(m_scintilla->CanRedo());
    } else if (id == MENU_APPEND_CLIPBOARD) {
        event.Enable(true);
        event.Check(m_EnableClipboardToSTC);
    } else {
        event.Enable(true);
    }
}

void MainFrame::OnUpdateQuickSwitchMenu(wxUpdateUIEvent& event) {
    if (!m_tree || !GetMenuBar())return;

    wxMenuBar* menuBar = GetMenuBar();
    int navIdx = menuBar->FindMenu(L"导航");
    if (navIdx == wxNOT_FOUND) return;
    wxMenu* navMenu = menuBar->GetMenu(navIdx);
    if (!navMenu)return;

    wxMenuItem* quickSwitchItem, * deleteHotkeyItem, * assignHotkeyItem;
    for (int i = 0; i < 9; ++i) {
        quickSwitchItem = navMenu->FindItem(MENU_QUICK_SWITCH_BASE + i);
        deleteHotkeyItem = navMenu->FindItem(MENU_DELETE_HOTKEY_BASE + i);
        assignHotkeyItem = navMenu->FindItem(MENU_ASSIGN_HOTKEY_BASE + i);
        if (!quickSwitchItem || !deleteHotkeyItem || !assignHotkeyItem) continue;

        //判断节点有效性，有效则设置显示名称，无效则设置不可用
        if (m_quickSwitchMenuIds[i] > 0 && this->m_tree->m_idToItem.count(m_quickSwitchMenuIds[i]) > 0) {
            wxString name = this->m_tree->GetItemText(this->m_tree->m_idToItem[m_quickSwitchMenuIds[i]]);
            quickSwitchItem->SetItemLabel(name + wxString::Format("\tAlt-%d", i + 1));
            quickSwitchItem->Enable(true);
            deleteHotkeyItem->SetItemLabel(wxString::Format("%d.", i + 1) + name);
            deleteHotkeyItem->Enable(true);
            assignHotkeyItem->SetItemLabel(wxString::Format("%d.", i + 1) + name);

        } else {
            wxString name{ L"未分配" };
            quickSwitchItem->SetItemLabel(name + wxString::Format("\tAlt-%d", i + 1));
            quickSwitchItem->Enable(false);
            deleteHotkeyItem->SetItemLabel(wxString::Format("%d.", i + 1) + name);
            deleteHotkeyItem->Enable(false);
            assignHotkeyItem->SetItemLabel(wxString::Format("%d.", i + 1) + name);
        }
    }
}

void MainFrame::OnUpdateItemMenu(wxUpdateUIEvent& event) {
    if (!m_tree) {
        event.Enable(false);
        return;
    }
    wxTreeItemId target = m_tree->GetMenuActionTarget();
    int type = target.IsOk() ? m_tree->GetTreeItemType(target) : MyTreeCtrl::ErrorTypeID;
    int id = event.GetId();
    event.Enable(CardMenuActionHelper::ShouldEnableItemMenuAction(
        id,
        type,
        MENU_RENAME_ITEM,
        MENU_EXPORT_ITEM,
        MENU_RESTORE_FROM_TRASH,
        MyTreeCtrl::FolderItemID,
        MyTreeCtrl::WebCollectionItemID,
        MyTreeCtrl::TagItemID,
        MyTreeCtrl::TrashItemID,
        MyTreeCtrl::FolderRootID,
        MyTreeCtrl::WebCollectionRootID));
}

void MainFrame::OnUpdateBoolMenu(wxUpdateUIEvent& event) {
    switch (event.GetId()) {
    case MENU_SHOW_TAGS:
        event.Check(m_showTags);
        break;
    case MENU_SHOW_RECENT:
        event.Check(m_showRecent);
        break;
    case MENU_ALWAYS_TOP:
        event.Check(m_PinToTop);
        break;
    case MENU_NET_SERVER:
        event.Check(m_enableNetServer);
        break;
    case MENU_TOGGLE_TREE:
        event.Check(m_treeVisible);
        break;
    default:
        event.Skip();
    }
}

#include <commctrl.h>
void MainFrame::OnToolbarStyleButtonClicked(wxCommandEvent& event) {
    auto toolbar = GetToolBar();
    if (!toolbar)return;
    if (!m_stylePopup) {
        auto size = toolbar->GetToolSize();
        m_stylePopup = new FontStylePanel(this, size);
    }

    int i = toolbar->GetToolPos(event.GetId());
    if (i == wxNOT_FOUND)return;
    RECT winRect;
    wxPoint screenPos;
    HWND hToolbar = (HWND)toolbar->GetHWND();
    if (::SendMessage(hToolbar, TB_GETITEMRECT, (WPARAM)i, (LPARAM)&winRect)) {
        wxPoint clientPos(winRect.left, winRect.bottom);
        screenPos = toolbar->ClientToScreen(clientPos);
    }
    m_stylePopup->Position(screenPos, wxSize(0, 0));
    m_stylePopup->Popup();
}

void MainFrame::SyncFindBarReadOnlyState() {
    if (m_findBar) {
        m_findBar->SyncReadOnlyState();
    }
}

void MainFrame::OnSearchAndReplace(wxCommandEvent& event) {
    if (!m_scintilla || !m_findBar || m_simplebook->GetSelection() != ID_ScintillaPage) return;
    wxString selectedText = m_scintilla->GetSelectedText();
    m_findBar->Open(selectedText);
}

void MainFrame::OnFindSql(wxCommandEvent& event) {
    wxString initialText = m_lastGlobalSearchText;
    if (m_scintilla && m_simplebook->GetSelection() == ID_ScintillaPage) {
        wxString sel = m_scintilla->GetSelectedText();
        if (!sel.IsEmpty() && sel.Find('\n') == wxNOT_FOUND && sel.Find('\r') == wxNOT_FOUND) {
            initialText = sel;
        }
    }
    GlobalSearchDialog dlg(this, initialText);
    if (dlg.ShowModal() == wxID_OK && !m_exiting && !IsBeingDeleted()) {
        wxString findText = dlg.GetSearchText();
        if (!findText.IsEmpty()) {
            m_lastGlobalSearchText = findText;
            m_tree->ExecuteGlobalSearch(findText);
        }
    }
}

void MainFrame::OnFuzzyQuickSwitch(wxCommandEvent&) {
    if (m_exiting || IsBeingDeleted() || !m_tree) {
        return;
    }
    m_tree->CommitPendingLabelEdit();
    int recentLimit = std::max(m_recentMaxCount, 50);
    auto entries = m_tree->CollectQuickSwitchEntries(recentLimit);
    QuickSwitchDialog dlg(this, std::move(entries));
    if (dlg.ShowModal() == wxID_OK && !m_exiting && !IsBeingDeleted()) {
        int selectedId = dlg.GetSelectedPathId();
        if (selectedId > 0 && m_tree && m_tree->SelectNoteById(selectedId)) {
            CallAfter([this]() {
                if (m_exiting || IsBeingDeleted()) {
                    return;
                }
                if (m_scintilla && m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage) {
                    m_scintilla->SetFocus();
                }
            });
        }
    }
}

static bool IsWindowOrDescendant(wxWindow* win, const wxWindow* ancestor) {
    if (!win || !ancestor) return false;
    for (wxWindow* cur = win; cur != nullptr; cur = cur->GetParent()) {
        if (cur == ancestor) return true;
    }
    return false;
}

void MainFrame::OnCharHook(wxKeyEvent& event) {
    int key = event.GetKeyCode();
    if (key == WXK_ESCAPE && m_findBar && m_findBar->IsShown()) {
        m_findBar->CloseBar();
        return;
    }
    if (key == WXK_F3 && m_findBar && m_findBar->IsShown() &&
        m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage) {
        const int mods = event.GetModifiers();
        if (mods == wxMOD_NONE || mods == wxMOD_SHIFT) {
            wxWindow* focused = wxWindow::FindFocus();
            if (IsWindowOrDescendant(focused, m_findBar) || IsWindowOrDescendant(focused, m_scintilla)) {
                m_findBar->FindNext(mods != wxMOD_SHIFT);
                return;
            }
        }
    }
    event.Skip();
}

void MainFrame::RefreshOutlineChoice() {
    if (!m_Choice) return;
    if (!m_outlineNeedUpdate) return;
    m_Choice->Clear();
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage) {
        m_outlineList.clear();
        return;
    }
    if (!m_scintilla) return;
    m_scintilla->GetOutlineStyle(m_outlineList);
    for (const auto& item : m_outlineList) {
        m_Choice->Append(item.text, reinterpret_cast<void*>(static_cast<intptr_t>(item.position)));
    }
}

void MainFrame::OnFocusChoice(wxMouseEvent& event) {
    _wxLogMessage(L"OnMouseEnterChoice");
    RefreshOutlineChoice();
    event.Skip();
}

void MainFrame::OnChoiceSetFocus(wxFocusEvent& event) {
    RefreshOutlineChoice();
    event.Skip();
}

void MainFrame::OnOutlineSelect(wxCommandEvent& event) {
    if (!m_Choice)return;
    if (m_simplebook->GetSelection() != ID_ScintillaPage)return;
    int selection = event.GetSelection();
    if (selection == wxNOT_FOUND)return;
    void* clientData = m_Choice->GetClientData(selection);
    int position = static_cast<int>(reinterpret_cast<intptr_t>(clientData));
    m_scintilla->GotoPos(position);
    m_scintilla->SetFocus();
}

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

void MainFrame::ShowPreRendered() {
    HWND hwnd = m_hMainFrame ? m_hMainFrame : (HWND)GetHWND();
    BOOL cloaked = FALSE;
    if (hwnd) {
        BOOL cloakVal = TRUE;
        // 启用 DWM Cloak（DWMWA_CLOAK = 13），隐藏未画完的中间帧
        if (SUCCEEDED(::DwmSetWindowAttribute(hwnd, 13, &cloakVal, sizeof(cloakVal)))) {
            cloaked = TRUE;
        }
    }

    Show(true);
    Layout();
    // 在窗口已确立最终尺寸且仍受 DWM Cloak 保护时同步加载首屏内容，避免大文件因尺寸变化触发二次自动换行
    GetEventHandler()->ProcessPendingEvents();
    if (m_cardViewPanel) {
        m_cardViewPanel->GetEventHandler()->ProcessPendingEvents();
    }
    if (hwnd) {
        ::SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        ::RedrawWindow(hwnd, NULL, NULL,
                       RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME | RDW_UPDATENOW);
        if (cloaked) {
            BOOL uncloakVal = FALSE;
            ::DwmSetWindowAttribute(hwnd, 13, &uncloakVal, sizeof(uncloakVal));
        }
    }
    Raise();
}
static inline HttpActionContract::HttpActionResponse GetNoteResponseByUrl(sqlite3* db, const wxString& url) {
    const auto utf8Url = url.ToUTF8();
    const std::string urlStr(utf8Url.data() ? utf8Url.data() : "", utf8Url.length());
    const WebClipperNoteLookupResult lookup = QueryNoteByUrl(db, urlStr);
    return HttpActionContract::FormatGetByUrlResponse(
        lookup.found, lookup.error, lookup.title, lookup.content, lookup.message);
}
void MainFrame::OnHttpRequest(wxThreadEvent& event) {
    if (m_exiting || IsBeingDeleted()) return;
    NoteTask task = event.GetPayload<NoteTask>();

    sqlite3* db = GetMyAppInstance()->db;
    const auto actionUtf8 = task.action.ToUTF8();
    const std::string_view actionView(
        actionUtf8.data() ? actionUtf8.data() : "",
        actionUtf8.length());

    // 根据 action 分类处理业务逻辑
    switch (HttpActionContract::ParseAction(actionView)) {
    case HttpActionContract::HttpActionKind::GetByUrl: {
        // 从数据库读取逻辑,跳过treectrl的操作直接读取数据库
        const auto response = GetNoteResponseByUrl(db, task.url);
        if (m_server) {
            m_server->SendResponse(task.requestId, response.jsonBody, response.statusCode);
        }
        break;
    }
    case HttpActionContract::HttpActionKind::SaveByUrl: {
        // 写入到treectrl，调用treectrl的方法
        HttpActionContract::SaveNoteOutcome outcome = HttpActionContract::SaveNoteOutcome::DatabaseError;
        if (!m_tree) {
            outcome = HttpActionContract::SaveNoteOutcome::TreeUnavailable;
        } else if (m_tree->AddWebCollection(task.url, task.title, task.content)) {
            outcome = HttpActionContract::SaveNoteOutcome::Saved;
        }
        const auto response = HttpActionContract::FormatSaveByUrlResponse(outcome);
        if (m_server) {
            m_server->SendResponse(task.requestId, response.jsonBody, response.statusCode);
        }
        break;
    }
    case HttpActionContract::HttpActionKind::AppendToNote: {
        const int targetNoteID = m_tree ? m_tree->SwitchToWebCollectionNote() : -1;
        if (!HttpAppendGuard::CanScheduleAppend(m_tree != nullptr, targetNoteID)) {
            if (m_server) {
                const auto response = HttpActionContract::FormatAppendToNoteResponse(
                    HttpActionContract::AppendNoteOutcome::TargetNoteUnavailable);
                m_server->SendResponse(task.requestId, response.jsonBody, response.statusCode);
            }
            return;
        }
        //用CallAfter异步执行，按值捕获 task 和 targetNoteID 并校验窗口、编辑页及目标笔记状态
        CallAfter([this, task, targetNoteID]() {
            const HttpAppendGuard::AppendEligibilityState state{
                m_exiting,
                IsBeingDeleted(),
                m_scintilla != nullptr,
                m_simplebook != nullptr && m_simplebook->GetSelection() == ID_ScintillaPage,
                m_scintilla != nullptr && m_scintilla->GetReadOnly(),
                targetNoteID,
                m_currentNoteID,
            };
            if (HttpAppendGuard::CanAppendToActiveNote(state)) {
                m_scintilla->AppendText("\n----------------------------------------\n"
                    + task.title + "\n" + task.content
                );
                if (m_server) {
                    const auto response = HttpActionContract::FormatAppendToNoteResponse(
                        HttpActionContract::AppendNoteOutcome::Appended);
                    m_server->SendResponse(task.requestId, response.jsonBody, response.statusCode);
                }
            } else if (m_server) {
                const auto outcome = (m_currentNoteID != targetNoteID)
                    ? HttpActionContract::AppendNoteOutcome::TargetNoteMismatch
                    : HttpActionContract::AppendNoteOutcome::EditorUnavailable;
                const auto response = HttpActionContract::FormatAppendToNoteResponse(outcome);
                m_server->SendResponse(task.requestId, response.jsonBody, response.statusCode);
            }
        });
        break;
    }
    case HttpActionContract::HttpActionKind::Unknown:
    default: {
        if (m_server) {
            const auto response = HttpActionContract::FormatUnknownActionResponse();
            m_server->SendResponse(task.requestId, response.jsonBody, response.statusCode);
        }
        break;
    }
    }
}

bool MainFrame::StartServer(bool showErrorDialog) {
    if (!m_server) {
        m_enableNetServer = false;
        return false;
    }
    wxString htmlContent;

    HINSTANCE hInst = wxGetInstance();
    HRSRC hRes = ::FindResourceW(hInst, L"IDR_HTML_INDEX", MAKEINTRESOURCEW(23));

    if (hRes) {
        HGLOBAL hData = ::LoadResource(hInst, hRes);
        if (hData) {
            DWORD size = ::SizeofResource(hInst, hRes);
            const char* pData = (const char*)::LockResource(hData);
            htmlContent = wxString::FromUTF8(pData, size);
            _wxLogMessage(L"已资源加载 index.html");
        }
    } else {
        htmlContent = L"<html><body><h1>wxNotepad2 Server (Default)</h1></body></html>";
        _wxLogMessage(L"未找到外部 index.html，使用内置默认页面");
    }

    // 替换端口并确保已生成合法的 API Token（绝不将实时 Token 注入到未认证的 HTML 页面）
    int port = GetMyAppInstance()->GetPort();
    wxString portStr = wxString::Format("%d", port);
    htmlContent.Replace("{{APP_PORT}}", portStr);
    wxString tokenStr = GetMyAppInstance()->GetToken();
    if (!IsValidNetToken(tokenStr)) {
        tokenStr = GenerateRandomToken();
        GetMyAppInstance()->SetToken(tokenStr);
    }

    if (m_server->Start(port, htmlContent)) {
        _wxLogMessage(L"服务器已启动");
        SetStatusText(wxString::Format(L"网络服务已启动 (127.0.0.1:%d)", port), 0);
        return true;
    }
    m_enableNetServer = false;
    SetStatusText(wxString::Format(L"网络服务启动失败：端口 %d 可能已被占用", port), 0);
    if (showErrorDialog) {
        wxMessageBox(wxString::Format(L"网络服务启动失败，端口 %d 可能已被其他程序占用。", port),
                     L"网络服务错误", wxOK | wxICON_ERROR, this);
    }
    return false;
}

void MainFrame::OnRepairEncoding(wxCommandEvent& event) {
    if (!m_scintilla || m_scintilla->GetReadOnly()) return;
    auto str = m_scintilla->GetText();
    auto rawBytes = str.mb_str(wxConvISO8859_1);
    size_t rawLen = rawBytes.length();
    //size_t rawLen = strlen(rawBytes.data());
    if (!rawLen)return;
    int id = event.GetId();
    wxCSConv targetConv((wxFontEncoding)(id - MENU_ENCODING_BASE));
    wxString fixedContent(rawBytes, targetConv, rawLen);
    if (fixedContent.IsEmpty()) {
        SetStatusText(L"所选编码无法解码当前内容，未修改笔记", 0);
        return;
    }
    m_scintilla->Freeze();
    m_scintilla->SetText(fixedContent);
    m_scintilla->Thaw();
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

void MainFrame::OnQuit(wxCommandEvent& WXUNUSED(event)) {
    OnExit();
}

void MainFrame::OnAbout(wxCommandEvent& WXUNUSED(event)) {
    AboutDialog diag(this);
    diag.ShowModal();
}

void MainFrame::OnClose(wxCloseEvent& event) {
    if (m_closeToTray) {
        if (m_tree) {
            m_tree->CommitPendingLabelEdit();
        }
        FlushAutoSave(true);
        FlushPendingAccessTime();
        Hide();
        event.Veto();
    } else {
        OnExit();
    }
}

void MainFrame::OnSaveNote(wxCommandEvent& WXUNUSED(event)) {
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage || m_currentNoteID == -1) {
        return;
    }
    if (!m_scintilla || m_scintilla->GetReadOnly()) {
        return;
    }
    if (m_scintilla->GetModify() || m_scintilla->m_styleModified) {
        if (SaveNoteContent(m_currentNoteID)) {
            SetStatusText(L"已保存", 0);
        }
    } else {
        m_autoSaveTimer.Stop();
        SetStatusText(L"当前内容已是最新", 0);
    }
}

void MainFrame::OnCopyAll(wxCommandEvent& WXUNUSED(event)) {
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage || !m_scintilla) {
        return;
    }
    wxString text = m_scintilla->GetText();
    if (text.IsEmpty()) {
        SetStatusText(L"当前笔记为空", 0);
        return;
    }
    if (WriteClipboardUnicodeText(m_hMainFrame, text)) {
        SetStatusText(wxString::Format(L"已复制全文 (%zu 字符)", text.length()), 0);
    } else {
        SetStatusText(L"无法访问剪贴板", 0);
    }
}

void MainFrame::OnReplacePaste(wxCommandEvent& WXUNUSED(event)) {
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage || !m_scintilla) {
        return;
    }
    if (m_scintilla->GetReadOnly()) {
        SetStatusText(L"当前笔记为只读，无法粘贴", 0);
        return;
    }
    wxString clipText;
    ReadClipboardUnicodeText(m_hMainFrame, clipText);
    if (clipText.IsEmpty()) {
        SetStatusText(L"剪贴板中没有文本内容", 0);
        return;
    }
    m_scintilla->BeginUndoAction();
    m_scintilla->SetTargetRange(0, m_scintilla->GetTextLength());
    m_scintilla->ReplaceTarget(clipText);
    m_scintilla->GotoPos(m_scintilla->GetTextLength());
    m_scintilla->EnsureCaretVisible();
    m_scintilla->EndUndoAction();
    m_scintilla->SetFocus();
    SetStatusText(wxString::Format(L"已覆盖粘贴 (%zu 字符)", clipText.length()), 0);
}

void MainFrame::OnCopyAsFile(const wxString& ext) {
    if (!m_tree) {
        return;
    }
    wxTreeItemId targetItem = m_tree->GetMenuActionTarget();
    if (!targetItem.IsOk() || !m_tree->IsTreeItemAlive(targetItem)) {
        return;
    }
    const int targetType = m_tree->GetTreeItemType(targetItem);
    auto* targetData = static_cast<MyTreeItemData*>(m_tree->GetItemData(targetItem));
    if (!targetData || !CardMenuActionHelper::IsNoteActionTarget(
            targetType,
            targetData->IsFolder(),
            targetData->GetID(),
            targetData->GetNoteID(),
            MyTreeCtrl::FolderItemID,
            MyTreeCtrl::WebCollectionItemID)) {
        return;
    }

    const bool useActiveEditor = CardMenuActionHelper::ShouldReadNoteFromActiveEditor(
        m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage,
        m_scintilla != nullptr,
        targetItem == m_tree->GetSelection());

    wxString text;
    if (useActiveEditor) {
        text = m_scintilla->GetText();
    } else {
        sqlite3* db = GetMyAppInstance()->db;
        if (!db) {
            return;
        }
        text = m_tree->GetNoteContentTextOnly(db, targetItem);
    }

    if (text.IsEmpty()) {
        SetStatusText(L"当前笔记内容为空，未生成文件", 0);
        return;
    }

    wxString noteTitle = targetData->GetName();
    if (noteTitle.IsEmpty()) {
        noteTitle = m_tree->GetItemText(targetItem);
        if (noteTitle.EndsWith(L"*")) {
            noteTitle.RemoveLast(1);
        }
    }

    wxString fileName;
    size_t byteCount = 0;
    if (CopyTextAsFileToClipboard(m_hMainFrame, noteTitle, ext, text, fileName, byteCount)) {
        wxString sizeStr = (byteCount >= 1024)
            ? wxString::Format(L"%.1f KB", byteCount / 1024.0)
            : wxString::Format(L"%zu 字节", byteCount);
        SetStatusText(wxString::Format(L"已复制为文件：%s（%s）", fileName, sizeStr), 0);
    } else {
        SetStatusText(L"复制为文件失败：无法写入临时文件或访问剪贴板", 0);
    }
}

void MainFrame::OnNewNoteFromClipboard(wxCommandEvent& WXUNUSED(event)) {
    if (!m_tree) return;
    wxString clipText;
    ReadClipboardUnicodeText(m_hMainFrame, clipText);
    if (clipText.IsEmpty()) {
        SetStatusText(L"剪贴板中没有文本内容", 0);
        return;
    }

    // 提取第一个非空行前 20 字作为默认标题
    wxString title;
    wxString normalized = clipText;
    normalized.Replace("\r\n", "\n");
    normalized.Replace("\r", "\n");
    wxArrayString lines = wxSplit(normalized, '\n', '\0');
    for (const auto& line : lines) {
        wxString trimmed = line;
        trimmed.Trim(true).Trim(false);
        if (!trimmed.IsEmpty()) {
            if (trimmed.length() > 20) {
                trimmed = trimmed.Left(20);
            }
            title = SanitizeName(trimmed);
            break;
        }
    }
    if (title.IsEmpty()) {
        title = L"剪贴板笔记";
    }

    if (m_tree->CreateNoteWithContent(title, clipText, false)) {
        CallAfter([this, title]() {
            if (m_scintilla && m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage) {
                m_scintilla->SetFocus();
            }
            SetStatusText(L"已从剪贴板创建笔记：" + title, 0);
        });
    }
}

void MainFrame::OnToggleTree(wxCommandEvent& WXUNUSED(event)) {
    if (!m_splitter || !m_tree || !m_simplebook) return;
    if (m_treeVisible) {
        int pos = m_splitter->GetSashPosition();
        if (pos >= FromDIP(40)) {
            m_savedSplitterPos = pos;
        }
        m_splitter->Unsplit(m_tree);
        m_treeVisible = false;
        if (m_scintilla && m_simplebook->GetSelection() == ID_ScintillaPage) {
            m_scintilla->SetFocus();
        }
    } else {
        int restorePos = (m_savedSplitterPos >= FromDIP(40)) ? m_savedSplitterPos : FromDIP(240);
        m_splitter->SplitVertically(m_tree, m_simplebook, restorePos);
        m_treeVisible = true;
    }
    if (wxToolBar* tb = GetToolBar()) {
        tb->ToggleTool(MENU_TOGGLE_TREE, m_treeVisible);
    }
}

void MainFrame::TouchNoteAccessTime(int noteID) {
    if (noteID <= 0) return;
    sqlite3* db = GetMyAppInstance()->db;
    NoteReadHelper::TouchNoteAccessTime(db, noteID);
}

void MainFrame::ScheduleTouchNoteAccessTime(int noteID) {
    if (noteID <= 0) return;
    m_accessTimeDebouncer.Schedule(noteID);
    m_accessTimeTimer.Start(NoteReadHelper::kDefaultAccessTimeDebounceMs, wxTIMER_ONE_SHOT);
}

void MainFrame::FlushPendingAccessTime() {
    m_accessTimeTimer.Stop();
    sqlite3* db = GetMyAppInstance()->db;
    m_accessTimeDebouncer.Flush(db);
}

void MainFrame::CancelPendingAccessTime(int noteID) {
    if (m_accessTimeDebouncer.ClearIfMatches(noteID)) {
        m_accessTimeTimer.Stop();
    }
}

void MainFrame::OnAccessTimeTimer(wxTimerEvent& WXUNUSED(event)) {
    FlushPendingAccessTime();
}

void MainFrame::SetPendingSearchJump(const wxString& query, int pathId) {
    m_pendingSearchQuery = query;
    m_pendingSearchPathId = pathId;
}

void MainFrame::OnShowNoteContent(ShowNoteContentEvent& event) {
    if (m_exiting || IsBeingDeleted() || !m_tree || !m_scintilla) {
        return;
    }
    if (event.GetGeneration() != m_tree->GetSelectionGeneration()) {
        return;
    }
    auto payload = event.GetPayload();
    if (!payload) {
        return;
    }
    ResetAutoSaveSession();
    m_scintilla->LoadContent(payload->content, payload->indicatorState, payload->styleData);
    if (m_findBar) {
        m_findBar->OnDocumentChanged();
    }
    bool isTrashed = (payload->itemType == MyTreeCtrl::TrashItemID);
    if (!payload->isFolder && payload->noteID != -1 &&
        (payload->itemType == MyTreeCtrl::FolderItemID ||
         payload->itemType == MyTreeCtrl::WebCollectionItemID)) {
        m_currentNoteID = payload->noteID;
        m_currentPathID = payload->pathID;
        ScheduleTouchNoteAccessTime(m_currentNoteID);
    } else {
        m_currentPathID = -1;
    }
    UpdateTrashBanner(isTrashed);
    RefreshBacklinks();
    m_outlineNeedUpdate = true;
    RefreshOutlineChoice();

    if (!m_pendingSearchQuery.IsEmpty()) {
        const bool targetMatches = (m_pendingSearchPathId <= 0 || payload->pathID == m_pendingSearchPathId);
        wxString pendingQuery = std::move(m_pendingSearchQuery);
        m_pendingSearchQuery.Clear();
        m_pendingSearchPathId = -1;
        if (targetMatches && m_findBar) {
            m_findBar->OpenAndJumpToFirstMatch(pendingQuery);
        }
    }
}

void MainFrame::OnNoteHistory(wxCommandEvent& WXUNUSED(event)) {
    if (m_exiting || IsBeingDeleted()) return;
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage || m_currentNoteID == -1 || !m_scintilla) {
        return;
    }

    sqlite3* db = GetMyAppInstance()->db;
    if (!db) return;

    wxString noteTitle;
    int noteState = 0;
    wxTreeItemId selItem;
    if (m_tree) {
        selItem = m_tree->GetSelection();
        if (selItem.IsOk()) {
            auto selData = static_cast<MyTreeItemData*>(m_tree->GetItemData(selItem));
            if (selData) {
                noteTitle = selData->GetName();
                int type = m_tree->GetTreeItemType(selItem);
                noteState = (selData->GetStateIcon() << 1) | (type == MyTreeCtrl::TrashItemID ? 1 : 0);
            }
            if (noteTitle.IsEmpty()) {
                noteTitle = m_tree->GetItemText(selItem);
                if (noteTitle.EndsWith(L"*")) {
                    noteTitle.RemoveLast(1);
                }
            }
        }
    }

    const bool isReadOnly = m_scintilla->GetReadOnly();
    const int targetNoteId = m_currentNoteID;
    NoteHistoryDialog dlg(this, db, targetNoteId, noteTitle, isReadOnly);
    if (dlg.ShowModal() != wxID_OK || m_exiting || IsBeingDeleted()) {
        return;
    }

    const int64_t selectedRevisionId = dlg.GetSelectedRevisionId();
    if (selectedRevisionId <= 0 || isReadOnly || m_currentNoteID != targetNoteId) {
        return;
    }

    // 捕获当前编辑器中的内容和样式作为恢复前的安全快照
    wxString currentText = m_scintilla->GetValue();
    wxScopedCharBuffer utf8Buf = currentText.ToUTF8();
    const std::string currentContentUtf8(
        utf8Buf.data() ? utf8Buf.data() : "",
        utf8Buf.data() ? utf8Buf.length() : 0);
    std::vector<uint32_t> currentStyles;
    m_scintilla->GetStyleData(currentStyles);
    const std::vector<unsigned char> currentStyleBlob = EncodeStyleBlob(currentStyles);

    NoteRevision::NoteRevisionRecord restored;
    if (!NoteRevision::RestoreRevision(
            db,
            targetNoteId,
            selectedRevisionId,
            currentContentUtf8,
            currentStyleBlob,
            m_revisionConfig,
            restored)) {
        wxMessageBox(L"恢复历史版本失败，请稍后重试。", L"恢复失败", wxOK | wxICON_ERROR, this);
        return;
    }

    m_autoSaveTimer.Stop();
    wxString restoredText = wxString::FromUTF8(restored.content.data(), restored.content.size());
    std::vector<uint32_t> restoredStyles;
    if (!restored.styleData.empty()) {
        DecodeStyleBlob(restored.styleData.data(), restored.styleData.size(), restoredStyles);
    }
    m_scintilla->LoadContent(restoredText, noteState, restoredStyles);
    if (m_findBar) {
        m_findBar->OnDocumentChanged();
    }

    if (m_tree && selItem.IsOk()) {
        auto selData = static_cast<MyTreeItemData*>(m_tree->GetItemData(selItem));
        if (selData && selData->GetNoteID() == targetNoteId) {
            wxString name = m_tree->GetItemText(selItem);
            if (name.EndsWith(L"*")) {
                name.RemoveLast(1);
                m_tree->SetItemText(selItem, name);
            }
        }
    }

    RefreshBacklinks();
    m_outlineNeedUpdate = true;
    RefreshOutlineChoice();
    m_scintilla->SetFocus();
    SetStatusText(L"已恢复历史版本（当前内容已自动保存为历史快照）", 0);
}

void MainFrame::RefreshBacklinks() {
    if (!m_backlinksPanel) {
        return;
    }
    if (m_currentPathID <= 0 || !m_tree) {
        m_backlinksPanel->ClearBacklinks();
        return;
    }
    auto* app = GetMyAppInstance();
    if (!app || !app->db) {
        m_backlinksPanel->ClearBacklinks();
        return;
    }

    wxString activeTitle;
    auto it = m_tree->m_idToItem.find(m_currentPathID);
    if (it != m_tree->m_idToItem.end() && it->second.IsOk()) {
        if (auto* data = static_cast<MyTreeItemData*>(m_tree->GetItemData(it->second))) {
            activeTitle = data->GetName();
        }
    }
    std::string activeTitleUtf8 = WxStringToUtf8StdString(activeTitle);
    auto backlinks = NoteLinkDb::QueryBacklinksForNote(app->db, m_currentPathID, activeTitleUtf8);
    m_backlinksPanel->SetBacklinks(std::move(backlinks));
}

bool MainFrame::NavigateToNoteById(int pathId) {
    if (m_exiting || IsBeingDeleted() || !m_tree || pathId <= 0) {
        return false;
    }
    m_tree->CommitPendingLabelEdit();
    FlushAutoSave();
    if (!m_tree->SelectNoteById(pathId)) {
        return false;
    }
    CallAfter([this]() {
        if (m_exiting || IsBeingDeleted()) {
            return;
        }
        if (m_scintilla && m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage) {
            m_scintilla->SetFocus();
        }
    });
    return true;
}

void MainFrame::NavigateToNoteLink(const wxString& rawLink) {
    if (m_exiting || IsBeingDeleted() || !m_tree) {
        return;
    }
    std::string tokenUtf8 = WxStringToUtf8StdString(rawLink);
    auto parsed = NoteLinkHelper::ParseSingleNoteLink(tokenUtf8);
    if (!parsed.has_value()) {
        return;
    }

    if (parsed->kind == NoteLinkHelper::NoteLinkKind::NoteUri) {
        if (!NavigateToNoteById(parsed->targetPathId)) {
            wxMessageBox(
                wxString::Format(L"未找到目标笔记 (note://%d)，可能已被删除或位于回收站中。", parsed->targetPathId),
                L"打开笔记链接",
                wxOK | wxICON_INFORMATION,
                this);
        }
        return;
    }

    wxString targetTitle = wxString::FromUTF8(parsed->targetTitle.data(), parsed->targetTitle.size());
    if (targetTitle.IsEmpty()) {
        return;
    }

    auto entries = m_tree->CollectQuickSwitchEntries(0);
    std::vector<QuickSwitchEntry> exactMatches;
    std::vector<QuickSwitchEntry> foldedMatches;
    std::u32string foldedTarget = QuickSwitchMatcher::DecodeUtf8AndFold(parsed->targetTitle);

    for (const auto& entry : entries) {
        if (entry.title == targetTitle) {
            exactMatches.push_back(entry);
        } else if (QuickSwitchMatcher::DecodeUtf8AndFold(WxStringToUtf8StdString(entry.title)) == foldedTarget) {
            foldedMatches.push_back(entry);
        }
    }

    const auto& matches = !exactMatches.empty() ? exactMatches : foldedMatches;
    if (matches.size() == 1) {
        NavigateToNoteById(matches[0].pathId);
        return;
    }

    if (matches.size() > 1) {
        NoteLinkDisambiguationDialog dlg(this, targetTitle, matches);
        if (dlg.ShowModal() == wxID_OK && !m_exiting && !IsBeingDeleted()) {
            int chosenId = dlg.GetSelectedPathId();
            if (chosenId > 0) {
                NavigateToNoteById(chosenId);
            }
        }
        return;
    }

    int answer = wxMessageBox(
        wxString::Format(L"未找到名为 \"%s\" 的笔记。\n是否创建该笔记并打开？", targetTitle),
        L"创建链接目标笔记",
        wxYES_NO | wxICON_QUESTION,
        this);
    if (answer == wxYES && !m_exiting && !IsBeingDeleted()) {
        FlushAutoSave();
        if (m_tree->CreateNoteWithContent(targetTitle, wxEmptyString, false)) {
            RefreshBacklinks();
            CallAfter([this]() {
                if (!m_exiting && !IsBeingDeleted() && m_scintilla &&
                    m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage) {
                    m_scintilla->SetFocus();
                }
            });
        }
    }
}

void MainFrame::OnCopyNoteLink(bool asWikiLink) {
    if (!m_tree) {
        return;
    }
    wxTreeItemId targetItem = m_tree->GetMenuActionTarget();
    if (!targetItem.IsOk() || !m_tree->IsTreeItemAlive(targetItem)) {
        return;
    }
    const int targetType = m_tree->GetTreeItemType(targetItem);
    auto* data = static_cast<MyTreeItemData*>(m_tree->GetItemData(targetItem));
    if (!data || !CardMenuActionHelper::IsNoteActionTarget(
            targetType,
            data->IsFolder(),
            data->GetID(),
            data->GetNoteID(),
            MyTreeCtrl::FolderItemID,
            MyTreeCtrl::WebCollectionItemID)) {
        return;
    }

    wxString linkText = asWikiLink
        ? wxString::Format(L"[[%s]]", data->GetName())
        : wxString::Format(L"note://%d", data->GetID());

    if (WriteClipboardUnicodeText((HWND)GetHWND(), linkText)) {
        SetStatusText(L"已复制链接: " + linkText, 0);
    }
}

void MainFrame::OnEditTags(wxCommandEvent& event) {
    if (!m_tree) {
        return;
    }
    wxTreeItemId targetItem = m_tree->GetMenuActionTarget();
    if (!targetItem.IsOk() || !m_tree->IsTreeItemAlive(targetItem)) return;
    int type = m_tree->GetTreeItemType(targetItem);
    MyTreeItemData* data = static_cast<MyTreeItemData*>(this->m_tree->GetItemData(targetItem));
    if (!data || !CardMenuActionHelper::IsEditableNoteTarget(
            type,
            data->IsFolder(),
            data->GetID(),
            data->GetNoteID(),
            data->GetStateIcon(),
            MyTreeCtrl::FolderItemID,
            MyTreeCtrl::WebCollectionItemID)) {
        return;
    }

    sqlite3* db = GetMyAppInstance()->db;
    auto currentTaglist = m_tree->GetNoteTagList(db, data->GetID());
    TagDialog tagDialog(this, currentTaglist, m_tree->m_TagsList);
    if (tagDialog.ShowModal() == wxID_OK && !m_exiting && !IsBeingDeleted()) {
        if (!targetItem.IsOk() || !m_tree->IsTreeItemAlive(targetItem)) {
            return;
        }
        int postType = m_tree->GetTreeItemType(targetItem);
        auto* postData = static_cast<MyTreeItemData*>(this->m_tree->GetItemData(targetItem));
        if (!postData || !CardMenuActionHelper::IsEditableNoteTarget(
                postType,
                postData->IsFolder(),
                postData->GetID(),
                postData->GetNoteID(),
                postData->GetStateIcon(),
                MyTreeCtrl::FolderItemID,
                MyTreeCtrl::WebCollectionItemID)) {
            return;
        }
        const auto* deletedIds = tagDialog.GetDeletedTagIds();
        m_tree->ApplyNoteTagChanges(targetItem, tagDialog.GetNewTagsString(),
            deletedIds ? *deletedIds : std::vector<int>{});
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

FontStylePanel::FontStylePanel(MainFrame* parent, wxSize size) :wxPopupTransientWindow((wxWindow*)parent), m_parent(parent), iconSize(size) {
    bool isDark = GetMyAppInstance()->GetDarkMode();
    m_mainPanel = new wxPanel(this);
    wxGridSizer* sizer = new wxGridSizer(3, 4, 2, 2);
    wxConfigBase* config = wxConfigBase::Get();
    auto ToolbariconSize = config->ReadLong("Toolbar/IconSize", 32);
    if (ToolbariconSize < 16 || ToolbariconSize>256)ToolbariconSize = 32;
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
