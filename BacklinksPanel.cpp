#include "pch.h"
#include "BacklinksPanel.h"
#include "ThemeColours.h"

#include <algorithm>
#include <uxtheme.h>
#include <wx/control.h>

BacklinksListBox::BacklinksListBox(wxWindow* parent, const std::vector<NoteLinkDb::BacklinkItem>* items)
    : wxVListBox(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
      m_items(items) {
    m_titleFont = GetFont().Bold();
    m_metaFont = GetFont();
    int lineH = std::max(GetCharHeight(), FromDIP(16));
    m_rowHeight = std::max(FromDIP(42), lineH * 2 + FromDIP(10));
}

void BacklinksListBox::ApplyTheme(bool isDark) {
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

wxCoord BacklinksListBox::OnMeasureItem(size_t) const {
    return m_rowHeight;
}

void BacklinksListBox::OnDrawBackground(wxDC& dc, const wxRect& rect, size_t n) const {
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

void BacklinksListBox::OnDrawItem(wxDC& dc, const wxRect& rect, size_t n) const {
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

BacklinksPanel::BacklinksPanel(wxWindow* parent, std::function<void(int)> onSelectNote)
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

void BacklinksPanel::SetBacklinks(std::vector<NoteLinkDb::BacklinkItem> items) {
    m_items = std::move(items);
    if (m_listBox) {
        m_listBox->SetItemCount(m_items.size());
        m_listBox->SetSelection(wxNOT_FOUND);
        m_listBox->Refresh();
    }
    UpdateHeaderLabel();
    UpdateBodyVisibility();
}

void BacklinksPanel::ClearBacklinks() {
    SetBacklinks({});
}

void BacklinksPanel::SetExpanded(bool expanded) {
    m_expanded = expanded;
    UpdateHeaderLabel();
    UpdateBodyVisibility();
}

bool BacklinksPanel::IsExpanded() const {
    return m_expanded;
}

void BacklinksPanel::ApplyTheme(bool isDark) {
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

void BacklinksPanel::UpdateHeaderLabel() {
    if (!m_toggleBtn) return;
    wxString arrow = m_expanded ? L"▾" : L"▸";
    m_toggleBtn->SetLabel(wxString::Format(L"%s 反向链接 (%zu)", arrow, m_items.size()));
}

void BacklinksPanel::UpdateBodyVisibility() {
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

void BacklinksPanel::OpenSelectedBacklink() {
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
