#pragma once

#include <cstddef>
#include <wx/panel.h>

using wxCoord = int;

class wxDC {};
class wxRect {};

class wxVListBox : public wxWindow {
public:
    ~wxVListBox() override = default;

protected:
    virtual void OnDrawItem(wxDC& dc, const wxRect& rect, size_t n) const = 0;
    virtual void OnDrawBackground(wxDC&, const wxRect&, size_t) const {}
    virtual wxCoord OnMeasureItem(size_t n) const = 0;
};
