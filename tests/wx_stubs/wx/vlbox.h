#pragma once

#include <cstddef>
#include <wx/panel.h>

using wxCoord = int;

class wxDC {};
class wxRect {};

class wxVListBox : public wxWindow {
public:
    virtual ~wxVListBox() = default;

protected:
    virtual void OnDrawItem(wxDC& dc, const wxRect& rect, size_t n) const = 0;
    virtual void OnDrawBackground(wxDC& dc, const wxRect& rect, size_t n) const {
        (void)dc;
        (void)rect;
        (void)n;
    }
    virtual wxCoord OnMeasureItem(size_t n) const = 0;
};
