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
    virtual void OnDrawItem(wxDC&, const wxRect&, size_t) const {}
    virtual void OnDrawBackground(wxDC&, const wxRect&, size_t) const {}
    virtual wxCoord OnMeasureItem(size_t) const { return 0; }
};
