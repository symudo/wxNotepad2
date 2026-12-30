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
#include <wx/timer.h>
#include <wx/treebase.h>

// 定义卡片的数据结构
struct CardData{
    int type;        // 0: 文件夹, 1: 笔记
    wxString name;   // 标题
    wxString info;   // 信息，如文件路径或笔记标签
    wxString date;   // 日期，如笔记修改时间，文件夹不显示
    wxString contentPreview; // 内容预览或子项标题
    int id;          // 对应MyTreeItemData的id
    wxTreeItemId treeItemId; //子节点的句柄
    int noteId;      // 如果是笔记，关联的NoteID
    bool hasHighlightMarkers = false; // 是否包含 FTS5 高亮标记
};

enum class CardViewKind {
    Folder,
    Trash,
    TagsRoot,
    TagItem,
    Recent,
    Search
};

struct CardViewContext {
    CardViewKind kind = CardViewKind::Folder;
    wxString title;
    wxString searchQuery;
    bool canCreateNote = false;
    bool canCreateTag = false;
    bool canEmptyTrash = false;
};

struct CardViewPayload {
    CardViewContext context;
    std::vector<CardData> cards;
};

class HighlightedPreviewCtrl;

class MyCard: public wxPanel{
public:
    MyCard(wxWindow* parent, const CardData& data, wxWindowID id);
    wxTreeItemId GetTreeItemId() const{ return m_treeItemId; }
    int GetCardId() const{ return Id; }
    int GetCardNoteId() const{ return noteId; }
    void UpdateContentWrap(int newParentWidth);
    void SetSelected(bool selected);
    bool IsSelected() const{ return m_isSelected; }
    void ApplyTheme(bool isDark);
    void ActivateCard();
    void OpenContextMenuAt(const wxPoint& screenPos);
private:
    int Id = 0;
    int noteId = -1;
    wxTreeItemId m_treeItemId;
    wxString m_rawContentPreview;
    bool m_hasHighlightMarkers = false;
    bool m_isHovered = false;
    bool m_isSelected = false;
    bool m_isDark = false;
    wxPanel* m_titleBar = nullptr;
    wxStaticBitmap* m_iconBitmap = nullptr;
    wxStaticText* m_titleText = nullptr;
    wxStaticText* m_infoText = nullptr;
    wxStaticText* m_dateText = nullptr;
    wxStaticText* m_contentPreviewText = nullptr;
    HighlightedPreviewCtrl* m_highlightedPreview = nullptr;

    void UpdateVisualState();
    void OnPaint(wxPaintEvent& event);
    void OnMouseEnter(wxMouseEvent& event);
    void OnMouseLeave(wxMouseEvent& event);
    void OnLeftDown(wxMouseEvent& event);
    void OnLeftDClick(wxMouseEvent& event);
    void OnRightUp(wxMouseEvent& event);
};

class MyCardViewPanel: public wxScrolledWindow{
public:
    MyCardViewPanel(wxWindow* parent, wxWindowID id = wxID_ANY);
    ~MyCardViewPanel();

    void LoadCards(const std::vector<CardData>& cards, const CardViewContext& context = CardViewContext{});
    void ShowEmptyMessage();
    void ClearView();
    void ApplyTheme(bool isDark, bool reloadCards = true);
    void SelectCard(MyCard* card, bool focusPanel = true);
    void SelectCardByIndex(int index, bool ensureVisible = true);
    void ActivateSelectedCard();
    void OpenSelectedCardContextMenu();

    wxBitmapBundle m_folderIcon;
    wxBitmapBundle m_noteIcon;
private:
    enum class CardPanelAction {
        None,
        NewNote,
        NewFolder,
        NewTag,
        NewSearch,
        CloseSearch,
        EmptyTrash,
        ShowAllNotes
    };

    static constexpr int kResizeDebounceMs = 50;

    wxBoxSizer* m_mainSizer = nullptr;
    wxPanel* m_headerPanel = nullptr;
    wxStaticText* m_headerTitleText = nullptr;
    wxStaticText* m_headerCountText = nullptr;
    wxButton* m_headerPrimaryBtn = nullptr;
    wxButton* m_headerSecondaryBtn = nullptr;
    CardPanelAction m_headerPrimaryAction = CardPanelAction::None;
    CardPanelAction m_headerSecondaryAction = CardPanelAction::None;

    wxPanel* m_emptyStatePanel = nullptr;
    wxStaticText* m_emptyTitleText = nullptr;
    wxStaticText* m_emptyHintText = nullptr;
    wxButton* m_emptyActionBtn = nullptr;
    CardPanelAction m_emptyAction = CardPanelAction::None;

    std::vector<MyCard*> m_cardList;
    std::vector<CardData> m_currentCards;
    CardViewContext m_currentContext;
    std::string m_cachedIconColor;
    int m_selectedIndex = -1;
    int m_lastLayoutWidth = -1;
    wxTimer m_resizeTimer;

    void EnsureCardIcons();
    void UpdateHeaderBar();
    void UpdateEmptyStateContent();
    void ApplyHeaderAndEmptyTheme(bool isDark);
    void ExecuteAction(CardPanelAction action);
    void EnsureCardVisible(int index);
    void RelayoutCardsForWidth(int panelWidth);

    void OnShowFolderContent(wxTreeEvent& event);
    void OnSize2(wxSizeEvent& event);
    void OnResizeTimer(wxTimerEvent& event);
    void OnCharHook(wxKeyEvent& event);
    void OnKeyDown(wxKeyEvent& event);
    void OnPanelLeftDown(wxMouseEvent& event);
};
