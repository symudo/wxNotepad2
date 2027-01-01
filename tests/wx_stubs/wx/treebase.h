#pragma once

#include <wx/string.h>

class wxTreeItemId {
public:
    wxTreeItemId() = default;
    explicit wxTreeItemId(void* p) : m_pItem(p) {}
    bool IsOk() const { return m_pItem != nullptr; }
    bool operator==(const wxTreeItemId& other) const { return m_pItem == other.m_pItem; }
    bool operator!=(const wxTreeItemId& other) const { return m_pItem != other.m_pItem; }
private:
    void* m_pItem = nullptr;
};
