#pragma once

#include <wx/bmpbndl.h>
#include <wx/bmpbuttn.h>
#include <wx/gdicmn.h>
#include <wx/panel.h>
#include <wx/popupwin.h>

class MainFrame;

class FontStylePanel : public wxPopupTransientWindow {
public:
    FontStylePanel(MainFrame* parent, wxSize size);
    void ApplyTheme(bool isDark, bool updateBitmaps = true);

private:
    wxBitmapBundle BuildStyleBundle(int index, bool isDark) const;
    wxSize iconSize;
    wxSize m_svgSize;
    MainFrame* m_parent;
    wxPanel* m_mainPanel = nullptr;
    wxBitmapButton* m_buttons[11] = { nullptr };
};
