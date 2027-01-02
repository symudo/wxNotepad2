#include "pch.h"

#include "WikiLinkPopup.h"
#include "App.h"
#include "ThemeColours.h"
#include "WxStringHelper.h"
#include <wx/dcbuffer.h>
#include <algorithm>

WikiLinkPopup::WikiLinkPopup(wxWindow* parent, std::function<void(const wxString&)> onAccept)
    : wxPopupWindow(parent, wxBORDER_SIMPLE), m_onAccept(std::move(onAccept)) {
    m_panel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxFULL_REPAINT_ON_RESIZE);
    m_panel->SetBackgroundStyle(wxBG_STYLE_PAINT);

    wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(m_panel, 1, wxEXPAND);
    SetSizer(sizer);

    m_titleFont = m_panel->GetFont().Bold();
    m_pathFont = m_panel->GetFont();
    int lineH = std::max(m_panel->GetCharHeight(), FromDIP(16));
    m_rowHeight = std::max(FromDIP(40), lineH * 2 + FromDIP(10));

    m_panel->Bind(wxEVT_PAINT, &WikiLinkPopup::OnPaint, this);
    m_panel->Bind(wxEVT_LEFT_DOWN, &WikiLinkPopup::OnLeftDown, this);
    m_panel->Bind(wxEVT_MOTION, &WikiLinkPopup::OnMouseMotion, this);
    m_panel->Bind(wxEVT_MOUSEWHEEL, &WikiLinkPopup::OnMouseWheel, this);

    ApplyTheme(GetMyAppInstance()->GetDarkMode());
}

void WikiLinkPopup::ApplyTheme(bool isDark) {
    m_isDark = isDark;
    wxColour bg = m_isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgBase;
    SetBackgroundColour(bg);
    if (m_panel) {
        m_panel->SetBackgroundColour(bg);
        m_panel->Refresh();
    }
}

void WikiLinkPopup::SetEntries(std::vector<QuickSwitchEntry> entries) {
    m_entries = std::move(entries);
    std::vector<QuickSwitchCandidate> candidates;
    candidates.reserve(m_entries.size());
    for (const auto& entry : m_entries) {
        QuickSwitchCandidate cand;
        cand.pathId = entry.pathId;
        cand.title = WxStringToUtf8StdString(entry.title);
        cand.breadcrumb = WxStringToUtf8StdString(entry.breadcrumb);
        cand.recentRank = entry.recentRank;
        candidates.push_back(std::move(cand));
    }
    m_preparedIndex = QuickSwitchMatcher::PrepareQuickSwitchCandidates(candidates);
}

bool WikiLinkPopup::UpdateFilter(const std::string& queryUtf8) {
    auto matches = QuickSwitchMatcher::FilterQuickSwitchCandidates(m_preparedIndex, queryUtf8);
    m_filteredIndices.clear();
    m_filteredIndices.reserve(matches.size());
    for (const auto& m : matches) {
        if (m.index < m_entries.size()) {
            m_filteredIndices.push_back(m.index);
        }
    }
    m_selected = m_filteredIndices.empty() ? -1 : 0;
    m_scrollOffset = 0;

    if (m_filteredIndices.empty()) {
        Hide();
        return false;
    }

    const int visibleRows = std::min<int>(static_cast<int>(m_filteredIndices.size()), kMaxVisibleRows);
    const int popupWidth = FromDIP(340);
    const int popupHeight = visibleRows * m_rowHeight + FromDIP(4);
    SetClientSize(wxSize(popupWidth, popupHeight));
    if (m_panel) {
        m_panel->SetSize(GetClientSize());
        m_panel->Refresh();
    }
    return true;
}

void WikiLinkPopup::MoveSelection(int delta) {
    if (m_filteredIndices.empty()) {
        return;
    }
    int count = static_cast<int>(m_filteredIndices.size());
    if (m_selected < 0) {
        m_selected = 0;
    } else {
        m_selected = std::clamp(m_selected + delta, 0, count - 1);
    }
    EnsureSelectedVisible();
    if (m_panel) {
        m_panel->Refresh();
    }
}

bool WikiLinkPopup::HasSelection() const {
    return m_selected >= 0 && static_cast<size_t>(m_selected) < m_filteredIndices.size();
}

wxString WikiLinkPopup::GetSelectedTitle() const {
    if (!HasSelection()) {
        return wxEmptyString;
    }
    size_t idx = m_filteredIndices[static_cast<size_t>(m_selected)];
    return (idx < m_entries.size()) ? m_entries[idx].title : wxString();
}

bool WikiLinkPopup::ContainsScreenPoint(const wxPoint& screenPt) const {
    return IsShown() && GetScreenRect().Contains(screenPt);
}

void WikiLinkPopup::EnsureSelectedVisible() {
    if (m_selected < 0) {
        return;
    }
    const int visibleRows = std::min<int>(static_cast<int>(m_filteredIndices.size()), kMaxVisibleRows);
    if (m_selected < m_scrollOffset) {
        m_scrollOffset = m_selected;
    } else if (m_selected >= m_scrollOffset + visibleRows) {
        m_scrollOffset = m_selected - visibleRows + 1;
    }
    int maxScroll = std::max(0, static_cast<int>(m_filteredIndices.size()) - visibleRows);
    m_scrollOffset = std::clamp(m_scrollOffset, 0, maxScroll);
}

void WikiLinkPopup::OnPaint(wxPaintEvent&) {
    wxAutoBufferedPaintDC dc(m_panel);
    const wxSize sz = m_panel->GetClientSize();
    const wxColour baseBg = m_isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgBase;
    const wxColour selBg = m_isDark ? ThemeColours::DarkSelection : ThemeColours::LightSelection;
    const wxColour sepCol = m_isDark ? wxColour(0x33, 0x33, 0x38) : wxColour(0xEC, 0xEC, 0xEC);

    dc.SetBrush(wxBrush(baseBg));
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.DrawRectangle(0, 0, sz.x, sz.y);

    const int visibleRows = std::min<int>(static_cast<int>(m_filteredIndices.size()) - m_scrollOffset, kMaxVisibleRows);
    const int padX = FromDIP(8);
    const int padY = FromDIP(4);
    const int availW = std::max(0, sz.x - padX * 2);

    for (int row = 0; row < visibleRows; ++row) {
        int itemIdx = m_scrollOffset + row;
        if (itemIdx < 0 || static_cast<size_t>(itemIdx) >= m_filteredIndices.size()) {
            break;
        }
        const QuickSwitchEntry& entry = m_entries[m_filteredIndices[static_cast<size_t>(itemIdx)]];
        wxRect rect(0, row * m_rowHeight, sz.x, m_rowHeight);
        bool selected = (itemIdx == m_selected);

        dc.SetBrush(wxBrush(selected ? selBg : baseBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(rect);

        dc.SetPen(wxPen(sepCol, 1));
        dc.DrawLine(rect.GetLeft(), rect.GetBottom(), rect.GetRight(), rect.GetBottom());

        wxColour titleFg = (selected && m_isDark)
            ? *wxWHITE
            : (m_isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary);
        wxColour pathFg = (selected && m_isDark)
            ? wxColour(0xC8, 0xDC, 0xF0)
            : (m_isDark ? ThemeColours::DarkTextSecondary : ThemeColours::LightTextSecondary);

        dc.SetFont(m_titleFont);
        dc.SetTextForeground(titleFg);
        wxString titleText = wxControl::Ellipsize(entry.title, dc, wxELLIPSIZE_END, availW);
        int titleH = dc.GetCharHeight();

        if (entry.breadcrumb.IsEmpty()) {
            int y = rect.y + std::max(0, (rect.height - titleH) / 2);
            dc.DrawText(titleText, rect.x + padX, y);
        } else {
            dc.DrawText(titleText, rect.x + padX, rect.y + padY);
            dc.SetFont(m_pathFont);
            dc.SetTextForeground(pathFg);
            wxString pathText = wxControl::Ellipsize(entry.breadcrumb, dc, wxELLIPSIZE_START, availW);
            dc.DrawText(pathText, rect.x + padX, rect.y + padY + titleH + FromDIP(2));
        }
    }
}

void WikiLinkPopup::OnMouseMotion(wxMouseEvent& event) {
    if (m_rowHeight <= 0 || m_filteredIndices.empty()) {
        return;
    }
    int row = event.GetPosition().y / m_rowHeight;
    int idx = m_scrollOffset + row;
    if (idx >= 0 && static_cast<size_t>(idx) < m_filteredIndices.size() && idx != m_selected) {
        m_selected = idx;
        m_panel->Refresh();
    }
}

void WikiLinkPopup::OnLeftDown(wxMouseEvent& event) {
    if (m_rowHeight <= 0 || m_filteredIndices.empty()) {
        return;
    }
    int row = event.GetPosition().y / m_rowHeight;
    int idx = m_scrollOffset + row;
    if (idx >= 0 && static_cast<size_t>(idx) < m_filteredIndices.size()) {
        m_selected = idx;
        wxString chosen = GetSelectedTitle();
        Hide();
        if (m_onAccept && !chosen.IsEmpty()) {
            m_onAccept(chosen);
        }
    }
}

void WikiLinkPopup::OnMouseWheel(wxMouseEvent& event) {
    if (m_filteredIndices.size() <= static_cast<size_t>(kMaxVisibleRows)) {
        return;
    }
    int delta = (event.GetWheelRotation() > 0) ? -1 : 1;
    int maxScroll = static_cast<int>(m_filteredIndices.size()) - kMaxVisibleRows;
    m_scrollOffset = std::clamp(m_scrollOffset + delta, 0, std::max(0, maxScroll));
    m_panel->Refresh();
}
