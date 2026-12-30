#pragma once


#include <string>
#include <vector>
#include <wx/button.h>
#include <wx/event.h>
#include <wx/menu.h>
#include <wx/panel.h>
#include <wx/scrolwin.h> 
#include <wx/sizer.h>
#include <wx/statbmp.h> 
#include <wx/stattext.h>
#include <wx/treebase.h>
#include "CardViewPagination.h"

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

class MyCard: public wxPanel{
public:
    MyCard(wxWindow* parent, const CardData& data, wxWindowID id);
    wxTreeItemId GetTreeItemId() const{ return m_treeItemId; }
    int GetCardId() const{ return Id; }
    int GetCardNoteId() const{ return noteId; }
    void UpdateContentWrap(int newParentWidth);
private:
    int Id = 0;
    int noteId = -1;
    int m_lastWrapWidth = -1;
    wxTreeItemId m_treeItemId;
    wxString m_rawContentPreview;
    wxStaticBitmap* m_iconBitmap = nullptr;
    wxStaticText* m_titleText = nullptr;
    wxStaticText* m_infoText = nullptr;
    wxStaticText* m_dateText = nullptr;
    wxStaticText* m_contentPreviewText = nullptr;
    void OnLeftDClick(wxMouseEvent& event);
};

class MyCardViewPanel: public wxScrolledWindow{
public:
    MyCardViewPanel(wxWindow* parent, wxWindowID id = wxID_ANY);
    ~MyCardViewPanel();

    void LoadCards(const std::vector<CardData>& cards);
    void ShowEmptyMessage();
    void ClearView();
    void ApplyTheme(bool isDark, bool reloadCards = true);
    wxBitmapBundle m_folderIcon;
    wxBitmapBundle m_noteIcon;
private:
    struct PaginationBar {
        wxPanel* panel = nullptr;
        wxButton* firstBtn = nullptr;
        wxButton* prevBtn = nullptr;
        wxStaticText* infoText = nullptr;
        wxButton* nextBtn = nullptr;
        wxButton* lastBtn = nullptr;
    };

    wxBoxSizer* m_mainSizer;
    wxBoxSizer* m_cardsSizer;
    wxStaticText* m_emptyMessageText;
    PaginationBar m_topPaginationBar;
    PaginationBar m_bottomPaginationBar;
    std::vector<MyCard*> m_cardList;
    std::vector<CardData> m_currentCards;
    std::string m_cachedIconColor;
    CardViewPaginator m_paginator;
    CardViewResizeGuard m_resizeGuard;

    PaginationBar CreatePaginationBar();
    void ApplyPaginationBarTheme(const PaginationBar& bar, bool isDark);
    void UpdatePaginationControls();
    void RenderCurrentPage(bool resetScroll);
    void EnsureCardIcons();
    void OnShowFolderContent(wxTreeEvent& event);
    void OnSize2(wxSizeEvent& event);
};

