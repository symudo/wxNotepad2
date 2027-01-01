#pragma once

#include <cstdint>

using wxEventType = int;
using wxWindowID = int;

inline constexpr wxEventType wxEVT_NULL = 0;
inline constexpr wxWindowID wxID_ANY = -1;

template <typename T>
struct wxEventTypeTag {
    wxEventType type;
    constexpr wxEventTypeTag(wxEventType t = 0) : type(t) {}
    constexpr operator wxEventType() const { return type; }
};

#define wxDECLARE_EVENT(name, type) extern const wxEventTypeTag<type> name
#define wxDEFINE_EVENT(name, type) const wxEventTypeTag<type> name(1000 + __LINE__)

class wxEvent {
public:
    explicit wxEvent(int winid = 0, wxEventType commandType = wxEVT_NULL)
        : m_id(winid), m_eventType(commandType) {}
    wxEvent(const wxEvent&) = default;
    virtual ~wxEvent() = default;

    virtual wxEvent* Clone() const = 0;

    int GetId() const { return m_id; }
    wxEventType GetEventType() const { return m_eventType; }

private:
    int m_id = 0;
    wxEventType m_eventType = wxEVT_NULL;
};

class wxCommandEvent : public wxEvent {
public:
    explicit wxCommandEvent(wxEventType commandType = wxEVT_NULL, int winid = 0)
        : wxEvent(winid, commandType) {}
    wxEvent* Clone() const override { return new wxCommandEvent(*this); }
};

class wxThreadEvent : public wxEvent {
public:
    explicit wxThreadEvent(wxEventType commandType = wxEVT_NULL, int winid = 0)
        : wxEvent(winid, commandType) {}
    wxEvent* Clone() const override { return new wxThreadEvent(*this); }
};

class wxMouseEvent : public wxEvent {
public:
    wxEvent* Clone() const override { return new wxMouseEvent(*this); }
};

class wxSizeEvent : public wxEvent {
public:
    wxEvent* Clone() const override { return new wxSizeEvent(*this); }
};

class wxKeyEvent : public wxEvent {
public:
    wxEvent* Clone() const override { return new wxKeyEvent(*this); }
};

class wxContextMenuEvent : public wxEvent {
public:
    wxEvent* Clone() const override { return new wxContextMenuEvent(*this); }
};

class wxDPIChangedEvent : public wxEvent {
public:
    wxEvent* Clone() const override { return new wxDPIChangedEvent(*this); }
};

class wxPaintEvent : public wxEvent {
public:
    wxEvent* Clone() const override { return new wxPaintEvent(*this); }
};
