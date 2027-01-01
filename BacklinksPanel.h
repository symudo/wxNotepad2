#pragma once

#include "NoteLinkDb.h"

#include <functional>
#include <vector>
#include <wx/button.h>
#include <wx/dc.h>
#include <wx/font.h>
#include <wx/panel.h>
#include <wx/stattext.h>
#include <wx/vlbox.h>

class BacklinksListBox : public wxVListBox {
public:
    BacklinksListBox(wxWindow* parent, const std::vector<NoteLinkDb::BacklinkItem>* items);

    void ApplyTheme(bool isDark);

protected:
    wxCoord OnMeasureItem(size_t) const override;
    void OnDrawBackground(wxDC& dc, const wxRect& rect, size_t n) const override;
    void OnDrawItem(wxDC& dc, const wxRect& rect, size_t n) const override;

private:
    const std::vector<NoteLinkDb::BacklinkItem>* m_items = nullptr;
    wxFont m_titleFont;
    wxFont m_metaFont;
    int m_rowHeight = 42;
    bool m_isDark = false;
};

class BacklinksPanel : public wxPanel {
public:
    BacklinksPanel(wxWindow* parent, std::function<void(int)> onSelectNote);

    void SetBacklinks(std::vector<NoteLinkDb::BacklinkItem> items);
    void ClearBacklinks();
    void SetExpanded(bool expanded);
    bool IsExpanded() const;
    void ApplyTheme(bool isDark);

private:
    void UpdateHeaderLabel();
    void UpdateBodyVisibility();
    void OpenSelectedBacklink();

    std::function<void(int)> m_onSelectNote;
    std::vector<NoteLinkDb::BacklinkItem> m_items;
    wxPanel* m_headerPanel = nullptr;
    wxButton* m_toggleBtn = nullptr;
    wxPanel* m_bodyPanel = nullptr;
    BacklinksListBox* m_listBox = nullptr;
    wxStaticText* m_emptyLabel = nullptr;
    bool m_expanded = true;
};
