#pragma once

#include "CardViewLayout.h"

#include <string>
#include <vector>
#include <wx/bmpbndl.h>
#include <wx/event.h>
#include <wx/treebase.h>
#include <wx/vlbox.h>

class ShowFolderContentEvent;

// 定义卡片的数据结构
struct CardData{
    int type;        // 0: 文件夹, 1: 笔记
    wxString name;   // 标题
    wxString info;   // 信息，如文件路径或笔记标签
    wxString date; // 日期，如笔记修改时间，文件夹不显示
    wxString contentPreview; // 内容预览或子项标题
    int id;          // 对应MyTreeItemData的id
    wxTreeItemId treeItemId; //子节点的句柄
    int noteId;      // 如果是笔记，关联的NoteID
};

class MyCardViewPanel: public wxVListBox{
public:
    MyCardViewPanel(wxWindow* parent, wxWindowID id = wxID_ANY);
    ~MyCardViewPanel() override;

    void LoadCards(const std::vector<CardData>& cards);
    void ShowEmptyMessage();
    void ClearView();
    void ApplyTheme(bool isDark, bool reloadCards = true);

    wxBitmapBundle m_folderIcon;
    wxBitmapBundle m_noteIcon;

protected:
    void OnDrawItem(wxDC& dc, const wxRect& rect, size_t n) const override;
    void OnDrawBackground(wxDC& dc, const wxRect& rect, size_t n) const override;
    wxCoord OnMeasureItem(size_t n) const override;

private:
    std::vector<CardData> m_currentCards;
    std::string m_cachedIconColor;
    bool m_showEmptyMessage = false;
    mutable CardViewLayout::CardLayoutCache m_layoutCache;

    void EnsureCardIcons();
    CardViewLayout::CardLayoutMetrics ComputeLayoutMetrics(wxDC& dc) const;
    const CardViewLayout::CachedCardLayout& GetOrComputeCardLayout(size_t index, wxDC& dc) const;

    void OnShowFolderContent(ShowFolderContentEvent& event);
    void OnSize(wxSizeEvent& event);
    void OnDpiChanged(wxDPIChangedEvent& event);
    void OnLeftDClick(wxMouseEvent& event);
    void OnPaintEmpty(wxPaintEvent& event);
};
