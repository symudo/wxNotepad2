#pragma once
#include "pch.h"

class MySTC;

class CompositeDropTarget : public wxDropTarget {
public:
    CompositeDropTarget(MySTC* stc);
    virtual bool OnDrop(wxCoord x, wxCoord y) override;
    virtual wxDragResult OnData(wxCoord x, wxCoord y, wxDragResult defResult) override;
private:
    MySTC* m_stc;
};
