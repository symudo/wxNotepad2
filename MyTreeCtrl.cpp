#include "pch.h"

#include "App.h"
#include "events.h"
#include "mainFrame.h"
#include "MyCardViewPanel.h"
#include "CardMenuActionHelper.h"
#include "CardViewHelpers.h"
#include "StructuredSearch.h"
#include "NoteReadHelper.h"
#include "MyTreeCtrl.h"
#include "ExportPathHelper.h"
#include "HelperCore.h"
#include "ThemeColours.h"
#include "WxStringHelper.h"
#include "TreeSaveGate.h"
#include "SVG_ICON.h"
#include "SqliteGuard.h"
#include "SqliteTransactionGuard.h"
#include <commctrl.h>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

MyTreeCtrl::MyTreeCtrl(wxWindow* parent, MainFrame* mainFrame, wxWindowID id, const wxPoint& pos, const wxSize& size, long style)
    : wxTreeCtrl(parent, id, pos, size, style), m_mainFrame(mainFrame){
    ApplyTheme(GetMyAppInstance()->GetDarkMode());
    Initialization();
}

MyTreeCtrl::~MyTreeCtrl(){
    //记录退出时当前节点
    auto currentItem = GetSelection();
    auto currentItemData = currentItem.IsOk() ? static_cast<MyTreeItemData*>(GetItemData(currentItem)) : nullptr;
    int currentItemId = currentItemData ? currentItemData->GetID() : 0;
    //退出前解绑选择与标签编辑事件，避免析构期间触发回调访问已进入析构流程的对象
    Unbind(wxEVT_TREE_SEL_CHANGED, &MyTreeCtrl::OnSelChanged, this);
    Unbind(wxEVT_TREE_SEL_CHANGING, &MyTreeCtrl::OnSelChanging, this);
    Unbind(wxEVT_TREE_END_LABEL_EDIT, &MyTreeCtrl::OnEndLabelEdit, this);
    //遍历所有节点获取打开状态
    std::vector<int> stateExpanded;
    stateExpanded.reserve(m_idToItem.size());
    for (auto const& [id, item] : m_idToItem){
        if (id > 0 && item.IsOk() && IsExpanded(item)){
            stateExpanded.push_back(id);
        }
    }
    sqlite3* db = GetMyAppInstance()->db;
    if (!db){
        return;
    }
    SqliteTransactionGuard tx(db);
    if (!tx.IsActive()){
        _wxLogError("SQL begin transaction failed in ~MyTreeCtrl: %s", tx.LastErrorMessage().c_str());
        return;
    }

    int rc = sqlite3_exec(db, "UPDATE PATHS SET TYPE = TYPE &~6;", nullptr, nullptr, nullptr);
    if (rc != SQLITE_OK){
        _wxLogError("Reset status failed: %s", sqlite3_errmsg(db));
        return;
    }

    {
        const char* sql_update = "UPDATE PATHS SET TYPE = TYPE | 2 WHERE ID = ?;";
        SqliteStmt stmt_update(db, sql_update);
        if (!stmt_update.ok()){
            _wxLogError("Prepare update failed: %s", sqlite3_errmsg(db));
            return;
        }
        for (int id : stateExpanded){
            stmt_update.reset();
            if (stmt_update.bindInt(1, id) != SQLITE_OK || stmt_update.step() != SQLITE_DONE){
                _wxLogError("Update expanded status failed: %s", sqlite3_errmsg(db));
                return;
            }
        }
    }

    if (currentItemId > 0){
        const char* sql_last = "UPDATE PATHS SET TYPE = TYPE | 4 WHERE ID = ?;";
        SqliteStmt stmt_last(db, sql_last);
        if (!stmt_last.ok()){
            _wxLogError("Prepare last item update failed: %s", sqlite3_errmsg(db));
            return;
        }
        if (stmt_last.bindInt(1, currentItemId) != SQLITE_OK || stmt_last.step() != SQLITE_DONE){
            _wxLogError("Update last item failed: %s", sqlite3_errmsg(db));
            return;
        }
    }
    if (!tx.Commit()){
        _wxLogError("SQL commit failed in ~MyTreeCtrl: %s", tx.LastErrorMessage().c_str());
    }
}

void MyTreeCtrl::ShowRecent(){
    //Recent是主功能下第二个节点，从map中检查是否存在TagsRootId
    Freeze();
    MyTreeItemData* recentRootData = new MyTreeItemData(RecentRootID, HiddenRootID, L"最近的笔记", 3, TreeIcon::ICON_HISTORY, -1, true, false, false);
    wxTreeItemId recentRootItem;
    if (m_idToItem.count(TagsRootID) == 0){
        recentRootItem = InsertItem(m_hiddenRoot, m_idToItem[TrashRootID], L"最近的笔记", TreeIcon::ICON_HISTORY, -1, recentRootData);
    } else{
        recentRootItem = InsertItem(m_hiddenRoot, m_idToItem[TagsRootID], L"最近的笔记", TreeIcon::ICON_HISTORY, -1, recentRootData);
    }
    //只把最近根加入到map，以便读取
    m_idToData[RecentRootID] = recentRootData;
    m_idToItem[RecentRootID] = recentRootItem;
    MyTreeItemData* recentCreatedData = new MyTreeItemData(RecentCreatedID, RecentRootID, L"最近创建", 0, TreeIcon::ICON_HISTORY, -1, true, false, false);
    MyTreeItemData* recentModifiedData = new MyTreeItemData(RecentModifiedID, RecentRootID, L"最近修改", 1, TreeIcon::ICON_HISTORY, -1, true, false, false);
    MyTreeItemData* recentAccessedData = new MyTreeItemData(RecentAccessedID, RecentRootID, L"最近访问", 2, TreeIcon::ICON_HISTORY, -1, true, false, false);
    AppendItem(recentRootItem, L"最近创建", TreeIcon::ICON_HISTORY, -1, recentCreatedData);
    AppendItem(recentRootItem, L"最近修改", TreeIcon::ICON_HISTORY, -1, recentModifiedData);
    AppendItem(recentRootItem, L"最近访问", TreeIcon::ICON_HISTORY, -1, recentAccessedData);
    Thaw();
}

void MyTreeCtrl::HideRecent(){
    auto it = m_idToItem.find(RecentRootID);
    if (it == m_idToItem.end() || !it->second.IsOk()){
        m_idToData.erase(RecentRootID);
        m_idToItem.erase(RecentRootID);
        return;
    }
    wxTreeItemId recentRoot = it->second;
    AdvanceSelectionGeneration();
    wxTreeItemId sel = GetSelection();
    if (sel.IsOk() && (sel == recentRoot || IsTreeItemDescendant(recentRoot, sel))){
        auto folderIt = m_idToItem.find(FolderRootID);
        if (folderIt != m_idToItem.end() && folderIt->second.IsOk()){
            SelectItem(folderIt->second);
        }
    }
    SetEvtHandlerEnabled(false);
    Delete(recentRoot);
    SetEvtHandlerEnabled(true);
    m_idToData.erase(RecentRootID);
    m_idToItem.erase(RecentRootID);
    m_navHistory.RemoveIf([](const NavHistoryKey& key) {
        return key.kind == NavHistoryKey::Kind::RecentSub ||
            (key.kind == NavHistoryKey::Kind::PathOrRoot && key.id == RecentRootID);
    });
}

void MyTreeCtrl::ShowTags(){
    //Tags是主功能下第一个节点，使用插入方法;从m_TagsList中读取
    Freeze();
    MyTreeItemData* tagsRootData = new MyTreeItemData(TagsRootID, HiddenRootID, L"标签", 2, TreeIcon::ICON_TAGS, -1, true, false, false);
    wxTreeItemId tagsRootItem = InsertItem(m_hiddenRoot, m_idToItem[TrashRootID], L"标签", TreeIcon::ICON_TAGS, -1, tagsRootData);
    //只把标签根加入到map，以便读取（id不重复）；标签不加入map
    m_idToData[TagsRootID] = tagsRootData;
    m_idToItem[TagsRootID] = tagsRootItem;

    for (const auto& [id, name] : m_TagsList){
        MyTreeItemData* tagData = new MyTreeItemData(id, TagsRootID, name, 0, TreeIcon::ICON_TAG, -1, true, false, false);
        AppendItem(tagsRootItem, name, TreeIcon::ICON_TAG, -1, tagData);
    }

    Thaw();
}

void MyTreeCtrl::HideTags(){
    auto it = m_idToItem.find(TagsRootID);
    if (it == m_idToItem.end() || !it->second.IsOk()){
        m_idToData.erase(TagsRootID);
        m_idToItem.erase(TagsRootID);
        return;
    }
    wxTreeItemId tagsRoot = it->second;
    AdvanceSelectionGeneration();
    wxTreeItemId sel = GetSelection();
    if (sel.IsOk() && (sel == tagsRoot || IsTreeItemDescendant(tagsRoot, sel))){
        auto folderIt = m_idToItem.find(FolderRootID);
        if (folderIt != m_idToItem.end() && folderIt->second.IsOk()){
            SelectItem(folderIt->second);
        }
    }
    SetEvtHandlerEnabled(false);
    Delete(tagsRoot);
    SetEvtHandlerEnabled(true);
    m_idToData.erase(TagsRootID);
    m_idToItem.erase(TagsRootID);
    m_navHistory.RemoveIf([](const NavHistoryKey& key) {
        return key.kind == NavHistoryKey::Kind::Tag ||
            (key.kind == NavHistoryKey::Kind::PathOrRoot && key.id == TagsRootID);
    });
}

void MyTreeCtrl::OnShowTags(wxCommandEvent& event){
    ShowTags();
    m_mainFrame->m_showTags = true;
}

void MyTreeCtrl::OnHideTags(wxCommandEvent& event){
    HideTags();
    m_mainFrame->m_showTags = false;
}

void MyTreeCtrl::OnShowRecent(wxCommandEvent& event){
    ShowRecent();
    m_mainFrame->m_showRecent = true;
}

void MyTreeCtrl::OnHideRecent(wxCommandEvent& event){
    HideRecent();
    m_mainFrame->m_showRecent = false;
}

void MyTreeCtrl::Initialization(){
    sqlite3* db = GetMyAppInstance()->db;
    AdvanceSelectionGeneration();
    DeleteAllItems();
    m_navHistory.Clear();
    //初始化文件夹和回收站
    MyTreeItemData* hiddenRootData = new MyTreeItemData(HiddenRootID, 0, "HiddenROOT", 0, TreeIcon::ICON_DEFAULT_FOLDER, -1, true, false, false);
    MyTreeItemData* folderRootData = new MyTreeItemData(FolderRootID, HiddenRootID, L"全部", 0, TreeIcon::ICON_DEFAULT_FOLDER, -1, true, false, false);
    MyTreeItemData* trashRootData = new MyTreeItemData(TrashRootID, HiddenRootID, L"回收站", 1, TreeIcon::ICON_RECYCLEBIN, -1, true, false, true);

    m_hiddenRoot = AddRoot("HiddenROOT", -1, -1, hiddenRootData);
    wxTreeItemId folderRootItem = AppendItem(m_hiddenRoot, L"全部", TreeIcon::ICON_DEFAULT_FOLDER, -1, folderRootData);
    bool enableWebCollection = true;
    if (enableWebCollection){
        auto extensionRootData = new MyTreeItemData(WebCollectionRootID, HiddenRootID, L"网络收集", 2, TreeIcon::ICON_WEBCOLLECTION, -1, true, false, false);
        auto extensionRootItem = AppendItem(m_hiddenRoot, L"网络收集", TreeIcon::ICON_WEBCOLLECTION, -1, extensionRootData);
        m_idToData[WebCollectionRootID] = extensionRootData;
        m_idToItem[WebCollectionRootID] = extensionRootItem;
    }
    wxTreeItemId trashRootItem = AppendItem(m_hiddenRoot, L"回收站", TreeIcon::ICON_RECYCLEBIN, -1, trashRootData);

    m_idToData[HiddenRootID] = hiddenRootData;
    m_idToData[FolderRootID] = folderRootData;
    m_idToData[TrashRootID] = trashRootData;
    m_idToItem[HiddenRootID] = m_hiddenRoot;
    m_idToItem[FolderRootID] = folderRootItem;
    m_idToItem[TrashRootID] = trashRootItem;

    // 开始读取paths并构建树
    std::vector<PathRecord> pathRecords;
    pathRecords.reserve(64);
    std::vector<int> stateExpanded;
    stateExpanded.reserve(64);
    int focusItemId = 0;    //恢复关闭时节点
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error in Initialization (PATHS): %s", tx.LastErrorMessage().c_str());
            return;
        }
        int rc = SQLITE_OK;
        {
            // 查询所有 PATHS 表中的数据，并直接按 PARENT_ID 和 NODE_ORDER 进行排序
            const char* sql = "SELECT ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED FROM PATHS ORDER BY PARENT_ID, NODE_ORDER ASC;";
            SqliteStmt stmt(db, sql);
            if (!stmt.ok()){
                _wxLogError("SQL prepare error: %s", sqlite3_errmsg(db));
                return;
            }
            while ((rc = stmt.step()) == SQLITE_ROW){
                PathRecord record;
                record.ID = sqlite3_column_int(stmt.get(), 0);
                const unsigned char* nameCol = sqlite3_column_text(stmt.get(), 1);
                record.name = nameCol ? wxString::FromUTF8(reinterpret_cast<const char*>(nameCol)) : wxString();
                record.parentID = sqlite3_column_int(stmt.get(), 2);
                int typeBit = sqlite3_column_int(stmt.get(), 3);
                record.isFolder = (typeBit & 1);
                record.nodeOrder = sqlite3_column_int(stmt.get(), 4);
                record.stateIcon = sqlite3_column_int(stmt.get(), 5);
                record.noteID = sqlite3_column_int(stmt.get(), 6);
                record.isTrashed = (sqlite3_column_int(stmt.get(), 7) == 1);
                if (record.isFolder && typeBit & 2){ stateExpanded.push_back(record.ID); };
                if (typeBit & 4) focusItemId = record.ID;
                pathRecords.push_back(std::move(record));
            }
        }
        if (rc != SQLITE_DONE){
            _wxLogError("SQL step error in Initialization (PATHS): %s", sqlite3_errmsg(db));
            return;
        }
        if (!tx.Commit()){
            _wxLogError("SQL commit error in Initialization (PATHS): %s", tx.LastErrorMessage().c_str());
            return;
        }
    }
    Freeze();
    std::unordered_map<int, std::vector<PathRecord>> childrenMap;
    for (auto& record : pathRecords) {
        childrenMap[record.parentID].push_back(std::move(record));
    }

    std::function<void(int, const wxTreeItemId&)> appendChildren = [&](int parentID, const wxTreeItemId& parentTreeId) {
        auto it = childrenMap.find(parentID);
        if (it == childrenMap.end()) return;
        for (const auto& record : it->second) {
            MyTreeItemData* data = new MyTreeItemData(record);
            m_idToData[record.ID] = data;
            wxTreeItemId itemId = AppendItem(parentTreeId, record.name, GetIconIndex(record.stateIcon), -1, data);
            m_idToItem[record.ID] = itemId;
            appendChildren(record.ID, itemId);
        }
    };

    if (m_idToItem.count(FolderRootID) && m_idToItem[FolderRootID].IsOk()) {
        appendChildren(FolderRootID, m_idToItem[FolderRootID]);
    }
    if (m_idToItem.count(WebCollectionRootID) && m_idToItem[WebCollectionRootID].IsOk()) {
        appendChildren(WebCollectionRootID, m_idToItem[WebCollectionRootID]);
    }
    if (m_idToItem.count(TrashRootID) && m_idToItem[TrashRootID].IsOk()) {
        bool trashHasChildren = childrenMap.count(TrashRootID) && !childrenMap[TrashRootID].empty();
        if (trashHasChildren) {
            bool needEagerTrash = false;
            std::vector<int> scanStack{ TrashRootID };
            while (!scanStack.empty()) {
                int cur = scanStack.back();
                scanStack.pop_back();
                auto it = childrenMap.find(cur);
                if (it == childrenMap.end()) continue;
                for (const auto& rec : it->second) {
                    if (rec.ID == focusItemId) {
                        needEagerTrash = true;
                    }
                    if (rec.isFolder) {
                        scanStack.push_back(rec.ID);
                    }
                }
            }
            if (needEagerTrash) {
                appendChildren(TrashRootID, m_idToItem[TrashRootID]);
                m_trashLoaded = true;
            } else {
                m_pendingTrashChildren.clear();
                std::vector<int> moveStack{ TrashRootID };
                while (!moveStack.empty()) {
                    int cur = moveStack.back();
                    moveStack.pop_back();
                    auto it = childrenMap.find(cur);
                    if (it == childrenMap.end()) continue;
                    for (const auto& rec : it->second) {
                        if (rec.isFolder) {
                            moveStack.push_back(rec.ID);
                        }
                    }
                    m_pendingTrashChildren[cur] = std::move(it->second);
                }
                m_trashLoaded = false;
                SetItemHasChildren(m_idToItem[TrashRootID], true);
            }
        } else {
            m_trashLoaded = true;
        }
    }
    //展开指定节点
    Expand(m_idToItem[FolderRootID]);
    for (int i : stateExpanded){
        if (m_idToItem.count(i)) Expand(m_idToItem[i]);
    }
    Thaw();

    //读取tag
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error in Initialization (TAGS): %s", tx.LastErrorMessage().c_str());
            return;
        }
        std::vector<std::pair<int, wxString>> loadedTags;
        int rc = SQLITE_OK;
        {
            const char* sql2 = "SELECT ID, TAG_NAME FROM TAGS ORDER BY ID ASC;";
            SqliteStmt stmt(db, sql2);
            if (!stmt.ok()){
                _wxLogError("SQL prepare error: %s", sqlite3_errmsg(db));
                return;
            }
            while ((rc = stmt.step()) == SQLITE_ROW){
                int id = sqlite3_column_int(stmt.get(), 0);
                const unsigned char* tagCol = sqlite3_column_text(stmt.get(), 1);
                wxString name = tagCol ? wxString::FromUTF8(reinterpret_cast<const char*>(tagCol)) : wxString();
                loadedTags.emplace_back(id, std::move(name));
            }
        }
        if (rc != SQLITE_DONE){
            _wxLogError("SQL step error in Initialization (TAGS): %s", sqlite3_errmsg(db));
            return;
        }
        if (!tx.Commit()){
            _wxLogError("SQL commit error in Initialization (TAGS): %s", tx.LastErrorMessage().c_str());
            return;
        }
        for (auto& [id, name] : loadedTags){
            m_TagsList[id] = std::move(name);
        }
    }
    if (focusItemId && m_idToItem.count(focusItemId)){
        m_currentItem = m_idToItem[focusItemId];
    } else{
        m_currentItem = m_idToItem[FolderRootID];
    }
    if (auto key = MakeHistoryKey(m_currentItem); key.has_value()){
        m_navHistory.Record(*key);
    }

}

void MyTreeCtrl::InitFunctions(){
    //设置是否显示最近、标签
    if (m_mainFrame->m_showRecent){
        ShowRecent();
    }
    if (m_mainFrame->m_showTags){
        ShowTags();
    }
}

void MyTreeCtrl::InitBind(){
    Bind(wxEVT_TREE_SEL_CHANGED, &MyTreeCtrl::OnSelChanged, this);
    Bind(wxEVT_TREE_SEL_CHANGING, &MyTreeCtrl::OnSelChanging, this);
    Bind(wxEVT_TREE_BEGIN_DRAG, &MyTreeCtrl::OnBeginDrag, this);
    Bind(wxEVT_TREE_END_DRAG, &MyTreeCtrl::OnEndDrag, this);
    Bind(wxEVT_TREE_BEGIN_LABEL_EDIT, &MyTreeCtrl::OnBeginLabelEdit, this);
    Bind(wxEVT_TREE_END_LABEL_EDIT, &MyTreeCtrl::OnEndLabelEdit, this);
    Bind(wxEVT_TREE_KEY_DOWN, &MyTreeCtrl::OnTreeKeyDown, this);
    Bind(wxEVT_TREE_ITEM_MENU, &MyTreeCtrl::OnItemMenu, this);
    Bind(wxEVT_TREE_ITEM_EXPANDING, &MyTreeCtrl::OnItemExpanding, this);

    Bind(wxEVT_MENU, &MyTreeCtrl::OnHideRecent, this, MainFrame::MENU_HIDE_RECENT);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnNewTag, this, MainFrame::MENU_NEW_TAG);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnHideTags, this, MainFrame::MENU_HIDE_TAGS);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnChangeIconColor, this, MainFrame::MENU_ICON_CHANGE_COLOR_BASE, MainFrame::MENU_ICON_CHANGE_COLOR_TOP);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnChangeIconStyle, this, MainFrame::MENU_ICON_CHANGE_STYLE_RESTORE, MainFrame::MENU_ICON_CHANGE_STYLE_TOP);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnDeleteItem, this, MainFrame::MENU_DELETE_ITEM);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnRemoveTag, this, MainFrame::MENU_REMOVE_TAG);
}

wxTreeItemId MyTreeCtrl::ResolveCardTargetItem(int nodeId){
    // 标签子节点不在 m_idToItem 中（避免与 PATHS.ID 冲突），停留在标签根时直接按 TAGS.ID 查找活子节点
    auto tagsIt = m_idToItem.find(TagsRootID);
    if (tagsIt != m_idToItem.end() && tagsIt->second.IsOk() && GetSelection() == tagsIt->second){
        wxTreeItemIdValue cookie;
        for (wxTreeItemId ch = GetFirstChild(tagsIt->second, cookie); ch.IsOk(); ch = GetNextChild(tagsIt->second, cookie)){
            auto* data = static_cast<MyTreeItemData*>(GetItemData(ch));
            if (data && data->GetID() == nodeId){
                return ch;
            }
        }
        return wxTreeItemId();
    }
    auto it = m_idToItem.find(nodeId);
    if (it != m_idToItem.end() && it->second.IsOk() && IsTreeItemAlive(it->second)){
        return it->second;
    }
    return wxTreeItemId();
}

void MyTreeCtrl::OnMyCardViewPanelDClick(wxCommandEvent& event){
    int nodeId = event.GetInt();
    wxTreeItemId targetItem = ResolveCardTargetItem(nodeId);
    if (targetItem.IsOk()){
        // 若当前处于全局搜索结果视图，打开笔记时记录搜索词以便编辑器自动跳转并预填查找栏
        auto searchIt = m_idToItem.find(SearchRootID);
        if (m_mainFrame && searchIt != m_idToItem.end() && searchIt->second.IsOk() && GetSelection() == searchIt->second){
            if (auto* searchData = static_cast<MyTreeItemData*>(GetItemData(searchIt->second))){
                const wxString activeQuery = searchData->GetName();
                if (!activeQuery.IsEmpty()){
                    const auto parsed = StructuredSearch::ParseStructuredSearchQuery(WxStringToUtf8StdString(activeQuery));
                    const std::string jumpUtf8 = parsed.JumpHighlightQueryUtf8();
                    if (!jumpUtf8.empty()){
                        m_mainFrame->SetPendingSearchJump(wxString::FromUTF8(jumpUtf8.data(), jumpUtf8.size()), nodeId);
                    }
                }
            }
        }
        SelectItem(targetItem);
    }
    event.Skip();
}

wxTreeItemId MyTreeCtrl::GetMenuActionTarget() const {
    if (m_contextMenuTarget.IsOk() && IsTreeItemAlive(m_contextMenuTarget)) {
        return m_contextMenuTarget;
    }
    return GetSelection();
}

void MyTreeCtrl::OnMyCardViewPanelContextMenu(wxContextMenuEvent& event){
    int nodeId = event.GetInt();
    wxTreeItemId targetItem = ResolveCardTargetItem(nodeId);
    if (!targetItem.IsOk()){
        event.Skip();
        return;
    }
    wxPoint screenPos = event.GetPosition();
    if (screenPos == wxDefaultPosition){
        screenPos = wxGetMousePosition();
    }
    // 卡片右键菜单不调用 SelectItem，避免触发 OnSelChanged 导致从当前搜索/文件夹列表跳走
    ShowItemContextMenu(targetItem, ScreenToClient(screenPos), false);
    event.Skip();
}

int MyTreeCtrl::GetTreeItemType(wxTreeItemId item){
    // 检查 ID 是否存在于 map 中
    if (m_idToItem.count(HiddenRootID) && item == m_idToItem[HiddenRootID]) return HiddenRootID;
    if (m_idToItem.count(FolderRootID) && item == m_idToItem[FolderRootID]) return FolderRootID;
    if (m_idToItem.count(TrashRootID) && item == m_idToItem[TrashRootID]) return TrashRootID;
    if (m_idToItem.count(TagsRootID) && item == m_idToItem[TagsRootID]) return TagsRootID;
    if (m_idToItem.count(RecentRootID) && item == m_idToItem[RecentRootID]) return RecentRootID;
    if (m_idToItem.count(SearchRootID) && item == m_idToItem[SearchRootID]) return SearchRootID;
    if (m_idToItem.count(WebCollectionRootID) && item == m_idToItem[WebCollectionRootID]) return WebCollectionRootID;
    // 在调用 IsTreeItemDescendant 之前，先确保根节点有效
    if (m_idToItem.count(FolderRootID) && IsTreeItemDescendant(m_idToItem[FolderRootID], item)) return FolderItemID;
    if (m_idToItem.count(TrashRootID) && IsTreeItemDescendant(m_idToItem[TrashRootID], item)) return TrashItemID;
    if (m_idToItem.count(TagsRootID) && IsTreeItemDescendant(m_idToItem[TagsRootID], item)) return TagItemID;
    if (m_idToItem.count(RecentRootID) && IsTreeItemDescendant(m_idToItem[RecentRootID], item)){
        auto data = static_cast<MyTreeItemData*>(GetItemData(item));
        if (data){
            return data->GetID();
        }
    }
    if (m_idToItem.count(WebCollectionRootID) && IsTreeItemDescendant(m_idToItem[WebCollectionRootID], item)) return WebCollectionItemID;
    return ErrorTypeID;
}

void MyTreeCtrl::RestoreNoteContent(){
    auto currentItem = GetSelection();
    int type = GetTreeItemType(currentItem);
    if (type != FolderItemID && type != WebCollectionItemID) return;
    auto data = static_cast<MyTreeItemData*>(GetItemData(currentItem));
    if (!data || data->IsFolder()) return;

    sqlite3* db = GetMyAppInstance()->db;
    const uint64_t generation = AdvanceSelectionGeneration();
    auto payload = std::make_shared<NoteContentPayload>();
    payload->generation = generation;
    payload->pathID = data->GetID();
    payload->noteID = data->GetNoteID();
    payload->itemType = type;
    payload->isFolder = data->IsFolder();
    payload->indicatorState = data->GetStateIcon() << 1 | (type == TrashItemID ? 1 : 0);
    payload->content = GetNoteContent(db, currentItem, payload->styleData);
    ShowNoteContentEvent evt(EVT_SHOW_NOTE_CONTENT, GetId(), std::move(payload));
    wxPostEvent(m_mainFrame, evt);
}

void MyTreeCtrl::OnTreeKeyDown(wxTreeEvent& event){
    int keyCode = event.GetKeyCode();

    if (keyCode == WXK_DELETE){
        //delete键，可以在[全部][回收站]节点，tag节点生效
        auto selectedItem = GetSelection();
        int type = GetTreeItemType(selectedItem);
        switch (type){
        case ErrorTypeID:return;
        case TrashItemID:
        {
            DeleteTrashedItemWithConfirm(selectedItem);
            return;
        }
        case FolderItemID:
        case WebCollectionItemID:
        {
            TreeMoveItem(selectedItem, m_idToItem[TrashRootID], 2);
            return;
        }
        case TagItemID:
        {
            RemoveTagWithConfirm(selectedItem);
            return;
        }
        default: return;
        }
    }

    if (event.GetKeyEvent().GetModifiers() == wxMOD_CONTROL){
        int direction = 0;
        if (keyCode == WXK_UP){
            direction = -1;
        } else if (keyCode == WXK_DOWN){
            direction = 1;
        }
        if (direction != 0){
            auto selectedItem = GetSelection();
            int type = GetTreeItemType(selectedItem);
            switch (type){
            case TrashItemID:
            case WebCollectionItemID:
            case FolderItemID:
            {
                //保存当前节点（涵盖文件夹与网摘笔记；保存失败时中止交换）
                if (!SaveEditableNoteBeforeMutation(selectedItem, L"保存笔记失败，已取消移动")) {
                    return;
                }
                //上下交换
                m_mainFrame->FreezeSplitter();
                auto newUp = TreeSwapSiblings(selectedItem, direction);
                if (direction == -1) SelectItem(newUp);
                m_mainFrame->ThawSplitter();
                return;
            }
            }
        }
    }
    event.Skip(); // 允许其他默认按键行为继续
}

void MyTreeCtrl::OnSelChanged(wxTreeEvent& event){
    //用于加载节点显示信息
    //首先调用mainFrame方法选择要显示的面板，然后传递数据
    //构造事件内容，发送自定义事件，事件内容：要显示的信息。
    //节点分类：文件夹、笔记、标签、剪贴板
    m_contextMenuTarget = wxTreeItemId();
    const uint64_t generation = AdvanceSelectionGeneration();
    wxString info = wxEmptyString;
    auto currentItem = event.GetItem();
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(currentItem));
    int itemType = GetTreeItemType(currentItem);
    if (!m_navigatingHistory && currentItem.IsOk() && itemType != ErrorTypeID && itemType != HiddenRootID){
        if (auto key = MakeHistoryKey(currentItem, itemType); key.has_value()){
            m_navHistory.Record(*key);
        }
    }
    sqlite3* db = GetMyAppInstance()->db;

    switch (itemType){
    case ErrorTypeID:
    case HiddenRootID:
        m_mainFrame->SetStatusText(info, 0);
        return;
    case FolderRootID:
    case TrashRootID:
    case FolderItemID:
    case TrashItemID:
    case WebCollectionRootID:
    case WebCollectionItemID:
    {
        if (!itemData) return;
        if (itemType == TrashRootID) {
            EnsureTrashLoaded();
        }
        info = MakePath(currentItem) + GetItemText(currentItem);
        if (itemData->IsFolder()){
            m_mainFrame->SetStatusText(info, 0);
            PostEventToCardViewPanel(currentItem);
        } else{
            auto payload = std::make_shared<NoteContentPayload>();
            NoteSelectionData noteData;
            LoadNoteForSelection(db, currentItem, noteData, payload->styleData);
            if (itemType == WebCollectionItemID){
                //为网摘节点生成网址的statustext
                info = noteData.url;
            } else{
                info += L"\t\t标签: " + noteData.tags + L"\t\t创建时间: " + noteData.createTime;
                if (itemType == TrashItemID){
                    info = L"[回收站 · 只读] " + info;
                }
            }
            m_mainFrame->SetStatusText(info, 0);
            m_mainFrame->switchToScintillaCtrl();
            payload->generation = generation;
            payload->pathID = itemData->GetID();
            payload->noteID = itemData->GetNoteID();
            payload->itemType = itemType;
            payload->isFolder = itemData->IsFolder();
            payload->indicatorState = itemData->GetStateIcon() << 1 | (itemType == TrashItemID ? 1 : 0);
            payload->content = std::move(noteData.content);
            ShowNoteContentEvent evt(EVT_SHOW_NOTE_CONTENT, GetId(), std::move(payload));
            wxPostEvent(m_mainFrame, evt);
        }
        SetFocus();
        break;
    }
    case TagsRootID:
    {
        info = MakePath(currentItem) + GetItemText(currentItem);
        m_mainFrame->SetStatusText(info, 0);
        PostTagsRootToCardViewPanel(currentItem);
        break;
    }
    case TagItemID:
    {
        if (!itemData) return;
        info = MakePath(currentItem);
        m_mainFrame->SetStatusText(info, 0);
        PostTagItemToCardViewPanel(currentItem);
        break;
    }
    case RecentRootID:
    case RecentAccessedID:
    case RecentCreatedID:
    case RecentModifiedID:
    {
        info = MakePath(currentItem) + GetItemText(currentItem);
        m_mainFrame->SetStatusText(info, 0);
        PostRecentToCardViewPanel(currentItem, itemType);
        break;
    }
    case SearchRootID:
    {
        auto searchRootIt = m_idToItem.find(SearchRootID);
        if (searchRootIt != m_idToItem.end() && searchRootIt->second.IsOk()) {
            auto searchRootData = static_cast<MyTreeItemData*>(GetItemData(searchRootIt->second));
            if (searchRootData) {
                RunGlobalSearch(searchRootData->GetName());
            }
        }
        break;
    }
    }

    event.Skip();
}

bool MyTreeCtrl::SaveEditableNoteBeforeMutation(const wxTreeItemId& item, const wxString& failureStatusMessage, bool forceRevision){
    if (!item.IsOk() || !m_mainFrame) {
        return true;
    }
    auto* itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (!itemData) {
        return true;
    }
    const int itemType = GetTreeItemType(item);
    return TreeSaveGate::EnsureSavedBeforeMutation(
        itemType,
        itemData->GetNoteID(),
        FolderItemID,
        WebCollectionItemID,
        [this, forceRevision](int noteId) {
            return m_mainFrame->SaveNoteContent(noteId, forceRevision);
        },
        [this, &failureStatusMessage]() {
            if (m_mainFrame) {
                m_mainFrame->SetStatusText(failureStatusMessage, 0);
            }
        }
    );
}

void MyTreeCtrl::OnSelChanging(wxTreeEvent& event){
    if (!m_mainFrame || m_mainFrame->IsBeingDeleted()) {
        event.Skip();
        return;
    }
    auto selectedItem = event.GetOldItem();
    if (!selectedItem.IsOk()) {
        m_mainFrame->ResetAutoSaveSession();
        event.Skip();
        return;
    }
    if (!SaveEditableNoteBeforeMutation(selectedItem, L"保存笔记失败，已取消切换", true)) {
        event.Veto();
        return;
    }
    m_mainFrame->ResetAutoSaveSession();
    event.Skip();
}

void MyTreeCtrl::SelectFolderRoot(){
    auto folderIt = m_idToItem.find(FolderRootID);
    if (folderIt != m_idToItem.end() && folderIt->second.IsOk()){
        SelectItem(folderIt->second);
    }
}

void MyTreeCtrl::InitTreeCtrlIcons(){
    wxConfigBase* config = wxConfigBase::Get();
    auto TreeiconSize = config->ReadLong("Tree/IconSize", 64);
    if (TreeiconSize < 16 || TreeiconSize > 256) TreeiconSize = 64;
    m_treeIconSize = wxSize(TreeiconSize, TreeiconSize);
    m_treeImages.clear();
    char buff[4096];
    auto color = GetMyAppInstance()->GetThemeColor();

#define AS_LIST_ADD(name, svg) \
    m_treeImages.push_back(wxBitmapBundle::FromSVG(ChangeSVGColor(buff, svg, color, 73), m_treeIconSize));

    TREE_ICON_TABLE(AS_LIST_ADD)
#undef AS_LIST_ADD
    memset(m_IconCache, 0, sizeof(m_IconCache));
    std::vector<std::pair<wxTreeItemId, int>> customIconItems;
    for (const auto& [id, item] : m_idToItem){
        if (id > 0 && item.IsOk()){
            auto dataIt = m_idToData.find(id);
            if (dataIt != m_idToData.end() && dataIt->second && (dataIt->second->GetStateIcon() & 0x80)){
                customIconItems.emplace_back(item, GetIconIndex(dataIt->second->GetStateIcon(), false));
            }
        }
    }
    SetImages(m_treeImages);
    for (const auto& [item, iconIdx] : customIconItems){
        SetItemImage(item, iconIdx);
    }
}

void MyTreeCtrl::ApplyTheme(bool isDark) {
    HWND hwndTree = (HWND)GetHWND();
    if (hwndTree) {
        COLORREF bgRef = isDark ? RGB(0x1E, 0x1E, 0x1E) : RGB(0xFF, 0xFF, 0xFF);
        COLORREF fgRef = isDark ? RGB(0xD4, 0xD4, 0xD4) : RGB(0x00, 0x00, 0x00);
        TreeView_SetBkColor(hwndTree, bgRef);
        TreeView_SetTextColor(hwndTree, fgRef);
        ::SetWindowTheme(hwndTree, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
        ::SendMessageW(hwndTree, WM_THEMECHANGED, 0, 0);
    }
    SetBackgroundColour(isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);
    SetForegroundColour(isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary);
    InitTreeCtrlIcons();
    if (hwndTree) {
        ::InvalidateRect(hwndTree, NULL, TRUE);
        ::UpdateWindow(hwndTree);
    }
    Refresh();
    Update();
}

wxString MyTreeCtrl::MakePath(const wxTreeItemId& item){
    return MakePath(item, m_hiddenRoot);
}

wxString MyTreeCtrl::MakePath(const wxTreeItemId& Id, const wxTreeItemId& rootId){
    if (!Id.IsOk()){
        return wxEmptyString; // 无效节点返回空字符串
    }
    wxArrayString pathParts;
    wxTreeItemId current = Id;
    while (current.IsOk() && current != rootId){
        pathParts.Insert(GetItemText(current), 0); // 在开头插入，自动反转
        current = GetItemParent(current);
    }

    wxString path;
    for (size_t i = 0; i + 1 < pathParts.GetCount(); ++i){
        path += pathParts[i];
        path += R"(/)";
    }

    return path;
}

void MyTreeCtrl::OnChangeIconStyle(wxCommandEvent& event){
    int id = event.GetId();
    auto item = GetMenuActionTarget();
    if (!item.IsOk()) return;
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (!itemData) return;
    sqlite3* db = GetMyAppInstance()->db;
    if (id == MainFrame::MENU_ICON_CHANGE_STYLE_RESTORE){
        itemData->SetStateIcon(itemData->IsFolder() ? 1 : 0);
        SetItemImage(item, itemData->GetStateIcon());
        // 恢复默认图标时同步解除此前“锁定”样式设置的只读状态
        if (!itemData->IsFolder() && m_mainFrame && m_mainFrame->m_scintilla &&
            m_mainFrame->GetCurrentSimplebookPageID() == MainFrame::ID_ScintillaPage &&
            GetTreeItemType(item) != TrashItemID) {
            m_mainFrame->m_scintilla->SetReadOnly(false);
            m_mainFrame->SyncFindBarReadOnlyState();
        }
        UpdateStateIcon(db, item);
        return;
    }
    auto stateicon = itemData->GetStateIcon();
    auto newStyle = id - MainFrame::MENU_ICON_CHANGE_STYLE_BASE;
    const bool isScintillaPage = m_mainFrame && m_mainFrame->GetCurrentSimplebookPageID() == MainFrame::ID_ScintillaPage;
    if (isScintillaPage && newStyle == TREE_ICON_STYLE_LOCKED){
        if (!SaveEditableNoteBeforeMutation(item, L"保存笔记失败，已取消锁定")){
            return;
        }
    }
    //修改过样式
    if (stateicon & 0x80){
        //覆写样式位
        itemData->SetStateIcon((stateicon & ~0xF) | newStyle);
    } else{
        itemData->SetStateIcon(0x80 | (6 << 4) | newStyle);
    }
    SetItemImage(item, GetIconIndex(itemData->GetStateIcon()));
    //在这里手动发送一个事件通知stc切换可写状态
    if (isScintillaPage && m_mainFrame->m_scintilla){
        if (newStyle == TREE_ICON_STYLE_LOCKED){
            m_mainFrame->m_scintilla->SetReadOnly(true);
        } else{
            m_mainFrame->m_scintilla->SetReadOnly(false);
        }
        m_mainFrame->SyncFindBarReadOnlyState();
    }
    UpdateStateIcon(db, item);
}

void MyTreeCtrl::OnChangeIconColor(wxCommandEvent& event){
    int id = event.GetId() - MainFrame::MENU_ICON_CHANGE_COLOR_BASE;
    auto item = GetMenuActionTarget();
    if (!item.IsOk()) return;
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (!itemData) return;
    sqlite3* db = GetMyAppInstance()->db;
    auto stateicon = itemData->GetStateIcon();
    //修改过样式
    if (stateicon & 0x80){
        itemData->SetStateIcon((stateicon & ~0x70) | (id << 4));
    } else{
        itemData->SetStateIcon(0x80 | (id << 4) | (itemData->IsFolder() ? 1 : 0));
    }
    SetItemImage(item, GetIconIndex(itemData->GetStateIcon()));
    UpdateStateIcon(db, item);
}

bool MyTreeCtrl::IsTreeItemAlive(const wxTreeItemId& target) const{
    if (!target.IsOk() || !m_hiddenRoot.IsOk()){
        return false;
    }
    // 仅从存活根节点向下遍历校验句柄，绝不对可能已被 Delete() 释放的野句柄调用 Win32 API
    std::vector<wxTreeItemId> stack{ m_hiddenRoot };
    while (!stack.empty()){
        wxTreeItemId cur = stack.back();
        stack.pop_back();
        if (cur == target){
            return true;
        }
        wxTreeItemIdValue cookie;
        for (wxTreeItemId ch = GetFirstChild(cur, cookie); ch.IsOk(); ch = GetNextChild(cur, cookie)){
            stack.push_back(ch);
        }
    }
    return false;
}

std::optional<MyTreeCtrl::NavHistoryKey> MyTreeCtrl::MakeHistoryKey(const wxTreeItemId& item){
    if (!item.IsOk()){
        return std::nullopt;
    }
    return MakeHistoryKey(item, GetTreeItemType(item));
}

std::optional<MyTreeCtrl::NavHistoryKey> MyTreeCtrl::MakeHistoryKey(const wxTreeItemId& item, int itemType) const{
    if (!item.IsOk() || itemType == ErrorTypeID || itemType == HiddenRootID){
        return std::nullopt;
    }
    switch (itemType){
    case FolderRootID:
    case TrashRootID:
    case TagsRootID:
    case RecentRootID:
    case SearchRootID:
    case WebCollectionRootID:
        return NavHistoryKey{ NavHistoryKey::Kind::PathOrRoot, itemType };
    case RecentCreatedID:
    case RecentModifiedID:
    case RecentAccessedID:
        return NavHistoryKey{ NavHistoryKey::Kind::RecentSub, itemType };
    case TagItemID: {
        auto* itemData = static_cast<MyTreeItemData*>(GetItemData(item));
        if (!itemData || itemData->GetID() <= 0){
            return std::nullopt;
        }
        return NavHistoryKey{ NavHistoryKey::Kind::Tag, itemData->GetID() };
    }
    case FolderItemID:
    case TrashItemID:
    case WebCollectionItemID: {
        auto* itemData = static_cast<MyTreeItemData*>(GetItemData(item));
        if (!itemData || itemData->GetID() <= 0){
            return std::nullopt;
        }
        return NavHistoryKey{ NavHistoryKey::Kind::PathOrRoot, itemData->GetID() };
    }
    default:
        return std::nullopt;
    }
}

bool MyTreeCtrl::IsHistoryKeyAlive(const NavHistoryKey& key) const{
    switch (key.kind){
    case NavHistoryKey::Kind::PathOrRoot: {
        auto it = m_idToItem.find(key.id);
        return it != m_idToItem.end() && it->second.IsOk();
    }
    case NavHistoryKey::Kind::Tag: {
        auto rootIt = m_idToItem.find(TagsRootID);
        return rootIt != m_idToItem.end() && rootIt->second.IsOk() && m_TagsList.find(key.id) != m_TagsList.end();
    }
    case NavHistoryKey::Kind::RecentSub: {
        auto rootIt = m_idToItem.find(RecentRootID);
        return rootIt != m_idToItem.end() && rootIt->second.IsOk();
    }
    }
    return false;
}

wxTreeItemId MyTreeCtrl::ResolveHistoryKeyToItem(const NavHistoryKey& key) const{
    switch (key.kind){
    case NavHistoryKey::Kind::PathOrRoot: {
        auto it = m_idToItem.find(key.id);
        if (it != m_idToItem.end() && it->second.IsOk()){
            return it->second;
        }
        return wxTreeItemId();
    }
    case NavHistoryKey::Kind::Tag: {
        auto rootIt = m_idToItem.find(TagsRootID);
        if (rootIt == m_idToItem.end() || !rootIt->second.IsOk() || m_TagsList.find(key.id) == m_TagsList.end()){
            return wxTreeItemId();
        }
        wxTreeItemIdValue cookie;
        for (wxTreeItemId ch = GetFirstChild(rootIt->second, cookie); ch.IsOk(); ch = GetNextChild(rootIt->second, cookie)){
            auto* data = static_cast<MyTreeItemData*>(GetItemData(ch));
            if (data && data->GetID() == key.id){
                return ch;
            }
        }
        return wxTreeItemId();
    }
    case NavHistoryKey::Kind::RecentSub: {
        auto rootIt = m_idToItem.find(RecentRootID);
        if (rootIt == m_idToItem.end() || !rootIt->second.IsOk()){
            return wxTreeItemId();
        }
        wxTreeItemIdValue cookie;
        for (wxTreeItemId ch = GetFirstChild(rootIt->second, cookie); ch.IsOk(); ch = GetNextChild(rootIt->second, cookie)){
            auto* data = static_cast<MyTreeItemData*>(GetItemData(ch));
            if (data && data->GetID() == key.id){
                return ch;
            }
        }
        return wxTreeItemId();
    }
    }
    return wxTreeItemId();
}

bool MyTreeCtrl::SelectHistoryTarget(const NavHistoryKey& key){
    const wxTreeItemId target = ResolveHistoryKeyToItem(key);
    if (!target.IsOk()){
        return false;
    }
    struct ScopedNavGuard {
        bool& flag;
        bool previous;
        explicit ScopedNavGuard(bool& f) : flag(f), previous(f) { flag = true; }
        ~ScopedNavGuard() { flag = previous; }
    };
    const uint64_t beforeGen = m_selectionGeneration;
    ScopedNavGuard guard(m_navigatingHistory);
    EnsureVisible(target);
    SelectItem(target);
    return m_selectionGeneration != beforeGen || GetSelection() == target;
}

bool MyTreeCtrl::SelectPrevItem(){
    auto isAlive = [this](const NavHistoryKey& key) {
        return IsHistoryKeyAlive(key);
    };
    return m_navHistory.NavigateBack(isAlive, [this](const NavHistoryKey& target) {
        return SelectHistoryTarget(target);
    });
}

bool MyTreeCtrl::SelectNextItem(){
    auto isAlive = [this](const NavHistoryKey& key) {
        return IsHistoryKeyAlive(key);
    };
    return m_navHistory.NavigateForward(isAlive, [this](const NavHistoryKey& target) {
        return SelectHistoryTarget(target);
    });
}

bool MyTreeCtrl::CanSelectPrevItem(){
    return m_navHistory.CanGoBack([this](const NavHistoryKey& key) {
        return IsHistoryKeyAlive(key);
    });
}

bool MyTreeCtrl::CanSelectNextItem(){
    return m_navHistory.CanGoForward([this](const NavHistoryKey& key) {
        return IsHistoryKeyAlive(key);
    });
}

std::vector<QuickSwitchEntry> MyTreeCtrl::CollectQuickSwitchEntries(int recentLimit){
    std::vector<QuickSwitchEntry> entries;
    if (!m_hiddenRoot.IsOk()){
        return entries;
    }

    // 单次遍历收集所有存活的树节点句柄，与 IsTreeItemAlive 语义一致且避免 O(N^2) 开销
    std::unordered_set<wxTreeItemIdValue> aliveItems;
    std::vector<wxTreeItemId> stack{ m_hiddenRoot };
    while (!stack.empty()){
        wxTreeItemId cur = stack.back();
        stack.pop_back();
        aliveItems.insert(cur.GetID());
        wxTreeItemIdValue cookie;
        for (wxTreeItemId ch = GetFirstChild(cur, cookie); ch.IsOk(); ch = GetNextChild(cur, cookie)){
            stack.push_back(ch);
        }
    }

    std::unordered_map<int, int> recentRankMap;
    auto* app = GetMyAppInstance();
    if (app && app->db && recentLimit > 0){
        auto recentIds = GetRecentNotes(app->db, 2, recentLimit);
        recentRankMap.reserve(recentIds.size());
        for (size_t i = 0; i < recentIds.size(); ++i){
            recentRankMap.emplace(recentIds[i], static_cast<int>(i));
        }
    }

    entries.reserve(m_idToData.size());
    for (const auto& [pathId, data] : m_idToData){
        if (pathId <= 0 || data == nullptr){
            continue;
        }
        if (data->IsFolder() || data->IsTrashed() || data->GetNoteID() <= 0){
            continue;
        }
        auto itemIt = m_idToItem.find(pathId);
        if (itemIt == m_idToItem.end() || !itemIt->second.IsOk()){
            continue;
        }
        if (aliveItems.find(itemIt->second.GetID()) == aliveItems.end()){
            continue;
        }

        QuickSwitchEntry entry;
        entry.pathId = pathId;
        entry.title = data->GetName();
        if (entry.title.IsEmpty()){
            entry.title = GetItemText(itemIt->second);
        }
        entry.breadcrumb = MakePath(itemIt->second);
        if (entry.breadcrumb.EndsWith(L"/")){
            entry.breadcrumb.RemoveLast();
        }
        auto rankIt = recentRankMap.find(pathId);
        if (rankIt != recentRankMap.end()){
            entry.recentRank = rankIt->second;
        }
        entries.push_back(std::move(entry));
    }

    return entries;
}

bool MyTreeCtrl::SelectNoteById(int pathId){
    if (pathId <= 0){
        return false;
    }
    auto itemIt = m_idToItem.find(pathId);
    if (itemIt == m_idToItem.end() || !itemIt->second.IsOk() || !IsTreeItemAlive(itemIt->second)){
        return false;
    }
    auto dataIt = m_idToData.find(pathId);
    if (dataIt != m_idToData.end() && dataIt->second != nullptr){
        if (dataIt->second->IsFolder() || dataIt->second->IsTrashed()){
            return false;
        }
    }
    EnsureVisible(itemIt->second);
    SelectItem(itemIt->second);
    return true;
}

void MyTreeCtrl::PostEventToCardViewPanel(const wxTreeItemId& currentItem){
    auto data = static_cast<MyTreeItemData*>(GetItemData(currentItem));
    if (!data || !data->IsFolder()) return;

    sqlite3* db = GetMyAppInstance()->db;

    m_mainFrame->switchToCardViewPanel();
    auto cardList = std::make_shared<std::vector<CardData>>();
    if (!LoadFolderCardList(db, currentItem, *cardList)){
        return;
    }
    CardViewContext context;
    int itemType = GetTreeItemType(currentItem);
    context.title = GetItemText(currentItem);
    if (itemType == TrashRootID || itemType == TrashItemID){
        context.kind = CardViewKind::Trash;
        context.canEmptyTrash = (itemType == TrashRootID);
    } else{
        context.kind = CardViewKind::Folder;
        context.canCreateNote = (itemType == FolderRootID || itemType == FolderItemID);
    }
    const uint64_t generation = AdvanceSelectionGeneration();
    ShowFolderContentEvent evt(EVT_SHOW_FOLDER_CONTENT, GetId(), generation, std::move(cardList), std::move(context));
    wxPostEvent(m_mainFrame->m_cardViewPanel, evt);
}

void MyTreeCtrl::PostTagsRootToCardViewPanel(const wxTreeItemId& currentItem){
    if (!m_mainFrame || !m_mainFrame->m_cardViewPanel || !currentItem.IsOk() || !IsTreeItemAlive(currentItem)) return;
    sqlite3* db = GetMyAppInstance()->db;

    m_mainFrame->switchToCardViewPanel();
    auto cardList = std::make_shared<std::vector<CardData>>();
    std::unordered_map<int, wxString> tagNotesMap;

    if (db){
        const char* sql =
            "SELECT pt.TAG_ID, p.NAME "
            "FROM PATHS_TAGS pt "
            "JOIN PATHS p ON pt.PATH_ID = p.ID "
            "WHERE p.TRASHED = 0 "
            "ORDER BY pt.TAG_ID, pt.rowid;";
        SqliteStmt stmt(db, sql);
        if (!stmt.ok()){
            _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
            return;
        }
        int rc = SQLITE_OK;
        while ((rc = stmt.step()) == SQLITE_ROW){
            int tagID = sqlite3_column_int(stmt.get(), 0);
            const unsigned char* nameCol = sqlite3_column_text(stmt.get(), 1);
            if (nameCol){
                auto& notesText = tagNotesMap[tagID];
                if (!notesText.IsEmpty()){
                    notesText += "\n";
                }
                notesText += wxString::FromUTF8(reinterpret_cast<const char*>(nameCol));
            }
        }
        if (rc != SQLITE_DONE){
            _wxLogError("SQL step failed: %s", sqlite3_errmsg(db));
            return;
        }
    }

    wxTreeItemIdValue childcookie;
    for (auto&& it = GetFirstChild(currentItem, childcookie); it.IsOk(); it = GetNextChild(currentItem, childcookie)){
        auto childData = static_cast<MyTreeItemData*>(GetItemData(it));
        if (!childData) continue;
        wxString content;
        auto tagIt = tagNotesMap.find(childData->GetID());
        if (tagIt != tagNotesMap.end()){
            content = tagIt->second;
        }
        CardData cardData{ 0, childData->GetName(), "", "", CutStringForPreview(content), childData->GetID(), it, -1 };
        cardList->push_back(std::move(cardData));
    }
    CardViewContext context;
    context.kind = CardViewKind::TagsRoot;
    context.title = GetItemText(currentItem);
    context.canCreateTag = true;
    const uint64_t generation = GetSelectionGeneration();
    ShowFolderContentEvent evt(EVT_SHOW_FOLDER_CONTENT, GetId(), generation, std::move(cardList), std::move(context));
    wxPostEvent(m_mainFrame->m_cardViewPanel, evt);
}

void MyTreeCtrl::PostTagItemToCardViewPanel(const wxTreeItemId& currentItem){
    if (!m_mainFrame || !m_mainFrame->m_cardViewPanel || !currentItem.IsOk() || !IsTreeItemAlive(currentItem)) return;
    auto* itemData = static_cast<MyTreeItemData*>(GetItemData(currentItem));
    if (!itemData) return;
    sqlite3* db = GetMyAppInstance()->db;

    m_mainFrame->switchToCardViewPanel();
    auto cardList = std::make_shared<std::vector<CardData>>();
    auto tagItemID = itemData->GetID();

    if (db && tagItemID >= 1){
        const char* sql =
            "SELECT pt.PATH_ID, "
            "       substr(n.CONTENT, 1, " MAX_PREVIEW_FETCH_LEN_STR "), "
            "       n.MODIFY_TIME, "
            "       (SELECT GROUP_CONCAT(t.TAG_NAME, ', ') "
            "          FROM PATHS_TAGS pt2 "
            "          JOIN TAGS t ON pt2.TAG_ID = t.ID "
            "         WHERE pt2.PATH_ID = p.ID) AS TAGS "
            "FROM PATHS_TAGS pt "
            "JOIN PATHS p ON pt.PATH_ID = p.ID "
            "JOIN NOTES n ON n.ID = p.NOTE_ID "
            "WHERE pt.TAG_ID = ? AND p.TRASHED = 0;";
        SqliteStmt stmt(db, sql);
        if (!stmt.ok()){
            _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
            return;
        }
        if (stmt.bindInt(1, tagItemID) != SQLITE_OK){
            _wxLogError("SQL bind failed: %s", sqlite3_errmsg(db));
            return;
        }

        int rc = SQLITE_OK;
        while ((rc = stmt.step()) == SQLITE_ROW){
            int id = sqlite3_column_int(stmt.get(), 0);
            if (m_idToItem.count(id) == 0 || m_idToData.count(id) == 0) continue;
            auto childItem = m_idToItem[id];
            auto childData = m_idToData[id];

            const unsigned char* cCol = sqlite3_column_text(stmt.get(), 1);
            wxString noteContent = cCol ? wxString::FromUTF8(reinterpret_cast<const char*>(cCol)) : wxString();
            wxString noteTimestamp = CovertToLocalTime(reinterpret_cast<const char*>(sqlite3_column_text(stmt.get(), 2)));
            const unsigned char* tagsCol = sqlite3_column_text(stmt.get(), 3);
            wxString noteTags = (tagsCol && tagsCol[0] != '\0') ? wxString::FromUTF8(reinterpret_cast<const char*>(tagsCol)) : wxString(L"无标签");

            CardData cardData{ 1, childData->GetName(), L"标签：" + noteTags, L"修改时间：" + noteTimestamp, CutStringForPreview(noteContent), childData->GetID(), childItem, childData->GetNoteID() };
            cardList->push_back(std::move(cardData));
        }
        if (rc != SQLITE_DONE){
            _wxLogError("SQL step failed: %s", sqlite3_errmsg(db));
            return;
        }
    }

    CardViewContext context;
    context.kind = CardViewKind::TagItem;
    context.title = itemData->GetName();
    const uint64_t generation = GetSelectionGeneration();
    ShowFolderContentEvent evt(EVT_SHOW_FOLDER_CONTENT, GetId(), generation, std::move(cardList), std::move(context));
    wxPostEvent(m_mainFrame->m_cardViewPanel, evt);
}

void MyTreeCtrl::PostRecentToCardViewPanel(const wxTreeItemId& currentItem, int itemType){
    if (!m_mainFrame || !m_mainFrame->m_cardViewPanel || !currentItem.IsOk() || !IsTreeItemAlive(currentItem)) return;
    sqlite3* db = GetMyAppInstance()->db;

    m_mainFrame->switchToCardViewPanel();
    auto cardList = std::make_shared<std::vector<CardData>>();
    const uint64_t generation = GetSelectionGeneration();

    if (itemType == RecentRootID){
        CardViewContext context;
        context.kind = CardViewKind::Recent;
        context.title = GetItemText(currentItem);
        ShowFolderContentEvent evt(EVT_SHOW_FOLDER_CONTENT, GetId(), generation, std::move(cardList), std::move(context));
        wxPostEvent(m_mainFrame->m_cardViewPanel, evt);
        return;
    }

    const char* timeField = nullptr;
    const wchar_t* timePrefix = nullptr;
    if (itemType == RecentCreatedID){
        timeField = "NOTES.CREATE_TIME";
        timePrefix = L"创建时间：";
    } else if (itemType == RecentModifiedID){
        timeField = "NOTES.MODIFY_TIME";
        timePrefix = L"修改时间：";
    } else if (itemType == RecentAccessedID){
        m_mainFrame->FlushPendingAccessTime();
        timeField = "NOTES.ACCESS_TIME";
        timePrefix = L"访问时间：";
    } else{
        return;
    }

    int maxCount = m_mainFrame->m_recentMaxCount;
    if (maxCount < 5) maxCount = 5;
    cardList->reserve(maxCount);

    if (db){
        wxString sql = wxString::Format(
            "SELECT r.PATH_ID, substr(n.CONTENT, 1, " MAX_PREVIEW_FETCH_LEN_STR "), r.TS "
            "FROM ("
            "    SELECT NOTES.ID, NOTES.PATH_ID, %s AS TS "
            "    FROM NOTES "
            "    JOIN PATHS ON NOTES.PATH_ID = PATHS.ID "
            "    WHERE PATHS.TRASHED = 0 "
            "    ORDER BY %s DESC LIMIT ?"
            ") r "
            "JOIN NOTES n ON n.ID = r.ID;",
            timeField, timeField
        );
        SqliteStmt stmt(db, sql.mb_str(wxConvUTF8));
        if (!stmt.ok()){
            _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
            return;
        }
        if (stmt.bindInt(1, maxCount) != SQLITE_OK){
            _wxLogError("SQL bind failed: %s", sqlite3_errmsg(db));
            return;
        }

        int rc = SQLITE_OK;
        while ((rc = stmt.step()) == SQLITE_ROW){
            int id = sqlite3_column_int(stmt.get(), 0);
            if (m_idToItem.count(id) == 0 || m_idToData.count(id) == 0) continue;
            auto childItem = m_idToItem[id];
            auto childData = m_idToData[id];

            wxString notePath = MakePath(childItem);
            const unsigned char* cCol = sqlite3_column_text(stmt.get(), 1);
            wxString noteContent = cCol ? wxString::FromUTF8(reinterpret_cast<const char*>(cCol)) : wxString();
            wxString datetime = wxString(timePrefix) + CovertToLocalTime(reinterpret_cast<const char*>(sqlite3_column_text(stmt.get(), 2)));

            CardData cardData{ 1, childData->GetName(), L"位置：" + notePath, datetime, CutStringForPreview(noteContent), childData->GetID(), childItem, childData->GetNoteID() };
            cardList->push_back(std::move(cardData));
        }
        if (rc != SQLITE_DONE){
            _wxLogError("SQL step failed: %s", sqlite3_errmsg(db));
            return;
        }
    }

    CardViewContext context;
    context.kind = CardViewKind::Recent;
    context.title = GetItemText(currentItem);
    ShowFolderContentEvent evt(EVT_SHOW_FOLDER_CONTENT, GetId(), generation, std::move(cardList), std::move(context));
    wxPostEvent(m_mainFrame->m_cardViewPanel, evt);
}

void MyTreeCtrl::RefreshCardViewForSelection(const wxTreeItemId& selection){
    if (!selection.IsOk() || !IsTreeItemAlive(selection)) return;
    int itemType = GetTreeItemType(selection);
    switch (itemType){
    case FolderRootID:
    case TrashRootID:
    case FolderItemID:
    case TrashItemID:
    case WebCollectionRootID:
    case WebCollectionItemID:
        PostEventToCardViewPanel(selection);
        break;
    case SearchRootID:
    {
        auto* searchRootData = static_cast<MyTreeItemData*>(GetItemData(selection));
        if (searchRootData){
            RunGlobalSearch(searchRootData->GetName());
        }
        break;
    }
    case TagsRootID:
        PostTagsRootToCardViewPanel(selection);
        break;
    case TagItemID:
        PostTagItemToCardViewPanel(selection);
        break;
    case RecentRootID:
    case RecentAccessedID:
    case RecentCreatedID:
    case RecentModifiedID:
        PostRecentToCardViewPanel(selection, itemType);
        break;
    default:
        break;
    }
}

int MyTreeCtrl::GetIconIndex(int stateicon, bool refreshImages){
    if ((stateicon & 0x80) == 0) return stateicon;
    int index_icon = stateicon & 0xF;
    int index_color = (stateicon >> 4) & 0x7;
    if (index_icon >= 12 || index_color >= 8){
        return 0;
    }
    if (m_IconCache[index_icon][index_color]) return m_IconCache[index_icon][index_color];
    if (m_treeImages.empty() || !m_treeIconSize.IsFullySpecified() || m_treeIconSize.GetWidth() <= 0 || m_treeIconSize.GetHeight() <= 0){
        return 0;
    }
    char buff[4096];
    const char* color = nullptr;
    const char* svgStr = nullptr;
    switch (index_icon){
    case 0:svgStr = TREE_ICON_STYLE_NOTE; break;
    case 1:svgStr = TREE_ICON_STYLE_FOLDER; break;
    case 2:svgStr = TREE_ICON_STYLE_2; break;
    case 3:svgStr = TREE_ICON_STYLE_3; break;
    case 4:svgStr = TREE_ICON_STYLE_4; break;
    case 5:svgStr = TREE_ICON_STYLE_5; break;
    case 6:svgStr = TREE_ICON_STYLE_6; break;
    case 7:svgStr = TREE_ICON_STYLE_7; break;
    case 8:svgStr = TREE_ICON_STYLE_8; break;
    case 9:svgStr = TREE_ICON_STYLE_9; break;
    case 10:svgStr = TREE_ICON_STYLE_10; break;
    case 11:svgStr = TREE_ICON_STYLE_11; break;

        //最多16个样式
    }
    switch (index_color){
    case 0:color = TREE_ICON_COLOR_0; break;
    case 1:color = TREE_ICON_COLOR_1; break;
    case 2:color = TREE_ICON_COLOR_2; break;
    case 3:color = TREE_ICON_COLOR_3; break;
    case 4:color = TREE_ICON_COLOR_4; break;
    case 5:color = TREE_ICON_COLOR_5; break;
    case 6:color = TREE_ICON_COLOR_6; break;
    case 7:color = TREE_ICON_COLOR_7; break;
        //最多8个样式
    }
    int newIndex = static_cast<int>(m_treeImages.size());
    m_treeImages.push_back(wxBitmapBundle::FromSVG(ChangeSVGColor(buff, svgStr, color, 73), m_treeIconSize));
    m_IconCache[index_icon][index_color] = newIndex;
    if (refreshImages){
        SetImages(m_treeImages);
    }
    return newIndex;
}

void MyTreeCtrl::EnsureTrashLoaded(){
    if (m_trashLoaded) return;
    m_trashLoaded = true;
    if (!m_idToItem.count(TrashRootID) || !m_idToItem[TrashRootID].IsOk()){
        m_pendingTrashChildren.clear();
        return;
    }
    Freeze();
    std::function<void(int, const wxTreeItemId&)> appendTrash = [&](int parentID, const wxTreeItemId& parentTreeId){
        auto it = m_pendingTrashChildren.find(parentID);
        if (it == m_pendingTrashChildren.end()) return;
        for (const auto& record : it->second){
            MyTreeItemData* data = new MyTreeItemData(record);
            m_idToData[record.ID] = data;
            wxTreeItemId itemId = AppendItem(parentTreeId, record.name, GetIconIndex(record.stateIcon), -1, data);
            m_idToItem[record.ID] = itemId;
            appendTrash(record.ID, itemId);
        }
    };
    appendTrash(TrashRootID, m_idToItem[TrashRootID]);
    if (GetChildrenCount(m_idToItem[TrashRootID], false) == 0){
        SetItemHasChildren(m_idToItem[TrashRootID], false);
    }
    m_pendingTrashChildren.clear();
    Thaw();
}

void MyTreeCtrl::OnItemExpanding(wxTreeEvent& event){
    wxTreeItemId item = event.GetItem();
    if (!m_trashLoaded && m_idToItem.count(TrashRootID) && item == m_idToItem[TrashRootID]){
        EnsureTrashLoaded();
    }
    event.Skip();
}


wxString MyTreeCtrl::GetNoteContentTextOnly(sqlite3* db, wxTreeItemId item){
    if (!db || !item.IsOk() || !IsTreeItemAlive(item)){
        return wxEmptyString;
    }
    auto* itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (itemData == nullptr || itemData->GetNoteID() <= 0){
        return wxEmptyString;
    }

    std::string contentUtf8;
    std::string errMsg;
    if (!NoteReadHelper::LoadNoteContentOnly(db, itemData->GetNoteID(), contentUtf8, &errMsg)){
        _wxLogError("No note content found or query failed: %s", errMsg.c_str());
        return wxEmptyString;
    }
    return wxString::FromUTF8(contentUtf8.data(), contentUtf8.size());
}