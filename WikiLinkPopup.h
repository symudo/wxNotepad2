#pragma once
#include "pch.h"
#include "MyTreeCtrl.h"
#include "QuickSwitchMatcher.h"
#include <functional>
#include <string>
#include <vector>

class WikiLinkPopup : public wxPopupWindow {
public:
    WikiLinkPopup(wxWindow* parent, std::function<void(const wxString&)> onAccept);

    void ApplyTheme(bool isDark);
    void SetEntries(std::vector<QuickSwitchEntry> entries);
    bool UpdateFilter(const std::string& queryUtf8);
    void MoveSelection(int delta);
    bool HasSelection() const;
    wxString GetSelectedTitle() const;
    bool ContainsScreenPoint(const wxPoint& screenPt) const;

private:
    static constexpr int kMaxVisibleRows = 7;

    void EnsureSelectedVisible();
    void OnPaint(wxPaintEvent& event);
    void OnMouseMotion(wxMouseEvent& event);
    void OnLeftDown(wxMouseEvent& event);
    void OnMouseWheel(wxMouseEvent& event);

    wxPanel* m_panel = nullptr;
    std::function<void(const wxString&)> m_onAccept;
    std::vector<QuickSwitchEntry> m_entries;
    QuickSwitchMatcher::PreparedIndex m_preparedIndex;
    std::vector<size_t> m_filteredIndices;
    wxFont m_titleFont;
    wxFont m_pathFont;
    int m_rowHeight = 40;
    int m_selected = -1;
    int m_scrollOffset = 0;
    bool m_isDark = false;
};
