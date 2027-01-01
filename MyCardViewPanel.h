#pragma once

#include "CardViewLayout.h"

#include <string>
#include <vector>
#include <wx/bmpbndl.h>
#include <wx/button.h>
#include <wx/event.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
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

class CardVListBox;

class MyCardViewPanel: public wxPanel{
public:
    MyCardViewPanel(wxWindow* parent, wxWindowID id = wxID_ANY);
    ~MyCardViewPanel() override;

    void LoadCards(const std::vector<CardData>& cards, const CardViewContext& context = CardViewContext{});
    void ShowEmptyMessage();
    void ClearView();
    void ApplyTheme(bool isDark, bool reloadCards = true);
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

    wxBoxSizer* m_mainSizer = nullptr;
    wxPanel* m_headerPanel = nullptr;
    wxStaticText* m_headerTitleText = nullptr;
    wxStaticText* m_headerCountText = nullptr;
    wxButton* m_headerPrimaryBtn = nullptr;
    wxButton* m_headerSecondaryBtn = nullptr;
    CardPanelAction m_headerPrimaryAction = CardPanelAction::None;
    CardPanelAction m_headerSecondaryAction = CardPanelAction::None;

    CardVListBox* m_cardListBox = nullptr;

    wxPanel* m_emptyStatePanel = nullptr;
    wxStaticText* m_emptyTitleText = nullptr;
    wxStaticText* m_emptyHintText = nullptr;
    wxButton* m_emptyActionBtn = nullptr;
    CardPanelAction m_emptyAction = CardPanelAction::None;

    std::vector<CardData> m_currentCards;
    CardViewContext m_currentContext;
    std::string m_cachedIconColor;

    void EnsureCardIcons();
    void UpdateHeaderBar();
    void UpdateEmptyStateContent();
    void ApplyHeaderAndEmptyTheme(bool isDark);
    void ExecuteAction(CardPanelAction action);

    void OnShowFolderContent(wxTreeEvent& event);
    void OnCharHook(wxKeyEvent& event);
};
