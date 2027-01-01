#pragma once

#include <cstddef>
#include "panel.h"

using wxCoord = int;
class wxDC {};
class wxRect {};

class wxVListBox : public wxWindow {
public:
    virtual ~wxVListBox() = default;

protected:
    virtual void OnDrawItem(wxDC&, const wxRect&, size_t) const = 0;
    virtual void OnDrawBackground(wxDC&, const wxRect&, size_t) const {}
    virtual wxCoord OnMeasureItem(size_t) const = 0;
};
