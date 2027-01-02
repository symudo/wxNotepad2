#include "pch.h"

#include "App.h"
#include "events.h"
#include "mainFrame.h"
#include "MyCardViewPanel.h"
#include "CardMenuActionHelper.h"
#include "CardViewHelpers.h"
#include "MyTreeCtrl.h"
#include "Dialogs.h"
#include "NoteReadHelper.h"
#include "Helper.h"
#include "NoteLinkDb.h"
#include "NoteExportHelper.h"
#include "StyleCodec.h"
#include "TreeSaveGate.h"
#include "SVG_ICON.h"
#include "SqliteGuard.h"
#include "SqliteTransactionGuard.h"
#include <algorithm>
#include <commctrl.h>
#include <memory>
#include <string>
#include <wx/weakref.h>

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
    sqlite3* db = GetMyAppInstance()->db;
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
    wxTreeItemId recentCreatedItem = AppendItem(recentRootItem, L"最近创建", TreeIcon::ICON_HISTORY, -1, recentCreatedData);
    wxTreeItemId recentModifiedItem = AppendItem(recentRootItem, L"最近修改", TreeIcon::ICON_HISTORY, -1, recentModifiedData);
    wxTreeItemId recentAccessedItem = AppendItem(recentRootItem, L"最近访问", TreeIcon::ICON_HISTORY, -1, recentAccessedData);
    Thaw();
    //SelectItem(recentRootItem);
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
    sqlite3* db = GetMyAppInstance()->db;
    Freeze();
    MyTreeItemData* tagsRootData = new MyTreeItemData(TagsRootID, HiddenRootID, L"标签", 2, TreeIcon::ICON_TAGS, -1, true, false, false);
    wxTreeItemId tagsRootItem = InsertItem(m_hiddenRoot, m_idToItem[TrashRootID], L"标签", TreeIcon::ICON_TAGS, -1, tagsRootData);
    //只把标签根加入到map，以便读取（id不重复）；标签不加入map
    m_idToData[TagsRootID] = tagsRootData;
    m_idToItem[TagsRootID] = tagsRootItem;

    int id;
    wxString name;
    for (const auto& [id, name] : m_TagsList){
        MyTreeItemData* tagData = new MyTreeItemData(id, TagsRootID, name, 0, TreeIcon::ICON_TAG, -1, true, false, false);
        wxTreeItemId tagItem = AppendItem(tagsRootItem, name, TreeIcon::ICON_TAG, -1, tagData);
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
    //是否启用Extension功能
    /*wxConfigBase* config = wxConfigBase::Get();
    bool enableWebCollection = config->ReadBool("Tree/EnableWebCollection", false);*/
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
                if (typeBit & 4)focusItemId = record.ID;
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
        if (m_idToItem.count(i))Expand(m_idToItem[i]);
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
    //Bind(wxEVT_MENU, &MyTreeCtrl::OnDeleteItem, this, MainFrame::MENU_DELETE_EXTENSION);
}

void MyTreeCtrl::OnBeginLabelEdit(wxTreeEvent& event){
    //可重命名的节点，包括[全部]中的节点、tags节点、扩展节点
    auto itemType = GetTreeItemType(event.GetItem());
    if ((itemType == FolderItemID) || (itemType == TagItemID) || (itemType == WebCollectionItemID)){
        event.Skip();
    } else{
        event.Veto();
    }
}

void MyTreeCtrl::CommitPendingLabelEdit(){
    if (GetEditControl()){
        ::SendMessage((HWND)GetHWND(), TVM_ENDEDITLABELNOW, FALSE, 0);
    }
}

void MyTreeCtrl::ScheduleEditLabel(const wxTreeItemId& item){
    wxWeakRef<MyTreeCtrl> self(this);
    CallAfter([self, item](){
        if (self && !self->IsBeingDeleted() && item.IsOk()){
            self->EditLabel(item);
        }
    });
}

void MyTreeCtrl::ScheduleSetItemText(const wxTreeItemId& item, const wxString& text){
    wxWeakRef<MyTreeCtrl> self(this);
    CallAfter([self, item, text](){
        if (self && !self->IsBeingDeleted() && item.IsOk()){
            self->SetItemText(item, text);
        }
    });
}

void MyTreeCtrl::OnEndLabelEdit(wxTreeEvent& event){
    // 获取编辑的节点和标签
    wxTreeItemId itemId = event.GetItem();
    if (IsBeingDeleted() || !m_mainFrame || m_mainFrame->IsBeingDeleted()){
        return;
    }
    if (event.IsEditCancelled() || !itemId.IsOk()){
        return;
    }
    auto itemType = GetTreeItemType(itemId);
    bool fileModified = GetItemText(itemId).EndsWith("*");
    wxString newName = event.GetLabel();
    newName = SanitizeName(newName);
    if (newName.IsEmpty()){
        event.Veto();
        return;
    }

    // 获取节点数据并检查名称是否变化
    MyTreeItemData* data = static_cast<MyTreeItemData*>(GetItemData(itemId));
    if (!data){
        event.Veto();
        return;
    }
    auto oldName = data->GetName();
    if (oldName == newName){
        event.Veto();
        return;
    }

    if ((itemType == FolderItemID || itemType == WebCollectionItemID) && !data->IsFolder()){
        if (newName.Find(L'|') != wxNOT_FOUND || newName.Find(L']') != wxNOT_FOUND || newName.Find(L'[') != wxNOT_FOUND){
            int answer = wxMessageBox(
                L"笔记标题包含双链语法保留字符（\"|\"、\"[\" 或 \"]\"），可能导致 [[...]] 内部链接无法正确解析。\n是否仍要重命名为该标题？",
                L"双链标题字符提示",
                wxYES_NO | wxNO_DEFAULT | wxICON_WARNING,
                this);
            if (answer != wxYES){
                event.Veto();
                return;
            }
        }
        if (m_mainFrame){
            m_mainFrame->SaveCurrentNoteIfModified();
            fileModified = GetItemText(itemId).EndsWith("*");
        }
    }

    //开始数据库事务
    sqlite3* db = GetMyAppInstance()->db;
    if (!db){
        event.Veto();
        return;
    }

    //处理 PATHS 或 TAGS 表的更新
    if ((itemType == FolderItemID) || (itemType == WebCollectionItemID)){
        bool commitOk = false;
        std::vector<int> modifiedPathIds;
        {
            SqliteTransactionGuard tx(db);
            if (!tx.IsActive()){
                _wxLogError("SQL begin error in OnEndLabelEdit: %s", tx.LastErrorMessage().c_str());
            } else {
                // PATHS 表更新
                const char* sql = "UPDATE PATHS SET NAME = ? WHERE ID = ?;";
                bool stepOk = false;
                {
                    SqliteStmt stmt(db, sql);
                    if (!stmt.ok()){
                        _wxLogError("SQL prepare error: %s", sqlite3_errmsg(db));
                    } else if (stmt.bindText(1, newName.utf8_str()) != SQLITE_OK ||
                               stmt.bindInt(2, data->GetID()) != SQLITE_OK){
                        _wxLogError("SQL bind error: %s", sqlite3_errmsg(db));
                    } else if (stmt.step() != SQLITE_DONE){
                        _wxLogError("SQL step error: %s", sqlite3_errmsg(db));
                    } else {
                        stepOk = true;
                    }
                }
                if (stepOk && !data->IsFolder()){
                    if (!NoteLinkDb::SyncLinksOnNoteRenameInTxn(
                            db,
                            data->GetID(),
                            WxStringToUtf8StdString(oldName),
                            WxStringToUtf8StdString(newName),
                            &modifiedPathIds)){
                        _wxLogError("SQL link rename sync error: %s", sqlite3_errmsg(db));
                        stepOk = false;
                    }
                }
                if (stepOk){
                    if (!tx.Commit()){
                        _wxLogError("SQL commit error in OnEndLabelEdit: %s", tx.LastErrorMessage().c_str());
                    } else {
                        commitOk = true;
                    }
                }
            }
        }
        if (!commitOk){
            event.Veto();
            wxMessageBox(L"重命名失败：数据库保存出错，更改已回滚。", L"重命名失败", wxOK | wxICON_ERROR, m_mainFrame);
            return;
        }
        data->SetName(newName);
        wxString displayName = fileModified ? (newName + "*") : newName;
        event.Veto();
        ScheduleSetItemText(itemId, displayName);
        if (m_mainFrame){
            int activePathId = m_mainFrame->GetCurrentPathID();
            if (activePathId > 0 && m_mainFrame->m_scintilla &&
                std::find(modifiedPathIds.begin(), modifiedPathIds.end(), activePathId) != modifiedPathIds.end()){
                m_mainFrame->m_scintilla->ApplyWikiLinkRenameInPlace(oldName, newName);
            }
            m_mainFrame->RefreshBacklinks();
        }
        return;
    } else{
        // 检查 m_TagsList 中 newName 是否重复
        auto it = std::find_if(m_TagsList.begin(), m_TagsList.end(),
            [newName, data](const std::pair<int, wxString>& pair){
                return pair.second == newName && pair.first != data->GetID();
            });
        if (it != m_TagsList.end()){
            _wxLogError("Tag name '%s' already exists", newName);
            event.Veto();
            return;
        }

        bool commitOk = false;
        bool duplicateTag = false;
        {
            SqliteTransactionGuard tx(db);
            if (!tx.IsActive()){
                _wxLogError("SQL begin error in OnEndLabelEdit (TAGS): %s", tx.LastErrorMessage().c_str());
            } else {
                // TAGS 表更新
                const char* sql = "UPDATE TAGS SET TAG_NAME = ? WHERE ID = ?;";
                bool stepOk = false;
                {
                    SqliteStmt stmt(db, sql);
                    if (!stmt.ok()){
                        _wxLogError("SQL prepare error: %s", sqlite3_errmsg(db));
                    } else if (stmt.bindText(1, newName.utf8_str()) != SQLITE_OK ||
                               stmt.bindInt(2, data->GetID()) != SQLITE_OK){
                        _wxLogError("SQL bind error: %s", sqlite3_errmsg(db));
                    } else {
                        int rc = stmt.step();
                        if (rc != SQLITE_DONE){
                            if (rc == SQLITE_CONSTRAINT){
                                duplicateTag = true;
                                _wxLogError("Tag name '%s' already exists in TAGS table", newName);
                            } else{
                                _wxLogError("SQL step error: %s", sqlite3_errmsg(db));
                            }
                        } else {
                            stepOk = true;
                        }
                    }
                }
                if (stepOk){
                    if (!tx.Commit()){
                        _wxLogError("SQL commit error in OnEndLabelEdit (TAGS): %s", tx.LastErrorMessage().c_str());
                    } else {
                        commitOk = true;
                    }
                }
            }
        }
        if (!commitOk){
            event.Veto();
            if (!duplicateTag){
                wxMessageBox(L"重命名标签失败：数据库保存出错，更改已回滚。", L"重命名失败", wxOK | wxICON_ERROR, m_mainFrame);
            }
            return;
        }
        m_TagsList[data->GetID()] = newName;
        data->SetName(newName);
        event.Veto();
        ScheduleSetItemText(itemId, newName);
        return;
    }
}

void MyTreeCtrl::OnBeginDrag(wxTreeEvent& event){
    //允许拖动的节点，包括[全部]下，[回收站]下,网摘
    wxTreeItemId itemId = event.GetItem();
    int itemType = GetTreeItemType(itemId);
    if (itemType == FolderItemID || itemType == TrashItemID || itemType == WebCollectionItemID){
        if (itemId != GetSelection()) {
            SelectItem(itemId);
            if (GetSelection() != itemId) {
                event.Veto();
                return;
            }
        }
        m_draggedItem = itemId;
        event.Allow();
        return;
    } else{
        event.Veto();
    }
}

void MyTreeCtrl::OnEndDrag(wxTreeEvent& event){
    /*功能
    * 1.移动：在[全部]下，[回收站]下，[网摘]下，移动（不跨根）；如果是文件夹，插入到文件夹下，如果是笔记，插入到笔记后一个位置
    * 2.移动：从[全部]下移动到[回收站]下、从[网摘]下移动到[回收站]下，要删除url字段
    * 3.移动：从[回收站]下移动到[全部]下
    * 4.移动：从[网摘]移动到[全部]下，要删除url字段
    */
    int state = 0;
    if (!event.IsAllowed() || !m_draggedItem.IsOk()){
        m_draggedItem.Unset();
        return;
    }
    wxPoint dropPoint = event.GetPoint(); // 获取鼠标释放时的坐标
    int flags = 0;
    wxTreeItemId dropTargetItem = HitTest(dropPoint, flags);
    // 判断目标有效且不允许拖动到自身或子节点（防止拖到空白处导致无效项死循环）
    if (!dropTargetItem.IsOk() || m_draggedItem == dropTargetItem || IsTreeItemDescendant(m_draggedItem, dropTargetItem)){
        m_draggedItem.Unset();
        return;
    }
    int dropTargetItemType = GetTreeItemType(dropTargetItem);
    int draggedItemType = GetTreeItemType(m_draggedItem);
    if (draggedItemType == FolderItemID && (dropTargetItemType == FolderItemID || dropTargetItemType == FolderRootID)){
        state = 1;
    } else if ((draggedItemType == FolderItemID || draggedItemType == WebCollectionItemID) && (dropTargetItemType == TrashItemID || dropTargetItemType == TrashRootID)){
        state = 2;
    } else if (draggedItemType == TrashItemID && (dropTargetItemType == FolderItemID || dropTargetItemType == FolderRootID)){
        state = 3;
    } else if (draggedItemType == TrashItemID && (dropTargetItemType == TrashItemID || dropTargetItemType == TrashRootID)){
        state = 1;
    } else if (draggedItemType == WebCollectionItemID && (dropTargetItemType == WebCollectionItemID || dropTargetItemType == WebCollectionRootID)){
        state = 1;
    } else if (draggedItemType == WebCollectionItemID && (dropTargetItemType == FolderItemID || dropTargetItemType == FolderRootID)){
        state = 4;
    }

    switch (state){
    case 1:
        TreeMoveItem(m_draggedItem, dropTargetItem, 1);
        break;
    case 2:
        TreeMoveItem(m_draggedItem, dropTargetItem, 2);
        break;
    case 3:
        TreeMoveItem(m_draggedItem, dropTargetItem, 3);
        break;
    case 4:
        TreeMoveItem(m_draggedItem, dropTargetItem, 4);
        break;
    }
    m_draggedItem.Unset();
    return;
}

inline bool MyTreeCtrl::IsTreeItemDescendant(wxTreeItemId parent, wxTreeItemId child){
    if (!parent.IsOk() || !child.IsOk()) return false;
    //判断child是否是parent的子节点
    for (auto currentItem = GetItemParent(child); currentItem.IsOk() && currentItem != m_hiddenRoot; currentItem = GetItemParent(currentItem)){
        if (currentItem == parent){
            return true;
        }
    }
    return false;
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
                    m_mainFrame->SetPendingSearchJump(activeQuery, nodeId);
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

void MyTreeCtrl::ApplyNoteTagChanges(const wxTreeItemId& targetItem, const wxString& newTagsText, const std::vector<int>& deletedTagIds){
    wxTreeItemId itemId = targetItem;
    if (!itemId.IsOk() || !IsTreeItemAlive(itemId)){
        return;
    }
    int type = GetTreeItemType(itemId);
    auto* itemData = static_cast<MyTreeItemData*>(GetItemData(itemId));
    if (!itemData || !CardMenuActionHelper::IsEditableNoteTarget(
            type,
            itemData->IsFolder(),
            itemData->GetID(),
            itemData->GetNoteID(),
            itemData->GetStateIcon(),
            FolderItemID,
            WebCollectionItemID)){
        return;
    }
    sqlite3* db = GetMyAppInstance()->db;
    if (!db) return;

    wxString normalized = newTagsText;
    normalized.Replace(L"\r\n", L" ");
    normalized.Replace(L"\r", L" ");
    normalized.Replace(L"\n", L" ");
    normalized.Replace(L"\t", L" ");
    auto TagStrs = wxSplit(normalized, ' ');

    std::vector<std::pair<int, wxString>> pendingNewTags;
    bool commitOk = false;
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error in ApplyNoteTagChanges: %s", tx.LastErrorMessage().c_str());
        } else {
            bool allOk = true;
            // 首先处理标签删除
            for (int tagID : deletedTagIds){
                if (!RemoveTagForNote(itemId, tagID)){
                    allOk = false;
                    break;
                }
            }
            // 然后处理标签添加（同时支持空格、Tab 与换行分隔）
            if (allOk){
                for (auto tagName : TagStrs){
                    if (tagName.IsEmpty()) continue;
                    int existID = CheckTagExits(tagName);
                    if (existID == -1){
                        for (const auto& [pendingId, pendingName] : pendingNewTags){
                            if (pendingName == tagName){
                                existID = pendingId;
                                break;
                            }
                        }
                    }
                    if (existID == -1){
                        int newTagID = AddNewTag(db, tagName);
                        if (newTagID <= 0){
                            allOk = false;
                            break;
                        }
                        pendingNewTags.emplace_back(newTagID, tagName);
                        if (!AddTagForNote(itemId, newTagID)){
                            allOk = false;
                            break;
                        }
                    } else{
                        if (!AddTagForNote(itemId, existID)){
                            allOk = false;
                            break;
                        }
                    }
                }
            }
            if (allOk){
                if (!tx.Commit()){
                    _wxLogError("SQL commit error in ApplyNoteTagChanges: %s", tx.LastErrorMessage().c_str());
                } else {
                    commitOk = true;
                }
            }
        }
    }

    if (!commitOk){
        wxMessageBox(L"更新标签失败：数据库操作出错，更改已回滚。", L"标签更新失败", wxOK | wxICON_ERROR, m_mainFrame);
        return;
    }

    // 数据库提交成功后，再同步 m_TagsList 与标签树节点
    for (const auto& [newTagID, tagName] : pendingNewTags){
        m_TagsList[newTagID] = tagName;
        if (m_idToItem.count(TagsRootID) && m_idToItem[TagsRootID].IsOk()){
            auto order = GetChildrenCount(m_idToItem[TagsRootID], false);
            MyTreeItemData* newTagData = new MyTreeItemData(newTagID, TagsRootID, tagName, order, TreeIcon::ICON_TAG, -1, false, false, false);
            AppendItem(m_idToItem[TagsRootID], tagName, TreeIcon::ICON_TAG, -1, newTagData);
        }
    }

    if (m_mainFrame && m_mainFrame->GetCurrentSimplebookPageID() == MainFrame::ID_CardViewPage){
        wxTreeItemId activeSelection = GetSelection();
        if (activeSelection.IsOk() && IsTreeItemAlive(activeSelection)){
            RefreshCardViewForSelection(activeSelection);
        }
    }
}

inline int MyTreeCtrl::GetTreeItemType(wxTreeItemId item){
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
    if (m_idToItem.count(WebCollectionRootID) && IsTreeItemDescendant(m_idToItem[WebCollectionRootID], item))return WebCollectionItemID;
    return ErrorTypeID;
}

void MyTreeCtrl::RestoreNoteContent(){
    auto currentItem = GetSelection();
    int type = GetTreeItemType(currentItem);
    if (type != FolderItemID && type != WebCollectionItemID) return;
    auto data = static_cast<MyTreeItemData*>(GetItemData(currentItem));
    if (!data || data->IsFolder())return;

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

long long MyTreeCtrl::AppendNewRecordToPaths(sqlite3* db, wxString& name, int parentID, int type, int order, int stateIcon, int noteID, int trashed = 0){
    const char* sql = "INSERT INTO PATHS (NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES (?,?,?,?,?,?,?);";
    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        _wxLogError("SQL prepare error: %s", sqlite3_errmsg(db));
        return -1;
    }
    if (stmt.bindText(1, name.utf8_str()) != SQLITE_OK){
        _wxLogError("SQL bind error on NAME: %s", sqlite3_errmsg(db));
        return -1;
    }
    if (stmt.bindInt(2, parentID) != SQLITE_OK ||
        stmt.bindInt(3, type) != SQLITE_OK ||
        stmt.bindInt(4, order) != SQLITE_OK ||
        stmt.bindInt(5, stateIcon) != SQLITE_OK ||
        stmt.bindInt(6, noteID) != SQLITE_OK ||
        stmt.bindInt(7, trashed) != SQLITE_OK){

        _wxLogError("SQL bind error on other parameters: %s", sqlite3_errmsg(db));
        return -1;
    }
    if (stmt.step() != SQLITE_DONE){
        _wxLogError("SQL execution error: %s", sqlite3_errmsg(db));
        return -1;
    }

    return sqlite3_last_insert_rowid(db);
}

long long MyTreeCtrl::AppendNewRecordToNotes(sqlite3* db, const wxString& content, int pathId, const wxString& url = wxEmptyString){
    const char* sql = "INSERT INTO NOTES (PATH_ID, CONTENT, URL) VALUES (?,?,?);";
    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        _wxLogError("SQL prepare error: %s", sqlite3_errmsg(db));
        return -1;
    }
    if (stmt.bindInt(1, pathId) != SQLITE_OK){
        _wxLogError("SQL bind error on PATH_ID: %s", sqlite3_errmsg(db));
        return -1;
    }
    if (stmt.bindText(2, content.utf8_str()) != SQLITE_OK){
        _wxLogError("SQL bind error on CONTENT: %s", sqlite3_errmsg(db));
        return -1;
    }
    if (stmt.bindText(3, url.utf8_str()) != SQLITE_OK){
        _wxLogError("SQL bind error on CONTENT: %s", sqlite3_errmsg(db));
        return -1;
    }
    if (stmt.step() != SQLITE_DONE){
        _wxLogError("SQL execution error: %s", sqlite3_errmsg(db));
        return -1;
    }

    return sqlite3_last_insert_rowid(db);
}

void MyTreeCtrl::UpdateStateIcon(sqlite3* db, wxTreeItemId item){
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (!itemData)return;
    int recordID = itemData->GetID();
    int currentStateIcon = itemData->GetStateIcon();
    const char* sql = "UPDATE PATHS SET STATEICON = ? WHERE ID = ?;";
    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        return;
    }
    if (stmt.bindInt(1, currentStateIcon) != SQLITE_OK ||
        stmt.bindInt(2, recordID) != SQLITE_OK){
        return;
    }
    stmt.step();
}

bool MyTreeCtrl::AddTagForNote(wxTreeItemId item, int tagID){
    // 获取源节点的ID
    if (!item.IsOk() || tagID <= 0) return false;
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (!itemData) return false;
    int pathID = itemData->GetID();

    sqlite3* db = GetMyAppInstance()->db;
    if (!db) return false;
    const char* sql = "INSERT OR IGNORE INTO PATHS_TAGS (PATH_ID, TAG_ID) VALUES (?, ?);";
    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        _wxLogError("SQL error preparing AddTagForNote: %s", sqlite3_errmsg(db));
        return false;
    }
    bool ok = (stmt.bindInt(1, pathID) == SQLITE_OK &&
               stmt.bindInt(2, tagID) == SQLITE_OK &&
               stmt.step() == SQLITE_DONE);
    if (!ok){
        _wxLogError("SQL error executing AddTagForNote: %s", sqlite3_errmsg(db));
    }
    return ok;
}

bool MyTreeCtrl::RemoveTagForNote(wxTreeItemId item, int tagID){
    // 获取源节点的ID
    if (!item.IsOk() || tagID <= 0) return false;
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (!itemData) return false;
    int pathID = itemData->GetID();

    sqlite3* db = GetMyAppInstance()->db;
    if (!db) return false;
    const char* sql = "DELETE FROM PATHS_TAGS WHERE PATH_ID = ? AND TAG_ID = ?;";
    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        _wxLogError("SQL error preparing RemoveTagForNote: %s", sqlite3_errmsg(db));
        return false;
    }
    bool ok = (stmt.bindInt(1, pathID) == SQLITE_OK &&
               stmt.bindInt(2, tagID) == SQLITE_OK &&
               stmt.step() == SQLITE_DONE);
    if (!ok){
        _wxLogError("SQL error executing RemoveTagForNote: %s", sqlite3_errmsg(db));
    }
    return ok;
}

int MyTreeCtrl::AddNewTag(sqlite3* db, wxString& name){
    const char* sql = "INSERT INTO TAGS (TAG_NAME) VALUES (?);";
    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        _wxLogError("SQL error preparing statement: %s", sqlite3_errmsg(db));
        return -1;
    }
    if (stmt.bindText(1, name.utf8_str()) != SQLITE_OK ||
        stmt.step() != SQLITE_DONE){
        _wxLogError("SQL error inserting new record: %s", sqlite3_errmsg(db));
        return -1;
    }
    return static_cast<int>(sqlite3_last_insert_rowid(db));
}

wxString MyTreeCtrl::GetNoteTags(sqlite3* db, int pathID){
    //获取笔记的标签
    const char* sql =
        "SELECT T.TAG_NAME "
        "FROM PATHS_TAGS PT "
        "JOIN TAGS T ON PT.TAG_ID = T.ID "
        "WHERE PT.PATH_ID = ?";

    std::vector<wxString> tags;
    tags.reserve(8);
    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
        return L"无标签";
    }
    stmt.bindInt(1, pathID);
    int rc = SQLITE_OK;
    while ((rc = stmt.step()) == SQLITE_ROW){
        const char* tagName = reinterpret_cast<const char*>(sqlite3_column_text(stmt.get(), 0));
        if (tagName){
            tags.emplace_back(wxString::FromUTF8(tagName));
        }
    }
    if (rc != SQLITE_DONE){
        _wxLogError("SQL step failed: %s", sqlite3_errmsg(db));
        return L"无标签";
    }

    // 拼接标签
    if (tags.empty()){
        return L"无标签";
    }
    wxString result;
    for (size_t i = 0; i < tags.size(); ++i){
        result += tags[i];
        if (i < tags.size() - 1){
            result += L", ";
        }
    }
    return result;
}

std::vector<std::string> MyTreeCtrl::GetNoteTagNames(sqlite3* db, int pathID){
    std::vector<std::string> tags;
    if (!db || pathID < 1){
        return tags;
    }
    const char* sql =
        "SELECT T.TAG_NAME "
        "FROM PATHS_TAGS PT "
        "JOIN TAGS T ON PT.TAG_ID = T.ID "
        "WHERE PT.PATH_ID = ? "
        "ORDER BY T.ID;";

    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
        return tags;
    }
    stmt.bindInt(1, pathID);
    while (stmt.step() == SQLITE_ROW){
        const unsigned char* rawTag = sqlite3_column_text(stmt.get(), 0);
        const int byteLen = rawTag ? sqlite3_column_bytes(stmt.get(), 0) : 0;
        if (rawTag && byteLen > 0){
            tags.emplace_back(reinterpret_cast<const char*>(rawTag), static_cast<size_t>(byteLen));
        }
    }
    return tags;
}

int MyTreeCtrl::CheckTagExits(wxString& name){
    for (const auto& [id, tagName] : m_TagsList){
        if (tagName == name){
            return id;
        }
    }
    return -1;
}

std::unordered_set<int> MyTreeCtrl::GetNoteTagList(sqlite3* db, int pathID){
    std::unordered_set<int> tagIDs;

    const char* sql = "SELECT TAG_ID FROM PATHS_TAGS WHERE PATH_ID = ?;";
    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        return tagIDs;
    }
    if (stmt.bindInt(1, pathID) != SQLITE_OK){
        return tagIDs;
    }
    while (stmt.step() == SQLITE_ROW){
        int tagID = sqlite3_column_int(stmt.get(), 0); // 获取第一列（TAG_ID）的值
        tagIDs.insert(tagID);
    }
    return tagIDs;
}

std::vector<int> MyTreeCtrl::GetRecentNotes(sqlite3* db, int type, int maxCount){
    std::vector<int> pathIDs;
    if (maxCount < 5)maxCount = 5;
    if (!db || type < 0 || type > 2){
        return pathIDs;
    }

    // 根据 type 选择时间字段
    const char* timeField = nullptr;
    switch (type){
    case 0: timeField = "CREATE_TIME"; break;
    case 1: timeField = "MODIFY_TIME"; break;
    case 2:
        if (m_mainFrame){
            m_mainFrame->FlushPendingAccessTime();
        }
        timeField = "ACCESS_TIME";
        break;
    default: return pathIDs;
    }

    wxString sql = wxString::Format(
        "SELECT NOTES.PATH_ID FROM NOTES "
        "JOIN PATHS ON NOTES.PATH_ID = PATHS.ID "
        "WHERE PATHS.TRASHED = 0 " // 添加过滤条件，跳过回收站中的项
        "ORDER BY %s DESC LIMIT ?",
        timeField
    );
    SqliteStmt stmt(db, sql.mb_str(wxConvUTF8));
    if (!stmt.ok()){
        _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
        return pathIDs;
    }
    pathIDs.reserve(maxCount);
    stmt.bindInt(1, maxCount);
    int rc = SQLITE_OK;
    while ((rc = stmt.step()) == SQLITE_ROW){
        int pathID = sqlite3_column_int(stmt.get(), 0);
        pathIDs.push_back(pathID);
    }
    if (rc != SQLITE_DONE){
        _wxLogError("SQL step failed: %s", sqlite3_errmsg(db));
        return pathIDs;
    }
    return pathIDs;
}

wxString MyTreeCtrl::GetNoteTimestamp(sqlite3* db, int noteID, int type){
    if (!db || noteID < 1 || type < 0 || type > 2){
        return wxEmptyString;
    }

    // 根据 type 选择时间字段
    const char* timeField = nullptr;
    switch (type){
    case 0: timeField = "CREATE_TIME"; break;
    case 1: timeField = "MODIFY_TIME"; break;
    case 2: timeField = "ACCESS_TIME"; break;
    default: return wxEmptyString;
    }
    wxString sql = wxString::Format("SELECT %s FROM NOTES WHERE ID = ?", timeField);
    wxString result;
    SqliteStmt stmt(db, sql.mb_str(wxConvUTF8));
    if (!stmt.ok()){
        _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
        return wxEmptyString;
    }
    stmt.bindInt(1, noteID);
    int rc = stmt.step();
    if (rc == SQLITE_ROW){
        // 成功获取到一行数据
        const char* timestamp = reinterpret_cast<const char*>(sqlite3_column_text(stmt.get(), 0));
        if (timestamp){
            //result = wxString::FromUTF8(timestamp); // 转换为 wxString
            wxString timeStr = wxString::FromUTF8(timestamp);
            wxDateTime dt;
            if (dt.ParseDateTime(timeStr)){
                dt.MakeFromTimezone(wxDateTime::UTC);
                result = dt.Format("%Y-%m-%d %H:%M:%S"); // 格式化为字符串
            }
        }
    } else if (rc != SQLITE_DONE){
        _wxLogError("SQL step failed: %s", sqlite3_errmsg(db));
    }
    return result;
}

bool MyTreeCtrl::RemoveTagFromTags(sqlite3* db, int tagID){
    if (!db || tagID <= 0) return false;
    const char* sql = "DELETE FROM TAGS WHERE ID = ?;";
    SqliteStmt stmt(db, sql);
    bool ok = (stmt.ok() &&
               stmt.bindInt(1, tagID) == SQLITE_OK &&
               stmt.step() == SQLITE_DONE);
    if (!ok){
        _wxLogError("SQL error deleting tag: %s", sqlite3_errmsg(db));
    }
    return ok;
}

bool MyTreeCtrl::DeleteItemAndData(sqlite3* db, wxTreeItemId item, std::vector<int>& deletedIds){
    // 仅删除数据库记录并收集受影响 ID，待事务提交成功后再清理内存映射与树节点
    if (!db || !item.IsOk()){
        return false;
    }
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (!itemData || !itemData->IsTrashed()){
        return false;
    }
    int id = itemData->GetID();
    {
        const char* sql = "DELETE FROM PATHS WHERE ID = ?;";
        SqliteStmt stmt(db, sql);
        if (!stmt.ok() || stmt.bindInt(1, id) != SQLITE_OK ||
            stmt.step() != SQLITE_DONE){
            _wxLogError("SQL error deleting item: %s", sqlite3_errmsg(db));
            return false;
        }
    }
    deletedIds.push_back(id);

    wxTreeItemIdValue cookie;
    auto child = GetFirstChild(item, cookie);
    while (child.IsOk()){
        if (!DeleteItemAndData(db, child, deletedIds)){
            return false;
        }
        child = GetNextChild(item, cookie);
    }
    return true;
}

void MyTreeCtrl::DeleteTrashedItemWithConfirm(wxTreeItemId item){
    if (!item.IsOk() || !IsTreeItemAlive(item)){
        return;
    }
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (itemData == nullptr || !itemData->IsTrashed() || itemData->GetID() <= 0){
        return;
    }

    wxString itemName = itemData->GetName();
    if (itemName.empty()){
        itemName = GetItemText(item);
    }

    wxString confirmMsg = itemData->IsFolder()
        ? wxString::Format(L"确定要永久删除文件夹“%s”及其中的所有子项吗？\n此操作不可恢复。", itemName)
        : wxString::Format(L"确定要永久删除笔记“%s”吗？\n此操作不可恢复。", itemName);

    if (wxMessageBox(confirmMsg, L"确认永久删除", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, m_mainFrame) != wxYES){
        return;
    }

    if (!item.IsOk() || !IsTreeItemAlive(item)){
        return;
    }
    itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (itemData == nullptr || !itemData->IsTrashed() || itemData->GetID() <= 0){
        return;
    }

    sqlite3* db = GetMyAppInstance()->db;
    if (!db){
        return;
    }

    wxTreeItemId parentItem = GetItemParent(item);
    std::vector<int> deletedIds;
    std::vector<std::pair<MyTreeItemData*, int>> updatedSiblingOrders;
    bool commitOk = false;

    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error in DeleteTrashedItemWithConfirm: %s", tx.LastErrorMessage().c_str());
        } else if (DeleteItemAndData(db, item, deletedIds)){
            bool reorderOk = true;
            if (parentItem.IsOk()){
                const char* orderSql = "UPDATE PATHS SET NODE_ORDER = ? WHERE ID = ?;";
                SqliteStmt orderStmt(db, orderSql);
                if (!orderStmt.ok()){
                    _wxLogError(L"SQL 预处理错误: %s, SQL: %s", wxString::FromUTF8(sqlite3_errmsg(db)), wxString::FromUTF8(orderSql));
                    reorderOk = false;
                } else {
                    int order = 0;
                    wxTreeItemIdValue cookie;
                    for (wxTreeItemId sib = GetFirstChild(parentItem, cookie); sib.IsOk(); sib = GetNextChild(parentItem, cookie)){
                        if (sib == item) continue;
                        auto* sibData = static_cast<MyTreeItemData*>(GetItemData(sib));
                        if (!sibData) continue;
                        if (orderStmt.bindInt(1, order) != SQLITE_OK ||
                            orderStmt.bindInt(2, sibData->GetID()) != SQLITE_OK ||
                            orderStmt.step() != SQLITE_DONE){
                            _wxLogError(L"SQL 执行错误或绑定失败: %s, ID: %d", wxString::FromUTF8(sqlite3_errmsg(db)), sibData->GetID());
                            reorderOk = false;
                            break;
                        }
                        orderStmt.reset();
                        updatedSiblingOrders.emplace_back(sibData, order);
                        order++;
                    }
                }
            }
            if (reorderOk){
                if (!tx.Commit()){
                    _wxLogError("SQL commit error in DeleteTrashedItemWithConfirm: %s", tx.LastErrorMessage().c_str());
                } else {
                    commitOk = true;
                }
            }
        }
    }

    if (!commitOk){
        wxMessageBox(L"永久删除失败：数据库操作出错，更改已回滚。", L"删除失败", wxOK | wxICON_ERROR, m_mainFrame);
        return;
    }

    // 数据库提交成功后，再同步清理内存映射、兄弟节点排序与 UI 树节点
    for (int id : deletedIds){
        if (m_mainFrame){
            auto dIt = m_idToData.find(id);
            if (dIt != m_idToData.end() && dIt->second && dIt->second->GetNoteID() > 0){
                m_mainFrame->CancelPendingAccessTime(dIt->second->GetNoteID());
            }
        }
        m_idToItem.erase(id);
        m_idToData.erase(id);
    }
    if (!deletedIds.empty()){
        std::unordered_set<int> deletedSet(deletedIds.begin(), deletedIds.end());
        m_navHistory.RemoveIf([&deletedSet](const NavHistoryKey& key) {
            return key.kind == NavHistoryKey::Kind::PathOrRoot && deletedSet.count(key.id) > 0;
        });
    }
    for (auto& [sibData, newOrder] : updatedSiblingOrders){
        sibData->SetNodeOrder(newOrder);
    }
    wxTreeItemId activeSelection = GetSelection();
    const bool wasCardView = m_mainFrame && m_mainFrame->GetCurrentSimplebookPageID() == MainFrame::ID_CardViewPage;
    const bool deletedWasActiveSelection = (activeSelection == item);
    AdvanceSelectionGeneration();
    Delete(item);
    if (wasCardView && !deletedWasActiveSelection && activeSelection.IsOk() && IsTreeItemAlive(activeSelection)){
        RefreshCardViewForSelection(activeSelection);
    }
}

void MyTreeCtrl::RemoveTagWithConfirm(wxTreeItemId item){
    if (!item.IsOk() || !IsTreeItemAlive(item)){
        return;
    }
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (itemData == nullptr || itemData->GetID() <= 0){
        return;
    }

    wxString tagName = itemData->GetName();
    if (tagName.empty()){
        tagName = GetItemText(item);
    }

    wxString confirmMsg = wxString::Format(
        L"确定要永久删除标签“%s”吗？\n删除后将从所有关联笔记中移除该标签，且此操作不可恢复。",
        tagName);

    if (wxMessageBox(confirmMsg, L"确认删除标签", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, m_mainFrame) != wxYES){
        return;
    }

    if (!item.IsOk() || !IsTreeItemAlive(item)){
        return;
    }
    itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (itemData == nullptr || itemData->GetID() <= 0){
        return;
    }

    sqlite3* db = GetMyAppInstance()->db;
    if (!db){
        return;
    }

    int tagID = itemData->GetID();
    if (!RemoveTagFromTags(db, tagID)){
        wxMessageBox(L"删除标签失败：数据库操作出错。", L"删除失败", wxOK | wxICON_ERROR, m_mainFrame);
        return;
    }
    m_TagsList.erase(tagID);
    m_navHistory.Remove(NavHistoryKey{ NavHistoryKey::Kind::Tag, tagID });
    AdvanceSelectionGeneration();
    Delete(item);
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
                if (direction == -1)SelectItem(newUp);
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

bool MyTreeCtrl::AddWebCollection(const wxString& url, const wxString& title, const wxString& content){
    sqlite3* db = GetMyAppInstance()->db;
    if (!db) {
        _wxLogError(L"数据库未初始化，无法保存网页收集。");
        return false;
    }
    auto rootItemIt = m_idToItem.find(WebCollectionRootID);
    auto rootDataIt = m_idToData.find(WebCollectionRootID);
    if (rootItemIt == m_idToItem.end() || !rootItemIt->second.IsOk() ||
        rootDataIt == m_idToData.end() || !rootDataIt->second){
        _wxLogError(L"未找到网页收集根节点。");
        return false;
    }
    wxString newNoteName = (title == wxEmptyString) ? wxString(L"新记录") : title;
    const auto& parentItem = rootItemIt->second;
    const auto& parentData = rootDataIt->second;
    int order = GetChildrenCount(parentItem, false);
    int parentID = parentData->GetID();

    long long newItemID = -1;
    long long noteID = -1;
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error in AddWebCollection: %s", tx.LastErrorMessage().c_str());
            return false;
        }
        newItemID = AppendNewRecordToPaths(db, newNoteName, parentID, 0, order, TreeIcon::ICON_NOTE, -1);
        if (newItemID == -1){
            _wxLogError(L"无法在数据库PATHS中创建新笔记。");
            return false;
        }
        noteID = AppendNewRecordToNotes(db, content, newItemID, url);
        if (noteID == -1){
            _wxLogError(L"无法在数据库NOTES中创建新笔记。");
            return false;
        }
        {
            const char* sql = "UPDATE PATHS SET NOTE_ID = ? WHERE ID = ?;";
            SqliteStmt stmt(db, sql);
            if (!stmt.ok() || stmt.bindInt(1, static_cast<int>(noteID)) != SQLITE_OK ||
                stmt.bindInt(2, static_cast<int>(newItemID)) != SQLITE_OK || stmt.step() != SQLITE_DONE){
                _wxLogError("SQL error updating NOTE_ID: %s", sqlite3_errmsg(db));
                return false;
            }
        }
        if (!content.IsEmpty()){
            if (!NoteLinkDb::SyncOutgoingLinksInTxn(db, static_cast<int>(newItemID), WxStringToUtf8StdString(content))){
                _wxLogError("SQL error syncing links for web collection note: %s", sqlite3_errmsg(db));
                return false;
            }
        }
        if (!NoteLinkDb::RefreshTargetPathIdsForTitleInTxn(db, WxStringToUtf8StdString(newNoteName))){
            _wxLogError("SQL error refreshing target links for web collection note: %s", sqlite3_errmsg(db));
            return false;
        }
        if (!tx.Commit()){
            _wxLogError("SQL commit error in AddWebCollection: %s", tx.LastErrorMessage().c_str());
            return false;
        }
    }

    // 数据库提交成功后，再创建树节点并更新内存映射
    auto noteData = new MyTreeItemData(newItemID, parentID, newNoteName, order, TreeIcon::ICON_NOTE, noteID, false, false, false);
    auto noteItem = AppendItem(parentItem, newNoteName, TreeIcon::ICON_NOTE, -1, noteData);
    if (!noteItem.IsOk()){
        _wxLogError(L"无法创建树节点。");
        delete noteData;
        return false;
    }

    m_idToItem[newItemID] = noteItem;
    m_idToData[newItemID] = noteData;
    return true;
}

int MyTreeCtrl::SwitchToWebCollectionNote(){
    //查找或新建目标笔记，并切换到，前台追加，因此不涉及数据库操作
    auto it = m_idToItem.find(WebCollectionRootID);
    if (it == m_idToItem.end() || !it->second.IsOk()){
        return -1;
    }
    auto targetName = wxString(L"收集簿");
    auto target = FindOrCreateWebCollectionNote(it->second, targetName);
    if (!target.IsOk()){
        return -1;
    }
    auto* itemData = static_cast<MyTreeItemData*>(GetItemData(target));
    if (!itemData || itemData->IsFolder()){
        return -1;
    }
    const int noteID = itemData->GetNoteID();
    if (noteID <= 0){
        return -1;
    }
    SelectItem(target);
    return noteID;
}

void MyTreeCtrl::RunGlobalSearch(const wxString& findText){
    if (!m_mainFrame) {
        return;
    }
    auto searchRootIt = m_idToItem.find(SearchRootID);
    if (searchRootIt == m_idToItem.end() || !searchRootIt->second.IsOk()) {
        return;
    }
    const wxTreeItemId searchRootItem = searchRootIt->second;
    auto* app = GetMyAppInstance();
    sqlite3* db = app ? app->db : nullptr;

    wxString info = MakePath(searchRootItem) + GetItemText(searchRootItem);
    const uint64_t generation = AdvanceSelectionGeneration();

    m_mainFrame->switchToCardViewPanel();
    std::vector<CardViewHelpers::SearchResultEntry> ftsHits;
    std::vector<CardViewHelpers::SearchResultEntry> titleHits;
    std::unordered_set<int> ftsPathIds;

    auto formatUtcToLocal = [](const char* timeText) -> wxString {
        if (!timeText) return wxEmptyString;
        wxDateTime dt;
        if (dt.ParseDateTime(wxString::FromUTF8(timeText))) {
            dt.MakeFromTimezone(wxDateTime::UTC);
            return dt.Format("%Y-%m-%d %H:%M:%S");
        }
        return wxEmptyString;
    };

    // 1. FTS5 正文全文搜索（按 bm25 相关性排序，并请求显式高亮分隔符 char(30)/char(31)）
    wxString ftsQuery = BuildFts5Query(findText);
    if (!ftsQuery.IsEmpty() && db) {
        const char* sql =
            "SELECT p.ID, snippet(NOTES_FTS, 0, char(30), char(31), '...', 24) AS preview, n.MODIFY_TIME, bm25(NOTES_FTS) AS rank "
            "FROM NOTES_FTS "
            "JOIN NOTES n ON NOTES_FTS.rowid = n.ID "
            "JOIN PATHS p ON n.PATH_ID = p.ID "
            "WHERE p.TRASHED = 0 AND NOTES_FTS MATCH ? "
            "ORDER BY bm25(NOTES_FTS) ASC, p.ID ASC;";
        sqlite3_stmt* stmt = nullptr;
        int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr);
        if (rc == SQLITE_OK) {
            rc = sqlite3_bind_text(stmt, 1, ftsQuery.utf8_str(), -1, SQLITE_TRANSIENT);
            if (rc == SQLITE_OK) {
                while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
                    int pathID = sqlite3_column_int(stmt, 0);
                    if (m_idToItem.count(pathID) == 0 || m_idToData.count(pathID) == 0) continue;

                    const unsigned char* previewCol = sqlite3_column_text(stmt, 1);
                    const char* timeCol = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
                    double bm25Rank = sqlite3_column_double(stmt, 3);

                    CardViewHelpers::SearchResultEntry entry;
                    entry.pathId = pathID;
                    entry.noteId = m_idToData[pathID]->GetNoteID();
                    entry.title = WxStringToUtf8StdString(m_idToData[pathID]->GetName());
                    entry.preview = previewCol ? reinterpret_cast<const char*>(previewCol) : "";
                    entry.modifyTime = timeCol ? timeCol : "";
                    entry.fromFts = true;
                    entry.bm25Score = bm25Rank;
                    ftsPathIds.insert(pathID);
                    ftsHits.push_back(std::move(entry));
                }
                if (rc != SQLITE_DONE) {
                    _wxLogError("FTS search step failed: %s", sqlite3_errmsg(db));
                }
            } else {
                _wxLogError("FTS search bind failed: %s", sqlite3_errmsg(db));
            }
            sqlite3_finalize(stmt);
        } else {
            _wxLogError("FTS search prepare failed: %s", sqlite3_errmsg(db));
        }
    }

    // 2. 补充按笔记标题内存检索（去重合并，按主键批量抓取预览，避免全表扫描 PATHS.NAME）
    wxString trimmedFind = findText;
    trimmedFind.Trim(true).Trim(false);
    if (!trimmedFind.IsEmpty()) {
        const wxString lowerFind = trimmedFind.Lower();
        struct TitleMatchCandidate {
            int pathId;
            int noteId;
            MyTreeItemData* data;
            wxTreeItemId item;
        };
        std::vector<TitleMatchCandidate> titleOnlyMatches;
        for (const auto& [pathId, data] : m_idToData) {
            if (pathId <= 0 || data == nullptr) {
                continue;
            }
            if (data->IsFolder() || data->IsTrashed() || data->GetNoteID() <= 0) {
                continue;
            }
            auto itemIt = m_idToItem.find(pathId);
            if (itemIt == m_idToItem.end() || !itemIt->second.IsOk()) {
                continue;
            }
            if (data->GetName().Lower().Find(lowerFind) == wxNOT_FOUND) {
                continue;
            }
            if (ftsPathIds.count(pathId) > 0) {
                // 已命中 FTS5：仅补充标题命中标记以参与精确标题置顶排序，复用 FTS5 高亮片段
                CardViewHelpers::SearchResultEntry entry;
                entry.pathId = pathId;
                entry.noteId = data->GetNoteID();
                entry.title = WxStringToUtf8StdString(data->GetName());
                entry.fromFts = false;
                titleHits.push_back(std::move(entry));
                continue;
            }
            titleOnlyMatches.push_back(TitleMatchCandidate{ pathId, data->GetNoteID(), data, itemIt->second });
        }

        if (!titleOnlyMatches.empty() && db) {
            std::sort(titleOnlyMatches.begin(), titleOnlyMatches.end(),
                [](const TitleMatchCandidate& a, const TitleMatchCandidate& b) {
                    return a.pathId < b.pathId;
                });

            struct TitlePreviewRow {
                std::string previewUtf8;
                std::string modifyTimeUtf8;
            };
            constexpr size_t kTitlePreviewBatchSize = 500;
            for (size_t batchStart = 0; batchStart < titleOnlyMatches.size(); batchStart += kTitlePreviewBatchSize) {
                const size_t batchEnd = std::min(batchStart + kTitlePreviewBatchSize, titleOnlyMatches.size());
                std::string sqlTitle =
                    "SELECT n.PATH_ID, substr(n.CONTENT, 1, " MAX_PREVIEW_FETCH_LEN_STR "), n.MODIFY_TIME "
                    "FROM NOTES n WHERE n.ID IN (";
                for (size_t i = batchStart; i < batchEnd; ++i) {
                    if (i > batchStart) {
                        sqlTitle += ',';
                    }
                    sqlTitle += '?';
                }
                sqlTitle += ");";

                sqlite3_stmt* stmtTitle = nullptr;
                int rc = sqlite3_prepare_v2(db, sqlTitle.c_str(), -1, &stmtTitle, nullptr);
                if (rc != SQLITE_OK) {
                    _wxLogError("Title preview search prepare failed: %s", sqlite3_errmsg(db));
                    continue;
                }

                bool bindOk = true;
                for (size_t i = batchStart; i < batchEnd; ++i) {
                    if (sqlite3_bind_int(stmtTitle, static_cast<int>(i - batchStart + 1), titleOnlyMatches[i].noteId) != SQLITE_OK) {
                        _wxLogError("Title preview search bind failed: %s", sqlite3_errmsg(db));
                        bindOk = false;
                        break;
                    }
                }

                std::unordered_map<int, TitlePreviewRow> batchPreviews;
                if (bindOk) {
                    batchPreviews.reserve(batchEnd - batchStart);
                    while ((rc = sqlite3_step(stmtTitle)) == SQLITE_ROW) {
                        int pathID = sqlite3_column_int(stmtTitle, 0);
                        const unsigned char* contentCol = sqlite3_column_text(stmtTitle, 1);
                        wxString contentStr = contentCol ? wxString::FromUTF8(reinterpret_cast<const char*>(contentCol)) : wxString();
                        wxString preview = CutStringForPreview(contentStr);
                        if (preview.IsEmpty()) {
                            preview = L"（标题匹配）";
                        }
                        const char* timeCol = reinterpret_cast<const char*>(sqlite3_column_text(stmtTitle, 2));
                        batchPreviews.emplace(pathID, TitlePreviewRow{
                            WxStringToUtf8StdString(preview),
                            timeCol ? std::string(timeCol) : std::string()
                        });
                    }
                    if (rc != SQLITE_DONE) {
                        _wxLogError("Title preview search step failed: %s", sqlite3_errmsg(db));
                    }
                }
                sqlite3_finalize(stmtTitle);

                for (size_t i = batchStart; i < batchEnd; ++i) {
                    const auto& candidate = titleOnlyMatches[i];
                    auto previewIt = batchPreviews.find(candidate.pathId);
                    if (previewIt == batchPreviews.end()) {
                        continue;
                    }
                    CardViewHelpers::SearchResultEntry entry;
                    entry.pathId = candidate.pathId;
                    entry.noteId = candidate.noteId;
                    entry.title = WxStringToUtf8StdString(candidate.data->GetName());
                    entry.preview = std::move(previewIt->second.previewUtf8);
                    entry.modifyTime = std::move(previewIt->second.modifyTimeUtf8);
                    entry.fromFts = false;
                    titleHits.push_back(std::move(entry));
                }
            }
        }
    }

    const auto merged = CardViewHelpers::MergeAndRankSearchResults(
        ftsHits,
        titleHits,
        WxStringToUtf8StdString(trimmedFind)
    );

    auto cardList = std::make_shared<std::vector<CardData>>();
    cardList->reserve(merged.size());
    for (const auto& entry : merged) {
        auto itemIt = m_idToItem.find(entry.pathId);
        auto dataIt = m_idToData.find(entry.pathId);
        if (itemIt == m_idToItem.end() || dataIt == m_idToData.end()) continue;

        wxString name = dataIt->second->GetName();
        wxString notePath = MakePath(itemIt->second);
        wxString noteTimestamp = formatUtcToLocal(entry.modifyTime.empty() ? nullptr : entry.modifyTime.c_str());
        wxString preview = wxString::FromUTF8(entry.preview.data(), entry.preview.size());

        CardData cardData{ 1, name, notePath, L"修改时间：" + noteTimestamp, preview, entry.pathId, itemIt->second, entry.noteId, entry.fromFts };
        cardList->push_back(std::move(cardData));
    }

    CardViewContext context;
    context.kind = CardViewKind::Search;
    context.title = GetItemText(searchRootItem);
    context.searchQuery = findText;

    int resultCount = static_cast<int>(cardList->size());
    ShowFolderContentEvent evt(EVT_SHOW_FOLDER_CONTENT, GetId(), generation, std::move(cardList), std::move(context));
    wxPostEvent(m_mainFrame->m_cardViewPanel, evt);

    info += wxString::Format(L"\t\t找到%d条结果", resultCount);

    m_mainFrame->SetStatusText(info, 0);
}

void MyTreeCtrl::ExecuteGlobalSearch(const wxString& findText){
    if (findText.IsEmpty()) {
        return;
    }
    //创建或更新搜索结果节点
    if (m_idToItem.count(SearchRootID) != 0){
        auto& SearchRootItem = m_idToItem[SearchRootID];
        SetItemText(SearchRootItem, L"搜索结果: " + findText);
        auto& SearchRootData = m_idToData[SearchRootID];
        SearchRootData->SetName(findText);
        if (GetSelection() == SearchRootItem){
            RunGlobalSearch(findText);
        } else{
            SelectItem(SearchRootItem);
        }
    } else{
        auto SearchRootData = new MyTreeItemData(SearchRootID, HiddenRootID, findText, 5, TreeIcon::ICON_SEARCH, -1, true, false, false);
        wxTreeItemId SearchRootItem;
        if (m_idToItem.count(RecentRootID) == 1){
            SearchRootItem = InsertItem(m_hiddenRoot, m_idToItem[RecentRootID], L"搜索结果: " + findText, TreeIcon::ICON_SEARCH, -1, SearchRootData);
        } else if (m_idToItem.count(TagsRootID) == 1){
            SearchRootItem = InsertItem(m_hiddenRoot, m_idToItem[TagsRootID], L"搜索结果: " + findText, TreeIcon::ICON_SEARCH, -1, SearchRootData);
        } else{
            SearchRootItem = InsertItem(m_hiddenRoot, m_idToItem[TrashRootID], L"搜索结果: " + findText, TreeIcon::ICON_SEARCH, -1, SearchRootData);
        }
        m_idToItem[SearchRootID] = SearchRootItem;
        m_idToData[SearchRootID] = SearchRootData;
        SelectItem(SearchRootItem);
    }
}

void MyTreeCtrl::RenameCurrentItem(wxString& newName){
    auto selectedItem = GetSelection();
    if (!selectedItem.IsOk()) return;
    int itemType = GetTreeItemType(selectedItem);
    if (itemType != FolderItemID && itemType != WebCollectionItemID) return;
    auto name = SanitizeName(newName);
    if (name.IsEmpty()) return;
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(selectedItem));
    if (!itemData) return;
    auto oldName = itemData->GetName();
    if (oldName == name)return;
    if (!itemData->IsFolder()){
        if (name.Find(L'|') != wxNOT_FOUND || name.Find(L']') != wxNOT_FOUND || name.Find(L'[') != wxNOT_FOUND){
            int answer = wxMessageBox(
                L"笔记标题包含双链语法保留字符（\"|\"、\"[\" 或 \"]\"），可能导致 [[...]] 内部链接无法正确解析。\n是否仍要重命名为该标题？",
                L"双链标题字符提示",
                wxYES_NO | wxNO_DEFAULT | wxICON_WARNING,
                this);
            if (answer != wxYES){
                return;
            }
        }
        if (m_mainFrame){
            m_mainFrame->SaveCurrentNoteIfModified();
        }
    }
    bool fileModified = GetItemText(selectedItem).EndsWith("*");
    auto id = itemData->GetID();
    sqlite3* db = GetMyAppInstance()->db;
    std::vector<int> modifiedPathIds;
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin transaction failed: %s", tx.LastErrorMessage().c_str());
            return;
        }
        const char* sql = "UPDATE PATHS SET NAME = ? WHERE ID = ?";
        SqliteStmt stmt(db, sql);
        if (!stmt.ok()){
            _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
            return;
        }
        if (stmt.bindText(1, name.utf8_str()) != SQLITE_OK){
            _wxLogError("SQL bind failed: %s", sqlite3_errmsg(db));
            return;
        }
        if (stmt.bindInt(2, id) != SQLITE_OK){
            _wxLogError("SQL bind failed: %s", sqlite3_errmsg(db));
            return;
        }
        if (stmt.step() != SQLITE_DONE){
            _wxLogError("SQL step failed: %s", sqlite3_errmsg(db));
            return;
        }

        if (!itemData->IsFolder()){
            if (!NoteLinkDb::SyncLinksOnNoteRenameInTxn(
                    db,
                    id,
                    WxStringToUtf8StdString(oldName),
                    WxStringToUtf8StdString(name),
                    &modifiedPathIds)){
                _wxLogError("SQL link rename sync failed: %s", sqlite3_errmsg(db));
                return;
            }
        }

        if (!tx.Commit()){
            _wxLogError("SQL commit failed: %s", tx.LastErrorMessage().c_str());
            return;
        }
    }
    itemData->SetName(name);
    wxString displayName = fileModified ? (name + "*") : name;
    SetItemText(selectedItem, displayName);
    if (m_mainFrame){
        int activePathId = m_mainFrame->GetCurrentPathID();
        if (activePathId > 0 && m_mainFrame->m_scintilla &&
            std::find(modifiedPathIds.begin(), modifiedPathIds.end(), activePathId) != modifiedPathIds.end()){
            m_mainFrame->m_scintilla->ApplyWikiLinkRenameInPlace(oldName, name);
        }
        m_mainFrame->RefreshBacklinks();
    }
}

void MyTreeCtrl::CloseGlobalSearch(){
    AdvanceSelectionGeneration();
    auto folderIt = m_idToItem.find(FolderRootID);
    if (folderIt != m_idToItem.end() && folderIt->second.IsOk()){
        SelectItem(folderIt->second);
    }
    auto searchIt = m_idToItem.find(SearchRootID);
    if (searchIt != m_idToItem.end() && searchIt->second.IsOk()){
        SetEvtHandlerEnabled(false);
        Delete(searchIt->second);
        SetEvtHandlerEnabled(true);
        m_idToData.erase(SearchRootID);
        m_idToItem.erase(SearchRootID);
    }
    m_navHistory.Remove(NavHistoryKey{ NavHistoryKey::Kind::PathOrRoot, SearchRootID });
}

void MyTreeCtrl::SelectFolderRoot(){
    auto folderIt = m_idToItem.find(FolderRootID);
    if (folderIt != m_idToItem.end() && folderIt->second.IsOk()){
        SelectItem(folderIt->second);
    }
}

void MyTreeCtrl::OnHideSearch(wxCommandEvent& event){
    CloseGlobalSearch();
    event.Skip();
}

void MyTreeCtrl::OnItemMenu(wxTreeEvent& event){
    ShowItemContextMenu(event.GetItem(), event.GetPoint(), true);
}

void MyTreeCtrl::ShowItemContextMenu(const wxTreeItemId& clickedItem, const wxPoint& popupPos, bool selectItem){
    if (!clickedItem.IsOk()) return;
    m_currentItem = clickedItem;          // 存储到成员变量，以便菜单回调函数使用
    wxMenu menu; // 创建一个空的菜单
    //单独处理最近根
    if (m_idToItem.count(RecentRootID) && clickedItem == m_idToItem[RecentRootID]){
        menu.Append(MainFrame::MENU_HIDE_RECENT, L"关闭最近");
        PopupMenu(&menu, popupPos);
        return;
    }
    if (selectItem){
        m_contextMenuTarget = wxTreeItemId();
        SelectItem(clickedItem); // 树节点右键选中该节点，保持原有交互
    } else{
        m_contextMenuTarget = clickedItem; // 卡片右键记录目标节点，不切换当前树选中项
    }
    // 2. 获取节点数据和类型
  //  MyTreeItemData* itemData = static_cast<MyTreeItemData*>(GetItemData(clickedItem));
    int itemType = GetTreeItemType(clickedItem);

    switch (itemType){
    case ErrorTypeID:
    case HiddenRootID:
    case RecentRootID:
        return;
    case RecentCreatedID:
    case RecentModifiedID:
    case RecentAccessedID:
        return;
        /* {
            menu.Append(MainFrame::MENU_HIDE_RECENT, L"关闭最近");
            menu.Bind(wxEVT_MENU, &MyTreeCtrl::OnHideRecent, this, MainFrame::MENU_HIDE_RECENT);
            break;
        }*/
    case TrashRootID:
    {
        menu.Append(MainFrame::MENU_EMPTY_RECYCLE_BIN, L"清空回收站");
        break;
    }
    case FolderRootID:
    {
        menu.Append(MainFrame::MENU_NEW_FOLDER, L"新建文件夹");
        menu.Append(MainFrame::MENU_NEW_NOTE, L"新建笔记");
        menu.Append(MainFrame::MENU_IMPORT_NOTE, L"导入笔记...");
        menu.Append(MainFrame::MENU_IMPORT_FOLDER, L"导入文件夹...");
        menu.Append(MainFrame::MENU_EXPORT_ITEM, L"导出...");
        break;
    }
    case TagsRootID:
    {
        menu.Append(MainFrame::MENU_NEW_TAG, L"新建标签");
        menu.Append(MainFrame::MENU_HIDE_TAGS, L"关闭标签");
        break;
    }
    case FolderItemID:
    {
        menu.Append(MainFrame::MENU_NEW_FOLDER, L"新建文件夹");
        menu.Append(MainFrame::MENU_NEW_NOTE, L"新建笔记");
        menu.Append(MainFrame::MENU_RENAME_ITEM, L"重命名");
        menu.Append(MainFrame::MENU_MOVE_TO_RECYCLE_BIN, L"移动到回收站");

        auto iconStyleMenu = new wxMenu();
        auto iconColorMenu = new wxMenu();
        menu.AppendSubMenu(iconStyleMenu, L"更改图标");
        menu.AppendSubMenu(iconColorMenu, L"更改颜色");
        iconStyleMenu->Append(MainFrame::MENU_ICON_CHANGE_STYLE_RESTORE, L"恢复默认");
        iconStyleMenu->Append(MainFrame::MENU_ICON_CHANGE_STYLE_BASE + 5, L"样式🎮");
        iconStyleMenu->Append(MainFrame::MENU_ICON_CHANGE_STYLE_BASE + 6, L"样式📅");
        iconStyleMenu->Append(MainFrame::MENU_ICON_CHANGE_STYLE_BASE + 7, L"样式🗄️");
        iconStyleMenu->Append(MainFrame::MENU_ICON_CHANGE_STYLE_BASE + 8, L"样式√");
        iconStyleMenu->Append(MainFrame::MENU_ICON_CHANGE_STYLE_BASE + 9, L"样式★");
        iconStyleMenu->Append(MainFrame::MENU_ICON_CHANGE_STYLE_BASE + 10, L"样式❤");

        iconColorMenu->Append(MainFrame::MENU_ICON_CHANGE_COLOR_BASE, L"深红");
        iconColorMenu->Append(MainFrame::MENU_ICON_CHANGE_COLOR_BASE + 1, L"金黄");
        iconColorMenu->Append(MainFrame::MENU_ICON_CHANGE_COLOR_BASE + 2, L"绿色");
        iconColorMenu->Append(MainFrame::MENU_ICON_CHANGE_COLOR_BASE + 3, L"蓝色");
        iconColorMenu->Append(MainFrame::MENU_ICON_CHANGE_COLOR_BASE + 4, L"浅蓝");
        iconColorMenu->Append(MainFrame::MENU_ICON_CHANGE_COLOR_BASE + 5, L"紫红");
        iconColorMenu->Append(MainFrame::MENU_ICON_CHANGE_COLOR_BASE + 6, L"黑色");
        iconColorMenu->Append(MainFrame::MENU_ICON_CHANGE_COLOR_BASE + 7, L"灰色");

        menu.AppendSeparator();

        auto itemData = static_cast<MyTreeItemData*>(GetItemData(clickedItem));
        if (!itemData) break;
        if (!itemData->IsFolder()){
            iconStyleMenu->Insert(1, MainFrame::MENU_ICON_CHANGE_STYLE_BASE, L"着色笔记");
            iconStyleMenu->Append(MainFrame::MENU_ICON_CHANGE_STYLE_BASE + 11, L"锁定");
            AppendNoteTagAndCopyMenuItems(menu, clickedItem, itemData->GetID());
        } else{
            iconStyleMenu->Insert(1, MainFrame::MENU_ICON_CHANGE_STYLE_BASE + 1, L"着色文件夹");
            iconStyleMenu->Insert(2, MainFrame::MENU_ICON_CHANGE_STYLE_BASE + 2, L"√文件夹");
            iconStyleMenu->Insert(3, MainFrame::MENU_ICON_CHANGE_STYLE_BASE + 3, L"★文件夹");
            iconStyleMenu->Insert(4, MainFrame::MENU_ICON_CHANGE_STYLE_BASE + 4, L"‹›文件夹");
            menu.Append(MainFrame::MENU_IMPORT_NOTE, L"导入笔记...");
            menu.Append(MainFrame::MENU_IMPORT_FOLDER, L"导入文件夹...");
        }

        menu.Append(MainFrame::MENU_EXPORT_ITEM, L"导出...");
        break;
    }
    case TrashItemID:
    {
        menu.Append(MainFrame::MENU_RESTORE_FROM_TRASH, L"还原");
        menu.AppendSeparator();
        menu.Append(MainFrame::MENU_DELETE_ITEM, L"删除");
        break;
    }
    case TagItemID:
    {
        menu.Append(MainFrame::MENU_RENAME_ITEM, L"重命名");
        menu.Append(MainFrame::MENU_REMOVE_TAG, L"删除");
        menu.Append(MainFrame::MENU_NEW_TAG, L"新建标签");
        break;
    }
    case SearchRootID:
    {
        menu.Append(MainFrame::MENU_HIDE_SEARCH, L"关闭搜索");
        menu.Bind(wxEVT_MENU, [this](wxCommandEvent&){
            CloseGlobalSearch();
            }, MainFrame::MENU_HIDE_SEARCH);
        menu.Append(MainFrame::MENU_FIND_SQL, L"新的搜索");
        break;
    }
    case WebCollectionRootID:
    {
        menu.Append(MainFrame::MENU_NEW_FOLDER, L"新建文件夹");
        menu.Append(MainFrame::MENU_EXPORT_ITEM, L"导出...");
        break;
    }
    case WebCollectionItemID:
    {
        menu.Append(MainFrame::MENU_NEW_FOLDER, L"新建文件夹");
        menu.Append(MainFrame::MENU_RENAME_ITEM, L"重命名");
        menu.Append(MainFrame::MENU_MOVE_TO_RECYCLE_BIN, L"移动到回收站");
        menu.AppendSeparator();
        auto itemData = static_cast<MyTreeItemData*>(GetItemData(clickedItem));
        if (!itemData) break;
        if (!itemData->IsFolder()){
            AppendNoteTagAndCopyMenuItems(menu, clickedItem, itemData->GetID());
        }
        menu.Append(MainFrame::MENU_EXPORT_ITEM, L"导出...");
        break;
    }
    }
    if (menu.GetMenuItemCount() > 0){
        PopupMenu(&menu, popupPos); // 弹出菜单
    }
    if (!selectItem){
        CallAfter([this](){ m_contextMenuTarget = wxTreeItemId(); });
    }
}

void MyTreeCtrl::AppendNoteTagAndCopyMenuItems(wxMenu& menu, const wxTreeItemId& clickedItem, int itemID){
    auto addTagMenu = new wxMenu();
    auto removeTagMenu = new wxMenu();

    menu.AppendSubMenu(addTagMenu, L"添加标签");
    menu.AppendSubMenu(removeTagMenu, L"移除标签");

    sqlite3* db = GetMyAppInstance()->db;
    std::unordered_set<int> currentTagIDs = GetNoteTagList(db, itemID);

    for (const auto& [tagID, tagName] : m_TagsList){
        if (currentTagIDs.count(tagID)){
            wxMenuItem* menuItem = removeTagMenu->Append(wxID_ANY, tagName);
            menu.Bind(wxEVT_MENU, [this, clickedItem, tagID](wxCommandEvent&){
                this->RemoveTagForNote(clickedItem, tagID);
                }, menuItem->GetId());
        } else{
            wxMenuItem* menuItem = addTagMenu->Append(wxID_ANY, tagName);
            menu.Bind(wxEVT_MENU, [this, clickedItem, tagID](wxCommandEvent&){
                this->AddTagForNote(clickedItem, tagID);
                }, menuItem->GetId());
        }
    }

    // 检查子菜单是否为空，并设置可用状态
    bool hasAddTags = !addTagMenu->GetMenuItems().empty();
    bool hasRemoveTags = !removeTagMenu->GetMenuItems().empty();

    menu.GetMenuItems()[menu.GetMenuItemCount() - 2]->Enable(hasAddTags);
    menu.GetMenuItems()[menu.GetMenuItemCount() - 1]->Enable(hasRemoveTags);

    menu.AppendSeparator();
    menu.Append(MainFrame::MENU_COPY_AS_TXT, L"复制为 TXT 文件");
    menu.Append(MainFrame::MENU_COPY_AS_MD, L"复制为 MD 文件");
    menu.Append(MainFrame::MENU_COPY_WIKILINK, L"复制双链 ([[标题]])");
    menu.Append(MainFrame::MENU_COPY_NOTE_URI, L"复制笔记链接 (note://ID)");
}

void MyTreeCtrl::InitTreeCtrlIcons(){
    wxConfigBase* config = wxConfigBase::Get();
    auto TreeiconSize = config->ReadLong("Tree/IconSize", 64);
    if (TreeiconSize < 16 || TreeiconSize > 256)  TreeiconSize = 64;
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

bool MyTreeCtrl::LoadNoteForSelection(sqlite3* db, wxTreeItemId item, NoteSelectionData& outData, std::vector<uint32_t>& styleData){
    styleData.clear();
    outData.content.clear();
    outData.createTime.clear();
    outData.url.clear();
    outData.tags = L"无标签";

    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (!db || itemData == nullptr || itemData->GetNoteID() == -1){
        return false;
    }

    NoteReadHelper::NoteRecord record;
    std::string errMsg;
    if (!NoteReadHelper::LoadNoteRecord(db, itemData->GetID(), itemData->GetNoteID(), record, &errMsg)){
        _wxLogError("No note content found or query failed: %s", errMsg.c_str());
        return false;
    }

    outData.content = wxString::FromUTF8(record.contentUtf8.data(), record.contentUtf8.size());
    outData.createTime = CovertToLocalTime(record.createTimeUtc.c_str());
    outData.url = wxString::FromUTF8(record.urlUtf8.data(), record.urlUtf8.size());
    outData.tags = record.tagsUtf8.empty()
        ? wxString(L"无标签")
        : wxString::FromUTF8(record.tagsUtf8.data(), record.tagsUtf8.size());
    styleData = std::move(record.styleData);
    return true;
}

wxString MyTreeCtrl::GetNoteContent(sqlite3* db, wxTreeItemId item, std::vector<uint32_t>& styleData){
    styleData.clear();
    wxString content = wxEmptyString;
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));

    // 检查itemData和noteID是否有效
    if (!db || itemData == nullptr || itemData->GetNoteID() <= 0){
        return content;
    }

    const char* sql = "SELECT CONTENT, STYLEDATA FROM NOTES WHERE ID = ?;";
    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
        return content;
    }
    if (stmt.bindInt(1, itemData->GetNoteID()) != SQLITE_OK){
        _wxLogError("SQL bind failed: %s", sqlite3_errmsg(db));
        return content;
    }
    if (stmt.step() == SQLITE_ROW){
        const unsigned char* columnText = sqlite3_column_text(stmt.get(), 0);
        if (columnText){
            const int contentBytes = sqlite3_column_bytes(stmt.get(), 0);
            if (contentBytes > 0){
                content = wxString::FromUTF8(reinterpret_cast<const char*>(columnText), static_cast<size_t>(contentBytes));
            }
        }
        const void* blobData = sqlite3_column_blob(stmt.get(), 1);
        int totalBytes = sqlite3_column_bytes(stmt.get(), 1);
        styleData = DecodeStyleBlob(blobData, totalBytes);
    } else{
        _wxLogError("No note content found or query failed: %s", sqlite3_errmsg(db));
    }
    return content;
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

wxString MyTreeCtrl::GetWebNoteUrl(sqlite3* db, wxTreeItemId& item){
    wxString url = wxEmptyString;
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (itemData == nullptr || itemData->GetNoteID() == -1){
        return url;
    }

    const char* sql = "SELECT URL FROM NOTES WHERE ID = ?;";
    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
        return url;
    }
    if (stmt.bindInt(1, itemData->GetNoteID()) != SQLITE_OK){
        _wxLogError("SQL bind failed: %s", sqlite3_errmsg(db));
        return url;
    }
    if (stmt.step() == SQLITE_ROW){
        const unsigned char* urlText = sqlite3_column_text(stmt.get(), 0);
        if (urlText){
            url = wxString::FromUTF8(reinterpret_cast<const char*>(urlText));
        }
    } else{
        _wxLogError("No note url found or query failed: %s", sqlite3_errmsg(db));
    }
    return url;
}

void MyTreeCtrl::ExportNode(
    const wxString& currentBaseDir,
    const wxTreeItemId& item,
    const ExportOptions& options,
    NoteExportSession& session,
    std::unordered_set<std::wstring>& usedNames,
    OperationFeedback::ExportSummary& summary)
{
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (!itemData) return;

    const wxString itemTitle = itemData->GetName();

    std::string errMsg;
    auto noteView = session.FetchNote(itemData->GetNoteID(), &errMsg);
    if (noteView.Status() == NoteExportSession::FetchStatus::BindFailed){
        _wxLogError("SQL bind failed: %s", errMsg.c_str());
        const wxString reason = errMsg.empty()
            ? wxString(L"数据库参数绑定失败")
            : (wxString(L"数据库参数绑定失败：") + wxString::FromUTF8(errMsg.c_str()));
        summary.RecordFailure(itemTitle.ToStdWstring(), reason.ToStdWstring());
        return;
    } else if (noteView.Status() == NoteExportSession::FetchStatus::QueryFailed){
        _wxLogError("No note content found or query failed: %s", errMsg.c_str());
        const wxString reason = errMsg.empty()
            ? wxString(L"读取笔记内容失败")
            : (wxString(L"读取笔记内容失败：") + wxString::FromUTF8(errMsg.c_str()));
        summary.RecordFailure(itemTitle.ToStdWstring(), reason.ToStdWstring());
        return;
    }

    const wxString ext = wxString::FromUTF8(ExportFormatExtension(options.format));
    wxString safeName = SanitizeAndGetUniqueName(currentBaseDir, itemTitle, false, usedNames, ext);
    // 构建完整的文件路径
    wxFileName fileName(currentBaseDir, safeName, ext);
    wxString fullFilePath = fileName.GetFullPath();

    // 纯文本且不含元数据：直接写入原始 UTF-8 字节，避免额外分配与编码往返
    if (options.format == ExportFormat::PlainText && !options.includeMetadata){
        wxFile outFile;
        if (!outFile.Open(fullFilePath, wxFile::write)){
            _wxLogError("无法打开文件进行写入：%s", fullFilePath);
            summary.RecordFailure(fullFilePath.ToStdWstring(), L"无法打开文件进行写入");
            return;
        }
        bool writeOk = true;
        if (noteView.Data() != nullptr && noteView.Size() > 0){
            if (outFile.Write(noteView.Data(), noteView.Size()) != noteView.Size()){
                _wxLogError("文件内容写入失败：%s", fullFilePath);
                writeOk = false;
            }
        }
        if (!outFile.Close()){
            _wxLogError("关闭导出文件失败：%s", fullFilePath);
            writeOk = false;
        }
        if (!writeOk){
            summary.RecordFailure(fullFilePath.ToStdWstring(), L"写入文件内容失败");
            return;
        }
        summary.RecordExportedNote();
        return;
    }

    auto toUtf8String = [](const wxString& str) -> std::string {
        if (str.IsEmpty()) return {};
        wxCharBuffer buf = str.ToUTF8();
        const char* data = buf.data();
        if (!data) return {};
        return std::string(data, buf.length());
    };

    auto formatUtcTimestampToLocalUtf8 = [&toUtf8String](std::string_view utcTimestamp) -> std::string {
        if (utcTimestamp.empty()) return {};
        wxString timeStr = wxString::FromUTF8(utcTimestamp.data(), utcTimestamp.size());
        wxDateTime dt;
        if (dt.ParseDateTime(timeStr)){
            dt.MakeFromTimezone(wxDateTime::UTC);
            return toUtf8String(dt.Format("%Y-%m-%d %H:%M:%S"));
        }
        return std::string(utcTimestamp);
    };

    std::vector<uint32_t> styleData;
    if (options.format != ExportFormat::PlainText &&
        noteView.StyleBlobData() != nullptr &&
        noteView.StyleBlobSize() > 0){
        styleData = DecodeStyleBlob(noteView.StyleBlobData(), noteView.StyleBlobSize());
    }

    ExportNoteMetadata metadata;
    metadata.title = toUtf8String(itemTitle);
    if (options.includeMetadata){
        if (noteView.Status() == NoteExportSession::FetchStatus::Ok){
            metadata.createTime = formatUtcTimestampToLocalUtf8(noteView.CreateTime());
            metadata.modifyTime = formatUtcTimestampToLocalUtf8(noteView.ModifyTime());
            metadata.url.assign(noteView.Url());
        }
        std::string tagErr;
        metadata.tags = session.FetchNoteTags(itemData->GetID(), &tagErr);
        if (!tagErr.empty()){
            _wxLogError("SQL tag query failed: %s", tagErr.c_str());
            const wxString reason = wxString(L"读取笔记标签失败：") + wxString::FromUTF8(tagErr.c_str());
            summary.RecordFailure(itemTitle.ToStdWstring(), reason.ToStdWstring());
            return;
        }
    }

    // 写入文件（UTF-8 无 BOM）
    wxFile outFile;
    if (!outFile.Open(fullFilePath, wxFile::write)){
        _wxLogError("无法打开文件进行写入：%s", fullFilePath);
        summary.RecordFailure(fullFilePath.ToStdWstring(), L"无法打开文件进行写入");
        return;
    }

    const std::string serialized = SerializeNote(noteView.Content(), styleData, options, metadata);
    bool writeOk = true;
    if (!serialized.empty()){
        if (outFile.Write(serialized.data(), serialized.size()) != serialized.size()){
            _wxLogError("文件内容写入失败：%s", fullFilePath);
            writeOk = false;
        }
    }
    if (!outFile.Close()){
        _wxLogError("关闭导出文件失败：%s", fullFilePath);
        writeOk = false;
    }
    if (!writeOk){
        summary.RecordFailure(fullFilePath.ToStdWstring(), L"写入文件内容失败");
        return;
    }
    summary.RecordExportedNote();
}

void MyTreeCtrl::OnEmptyRecycleBin(wxCommandEvent& event){
    sqlite3* db = GetMyAppInstance()->db;
    if (!db){
        return;
    }

    int trashedCount = 0;
    {
        const char* countSql = "SELECT COUNT(*) FROM PATHS WHERE TRASHED = 1;";
        SqliteStmt countStmt(db, countSql);
        if (!countStmt.ok()){
            _wxLogError("SQL error preparing count statement: %s", sqlite3_errmsg(db));
            return;
        }
        if (countStmt.step() == SQLITE_ROW){
            trashedCount = sqlite3_column_int(countStmt.get(), 0);
        }
    }

    if (trashedCount <= 0){
        return;
    }

    wxString confirmMsg = wxString::Format(
        L"确定要清空回收站吗？\n这将永久删除回收站中的 %d 个项目，且此操作不可恢复。",
        trashedCount);
    if (wxMessageBox(confirmMsg, L"确认清空回收站", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, m_mainFrame) != wxYES){
        return;
    }

    std::vector<int> itemsToDelete;
    std::vector<int> deletedNoteIds;
    bool commitOk = false;
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error in OnEmptyRecycleBin: %s", tx.LastErrorMessage().c_str());
        } else {
            int rc = SQLITE_OK;
            bool prepared = false;
            {
                const char* sql = "DELETE FROM PATHS WHERE TRASHED = 1 RETURNING ID, NOTE_ID;";
                SqliteStmt stmt(db, sql);
                if (!stmt.ok()){
                    _wxLogError("SQL error preparing statement: %s", sqlite3_errmsg(db));
                } else {
                    prepared = true;
                    while ((rc = stmt.step()) == SQLITE_ROW){
                        int id = sqlite3_column_int(stmt.get(), 0);
                        int noteId = sqlite3_column_int(stmt.get(), 1);
                        itemsToDelete.push_back(id);
                        if (noteId > 0){
                            deletedNoteIds.push_back(noteId);
                        }
                    }
                }
            }
            if (prepared){
                if (rc != SQLITE_DONE){
                    _wxLogError("SQL error emptying recycle bin: %s", sqlite3_errmsg(db));
                } else if (!tx.Commit()){
                    _wxLogError("SQL commit error in OnEmptyRecycleBin: %s", tx.LastErrorMessage().c_str());
                } else {
                    commitOk = true;
                }
            }
        }
    }

    if (!commitOk){
        wxMessageBox(L"清空回收站失败：数据库操作出错，更改已回滚。", L"清空失败", wxOK | wxICON_ERROR, m_mainFrame);
        return;
    }

    if (m_mainFrame){
        for (int noteId : deletedNoteIds){
            m_mainFrame->CancelPendingAccessTime(noteId);
        }
    }

    //处理焦点：无论当前是否停留在回收站子项，清空前都切回回收站根节点，防止后续事件携带已删除子项的失效句柄
    auto currentItem = m_idToItem[TrashRootID];
    if (GetSelection() != currentItem){
        SelectItem(currentItem);
    }

    for (auto&& id : itemsToDelete){
        m_idToItem.erase(id);
        m_idToData.erase(id);
    }
    if (!itemsToDelete.empty()){
        std::unordered_set<int> deletedSet(itemsToDelete.begin(), itemsToDelete.end());
        m_navHistory.RemoveIf([&deletedSet](const NavHistoryKey& key) {
            return key.kind == NavHistoryKey::Kind::PathOrRoot && deletedSet.count(key.id) > 0;
        });
    }
    m_pendingTrashChildren.clear();
    m_trashLoaded = true;
    AdvanceSelectionGeneration();
    DeleteChildren(m_idToItem[TrashRootID]);
    SetItemHasChildren(m_idToItem[TrashRootID], false);
    const uint64_t generation = AdvanceSelectionGeneration();
    auto cardList = std::make_shared<std::vector<CardData>>();
    CardViewContext context;
    context.kind = CardViewKind::Trash;
    context.title = GetItemText(currentItem);
    context.canEmptyTrash = true;
    ShowFolderContentEvent evt(EVT_SHOW_FOLDER_CONTENT, GetId(), generation, std::move(cardList), std::move(context));
    wxPostEvent(m_mainFrame->m_cardViewPanel, evt);
    event.Skip();
}

void MyTreeCtrl::OnDeleteItem(wxCommandEvent& event){
    DeleteTrashedItemWithConfirm(GetMenuActionTarget());
    if (m_mainFrame) m_mainFrame->RefreshBacklinks();
    event.Skip();
}

void MyTreeCtrl::OnRemoveToTrash(wxCommandEvent& event){
    auto item = GetMenuActionTarget();
    if (!item.IsOk() || !IsTreeItemAlive(item)) return;
    if ((GetTreeItemType(item) != FolderItemID) && (GetTreeItemType(item) != WebCollectionItemID)) return;
    auto trashRootIt = m_idToItem.find(TrashRootID);
    if (trashRootIt == m_idToItem.end() || !trashRootIt->second.IsOk()) return;

    wxTreeItemId activeSelection = GetSelection();
    const bool preserveCardView = CardMenuActionHelper::ShouldPreserveCardViewAfterMove(
        m_mainFrame && m_mainFrame->GetCurrentSimplebookPageID() == MainFrame::ID_CardViewPage,
        activeSelection == item);

    wxTreeItemId movedItem = TreeMoveItem(item, trashRootIt->second, 2, !preserveCardView);
    if (movedItem.IsOk() && preserveCardView && activeSelection.IsOk() && IsTreeItemAlive(activeSelection)){
        RefreshCardViewForSelection(activeSelection);
    }
    if (m_mainFrame) m_mainFrame->RefreshBacklinks();
}

void MyTreeCtrl::OnRestoreFromTrash(wxCommandEvent& event){
    auto item = GetMenuActionTarget();
    if (!item.IsOk() || !IsTreeItemAlive(item) || GetTreeItemType(item) != TrashItemID) return;
    auto folderRootIt = m_idToItem.find(FolderRootID);
    if (folderRootIt == m_idToItem.end() || !folderRootIt->second.IsOk()) return;

    wxTreeItemId activeSelection = GetSelection();
    const bool preserveCardView = CardMenuActionHelper::ShouldPreserveCardViewAfterMove(
        m_mainFrame && m_mainFrame->GetCurrentSimplebookPageID() == MainFrame::ID_CardViewPage,
        activeSelection == item);

    wxString itemName = GetItemText(item);
    wxTreeItemId restoredItem = TreeMoveItem(item, folderRootIt->second, 3, !preserveCardView);
    if (restoredItem.IsOk()){
        if (preserveCardView && activeSelection.IsOk() && IsTreeItemAlive(activeSelection)){
            RefreshCardViewForSelection(activeSelection);
        }
        if (m_mainFrame){
            m_mainFrame->SetStatusText(wxString::Format(L"已还原: %s", itemName), 0);
        }
    }
}

void MyTreeCtrl::OnRenameItem(wxCommandEvent& event){
    wxTreeItemId selected = GetMenuActionTarget();
    if (selected.IsOk()){
        EnsureVisible(selected);
        EditLabel(selected);
    }
}

wxTreeItemId MyTreeCtrl::InsertTreeNodeWithSiblingOrder(
    const wxTreeItemId& clickedItem,
    const wxString& name,
    int icon,
    bool isFolder,
    const wxString& initialContent){
    auto clickedItemData = static_cast<MyTreeItemData*>(GetItemData(clickedItem));
    if (!clickedItemData) return wxTreeItemId();

    sqlite3* db = GetMyAppInstance()->db;
    if (!db) return wxTreeItemId();

    wxTreeItemId parentItem;
    int order = 0;
    int parentID = 0;
    if (clickedItemData->IsFolder()){
        parentItem = clickedItem;
        order = GetChildrenCount(parentItem, false);
        parentID = clickedItemData->GetID();
    } else{
        parentItem = GetItemParent(clickedItem);
        order = clickedItemData->GetNodeOrder() + 1;
        parentID = clickedItemData->GetParentID();
    }

    wxString nodeName = name;
    long long newItemID = -1;
    long long noteID = -1;
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error in InsertTreeNodeWithSiblingOrder: %s", tx.LastErrorMessage().c_str());
            return wxTreeItemId();
        }

        // 1. 在数据库中插入 PATHS（以及笔记对应的 NOTES）记录
        const int typeValue = isFolder ? TreeIcon::ICON_DEFAULT_FOLDER : 0;
        newItemID = AppendNewRecordToPaths(db, nodeName, parentID, typeValue, order, icon, -1);
        if (newItemID == -1){
            _wxLogError(isFolder ? L"无法在数据库中创建新文件夹。" : L"无法在数据库PATHS中创建新笔记。");
            return wxTreeItemId();
        }

        if (!isFolder){
            noteID = AppendNewRecordToNotes(db, initialContent, static_cast<int>(newItemID));
            if (noteID == -1){
                _wxLogError(L"无法在数据库NOTES中创建新笔记。");
                return wxTreeItemId();
            }
            const char* sql = "UPDATE PATHS SET NOTE_ID = ? WHERE ID = ?;";
            SqliteStmt stmt(db, sql);
            if (!stmt.ok() || stmt.bindInt(1, static_cast<int>(noteID)) != SQLITE_OK ||
                stmt.bindInt(2, static_cast<int>(newItemID)) != SQLITE_OK || stmt.step() != SQLITE_DONE){
                _wxLogError("SQL error updating NOTE_ID: %s", sqlite3_errmsg(db));
                return wxTreeItemId();
            }
            if (!initialContent.IsEmpty()){
                if (!NoteLinkDb::SyncOutgoingLinksInTxn(db, static_cast<int>(newItemID), WxStringToUtf8StdString(initialContent))){
                    _wxLogError("SQL error syncing links for new note: %s", sqlite3_errmsg(db));
                    return wxTreeItemId();
                }
            }
            if (!NoteLinkDb::RefreshTargetPathIdsForTitleInTxn(db, WxStringToUtf8StdString(nodeName))){
                _wxLogError("SQL error refreshing target links for new note: %s", sqlite3_errmsg(db));
                return wxTreeItemId();
            }
        }

        // 2. 更新后续兄弟节点的数据库 NODE_ORDER（在 COMMIT 前完成，失败回滚不污染 UI/map）
        if (!clickedItemData->IsFolder()){
            const char* orderSql = "UPDATE PATHS SET NODE_ORDER = ? WHERE ID = ?;";
            SqliteStmt orderStmt(db, orderSql);
            if (!orderStmt.ok()){
                _wxLogError(L"SQL 语句准备失败: %s", wxString::FromUTF8(sqlite3_errmsg(db)));
                return wxTreeItemId();
            }

            int i = order + 1;
            for (auto it = GetNextSibling(clickedItem); it.IsOk(); it = GetNextSibling(it)){
                auto itData = static_cast<MyTreeItemData*>(GetItemData(it));
                if (!itData) continue;

                orderStmt.bindInt(1, i);
                orderStmt.bindInt(2, itData->GetID());

                if (orderStmt.step() != SQLITE_DONE){
                    _wxLogError("SQL error updating NODE_ORDER: %s", sqlite3_errmsg(db));
                    return wxTreeItemId();
                }
                orderStmt.reset();
                i++;
            }
        }

        if (!tx.Commit()){
            _wxLogError("SQL commit error in InsertTreeNodeWithSiblingOrder: %s", tx.LastErrorMessage().c_str());
            return wxTreeItemId();
        }
    }

    // 3. 数据库提交成功后，再同步创建树节点与更新内存状态
    auto* nodeData = new MyTreeItemData(static_cast<int>(newItemID), parentID, nodeName, order, icon, static_cast<int>(noteID), isFolder, false, false);
    wxTreeItemId newItem = clickedItemData->IsFolder()
        ? AppendItem(parentItem, nodeName, icon, -1, nodeData)
        : InsertItem(parentItem, clickedItem, nodeName, icon, -1, nodeData);

    if (!newItem.IsOk()){
        _wxLogError(L"无法创建树节点。");
        delete nodeData;
        return wxTreeItemId();
    }

    m_idToItem[static_cast<int>(newItemID)] = newItem;
    m_idToData[static_cast<int>(newItemID)] = nodeData;
    if (!clickedItemData->IsFolder()){
        int i = order + 1;
        for (auto it = GetNextSibling(newItem); it.IsOk(); it = GetNextSibling(it)){
            if (auto itData = static_cast<MyTreeItemData*>(GetItemData(it))){
                itData->SetNodeOrder(i++);
            }
        }
    }

    if (!IsExpanded(parentItem)){ Expand(parentItem); }
    return newItem;
}

void MyTreeCtrl::OnNewFolder(wxCommandEvent& event){
    auto clickedItem = GetMenuActionTarget();
    int itemType = GetTreeItemType(clickedItem);

    if (itemType != FolderRootID && itemType != FolderItemID && itemType != WebCollectionRootID && itemType != WebCollectionItemID){
        clickedItem = m_idToItem[FolderRootID];
    }

    wxTreeItemId folderItem = InsertTreeNodeWithSiblingOrder(clickedItem, L"新文件夹", TreeIcon::ICON_DEFAULT_FOLDER, true);
    if (!folderItem.IsOk()) return;

    SelectItem(folderItem);
    ScheduleEditLabel(folderItem);
}

void MyTreeCtrl::OnNewNote(wxCommandEvent& event){
    CreateNoteWithContent(L"新笔记", wxEmptyString, true);
}

bool MyTreeCtrl::CreateNoteWithContent(const wxString& initialTitle, const wxString& initialContent, bool scheduleRename){
    auto clickedItem = GetMenuActionTarget();
    int itemType = GetTreeItemType(clickedItem);
    if (itemType != FolderRootID && itemType != FolderItemID){
        clickedItem = m_idToItem[FolderRootID];
    }

    wxString newNoteName = initialTitle.IsEmpty() ? wxString(L"新笔记") : initialTitle;
    wxTreeItemId noteItem = InsertTreeNodeWithSiblingOrder(clickedItem, newNoteName, TreeIcon::ICON_NOTE, false, initialContent);
    if (!noteItem.IsOk()) return false;

    // UI操作
    SelectItem(noteItem);
    if (scheduleRename) {
        ScheduleEditLabel(noteItem);
    }
    return true;
}

void MyTreeCtrl::OnNewTag(wxCommandEvent& event){
    auto tagsRootIt = m_idToItem.find(TagsRootID);
    if (tagsRootIt == m_idToItem.end() || !tagsRootIt->second.IsOk()){
        return;
    }
    wxTreeItemId parentItem = tagsRootIt->second;
    sqlite3* db = GetMyAppInstance()->db;
    if (!db) return;

    wxString baseName = L"新标签";
    wxString tagName = baseName;
    int counter = 0;
    bool found;
    do{
        found = false;
        for (const auto& pair : m_TagsList){
            if (pair.second == tagName){
                found = true;
                break;
            }
        }
        if (found){
            counter++;
            tagName = wxString::Format(L"%s%d", baseName, counter);
        }
    } while (found); // 直到找到不重复的名称

    int newTagID = -1;
    bool commitOk = false;
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error in OnNewTag: %s", tx.LastErrorMessage().c_str());
        } else {
            newTagID = AddNewTag(db, tagName);
            if (newTagID > 0){
                if (!tx.Commit()){
                    _wxLogError("SQL commit error in OnNewTag: %s", tx.LastErrorMessage().c_str());
                } else {
                    commitOk = true;
                }
            }
        }
    }

    if (!commitOk){
        wxMessageBox(L"新建标签失败：数据库操作出错，更改已回滚。", L"新建失败", wxOK | wxICON_ERROR, m_mainFrame);
        return;
    }

    auto order = GetChildrenCount(parentItem, false);
    MyTreeItemData* newTagData = new MyTreeItemData(newTagID, TagsRootID, tagName, order, TreeIcon::ICON_TAG, -1, false, false, false);
    auto newTagItem = AppendItem(parentItem, tagName, TreeIcon::ICON_TAG, -1, newTagData);
    if (!newTagItem.IsOk()){
        delete newTagData;
        _wxLogError(L"无法创建标签树节点。");
        return;
    }
    m_TagsList[newTagID] = tagName;
    SelectItem(newTagItem);
    ScheduleEditLabel(newTagItem);
}

void MyTreeCtrl::OnRemoveTag(wxCommandEvent& event){
    RemoveTagWithConfirm(GetMenuActionTarget());
    event.Skip();
}

void MyTreeCtrl::OnImportNote(wxCommandEvent& event){
    auto clickedItem = GetMenuActionTarget();
    if (!clickedItem.IsOk()) return;
    int itemType = GetTreeItemType(clickedItem);
    if (itemType != FolderRootID && itemType != FolderItemID){
        clickedItem = m_idToItem[FolderRootID];
    }
    auto clickedItemData = static_cast<MyTreeItemData*>(GetItemData(clickedItem));
    if (!clickedItemData) return;

    if (!clickedItemData->IsFolder()){
        clickedItem = GetItemParent(clickedItem);
        clickedItemData = static_cast<MyTreeItemData*>(GetItemData(clickedItem));
    }

    // 弹出文件选择对话框 (支持多选 TXT / MD)
    wxFileDialog openFileDialog(
        this,
        L"选择要导入的笔记文件",
        wxEmptyString,
        wxEmptyString,
        L"文本与 Markdown 文件 (*.txt;*.md)|*.txt;*.md|TXT 文件 (*.txt)|*.txt|Markdown 文件 (*.md)|*.md|所有文件 (*.*)|*.*",
        wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE
    );

    if (openFileDialog.ShowModal() == wxID_CANCEL)return;

    // 获取所有选中的文件路径
    wxArrayString paths;
    openFileDialog.GetPaths(paths);
    OperationFeedback::ImportSummary summary;
    summary.isFolderImport = false;

    if (paths.IsEmpty()){
        if (m_mainFrame){
            m_mainFrame->SetStatusText(wxString(OperationFeedback::FormatImportStatusMessage(summary)), 0);
        }
        return;
    }

    sqlite3* db = GetMyAppInstance()->db;
    if (!db){
        summary.RecordRollback(L"", L"数据库未就绪");
        if (m_mainFrame){
            m_mainFrame->SetStatusText(wxString(OperationFeedback::FormatImportStatusMessage(summary)), 0);
        }
        const wxString logPath = wxNotepadLog::GetErrorLogPath();
        wxMessageBox(
            wxString(OperationFeedback::FormatImportRollbackDialogMessage(summary, logPath.ToStdWstring())),
            wxString(OperationFeedback::FormatImportRollbackDialogTitle(summary)),
            wxOK | wxICON_ERROR,
            m_mainFrame);
        return;
    }

    Freeze();
    bool commitOk = false;
    std::vector<int> createdIds;
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error in OnImportNote: %s", tx.LastErrorMessage().c_str());
            const wxString reason = tx.LastErrorMessage().empty()
                ? wxString(L"无法启动数据库事务")
                : (wxString(L"无法启动数据库事务：") + wxString::FromUTF8(tx.LastErrorMessage().c_str()));
            summary.RecordRollback(L"", reason.ToStdWstring());
        } else {
            // 遍历并导入每个文件
            bool allSuccess = true;
            for (const wxString& path : paths){
                wxString noteErrorReason;
                if (!ImportSingleNote(clickedItem, path, &createdIds, &noteErrorReason)){
                    allSuccess = false; // 标记失败
                    summary.RecordRollback(
                        path.ToStdWstring(),
                        noteErrorReason.IsEmpty() ? std::wstring(L"导入文件失败") : noteErrorReason.ToStdWstring());
                    break;
                }
                summary.RecordImportedNote();
            }
            if (allSuccess && tx.Commit()){
                commitOk = true;
            } else if (allSuccess){
                _wxLogError("SQL commit error in OnImportNote: %s", tx.LastErrorMessage().c_str());
                const wxString reason = tx.LastErrorMessage().empty()
                    ? wxString(L"提交数据库事务失败")
                    : (wxString(L"提交数据库事务失败：") + wxString::FromUTF8(tx.LastErrorMessage().c_str()));
                summary.RecordRollback(L"", reason.ToStdWstring());
            }
        }
    }
    if (!commitOk){
        AdvanceSelectionGeneration();
        SetEvtHandlerEnabled(false);
        for (auto it = createdIds.rbegin(); it != createdIds.rend(); ++it){
            auto itemIt = m_idToItem.find(*it);
            if (itemIt != m_idToItem.end() && itemIt->second.IsOk()){
                Delete(itemIt->second);
            }
            m_idToItem.erase(*it);
            m_idToData.erase(*it);
        }
        SetEvtHandlerEnabled(true);
        if (!createdIds.empty()){
            std::unordered_set<int> deletedSet(createdIds.begin(), createdIds.end());
            m_navHistory.RemoveIf([&deletedSet](const NavHistoryKey& key) {
                return key.kind == NavHistoryKey::Kind::PathOrRoot && deletedSet.count(key.id) > 0;
            });
        }
        _wxLogMessage(L"导入中断，已回滚更改。");
    }
    Thaw();
    if (commitOk){
        Expand(clickedItem);
        PostEventToCardViewPanel(clickedItem);
    }
    if (m_mainFrame){
        m_mainFrame->SetStatusText(wxString(OperationFeedback::FormatImportStatusMessage(summary)), 0);
    }
    if (summary.rolledBack){
        const wxString logPath = wxNotepadLog::GetErrorLogPath();
        wxMessageBox(
            wxString(OperationFeedback::FormatImportRollbackDialogMessage(summary, logPath.ToStdWstring())),
            wxString(OperationFeedback::FormatImportRollbackDialogTitle(summary)),
            wxOK | wxICON_ERROR,
            m_mainFrame);
    }
}

void MyTreeCtrl::OnExportItem(wxCommandEvent& event){
    auto item = GetMenuActionTarget();
    if (!item.IsOk()) return;
    auto type = GetTreeItemType(item);
    if (type != FolderItemID && type != FolderRootID && type != WebCollectionItemID && type != WebCollectionRootID)return;

    if (m_mainFrame){
        m_mainFrame->SaveCurrentNoteIfModified();
    }

    wxString itemName = GetItemText(item);
    wxString lastDir;
    ExportFormat lastFormat = ExportFormat::Html;
    bool lastIncludeMetadata = false;

    if (wxConfigBase* config = wxConfigBase::Get()){
        lastDir = config->Read("Export/LastDir", wxEmptyString);
        long savedFormat = config->ReadLong("Export/Format", static_cast<long>(ExportFormat::Html));
        if (savedFormat == static_cast<long>(ExportFormat::PlainText)){
            lastFormat = ExportFormat::PlainText;
        } else if (savedFormat == static_cast<long>(ExportFormat::Markdown)){
            lastFormat = ExportFormat::Markdown;
        } else{
            lastFormat = ExportFormat::Html;
        }
        lastIncludeMetadata = config->ReadBool("Export/IncludeMetadata", false);
    }

    ExportDialog exportDialog(this, itemName, lastDir, lastFormat, lastIncludeMetadata);
    if (exportDialog.ShowModal() != wxID_OK) return;
    if (!item.IsOk() || !IsTreeItemAlive(item)) return;

    const ExportOptions options = exportDialog.GetExportOptions();
    const wxString base_dir = exportDialog.GetTargetDirectory();

    if (wxConfigBase* config = wxConfigBase::Get()){
        config->Write("Export/LastDir", base_dir);
        config->Write("Export/Format", static_cast<long>(options.format));
        config->Write("Export/IncludeMetadata", options.includeMetadata);
        config->Flush();
    }

    const OperationFeedback::ExportSummary summary = RecursiveExportNode(base_dir, item, options);
    if (m_mainFrame){
        m_mainFrame->SetStatusText(
            wxString(OperationFeedback::FormatExportStatusMessage(summary, base_dir.ToStdWstring())),
            0);
    }
    if (summary.HasFailures()){
        const wxString logPath = wxNotepadLog::GetErrorLogPath();
        const long iconFlag = summary.IsPartialFailure() ? wxICON_WARNING : wxICON_ERROR;
        wxMessageBox(
            wxString(OperationFeedback::FormatExportDialogMessage(summary, logPath.ToStdWstring())),
            wxString(OperationFeedback::FormatExportDialogTitle(summary)),
            wxOK | iconFlag,
            m_mainFrame);
    }
}

void MyTreeCtrl::OnImportFolder(wxCommandEvent& event){
    auto clickedItem = GetMenuActionTarget();
    int itemType = GetTreeItemType(clickedItem);
    MyTreeItemData* clickedItemData = nullptr;
    if (itemType != FolderRootID && itemType != FolderItemID){
        clickedItem = m_idToItem[FolderRootID];
    }
    clickedItemData = static_cast<MyTreeItemData*>(GetItemData(clickedItem));
    if (!clickedItemData->IsFolder()){
        clickedItem = GetItemParent(clickedItem);
        clickedItemData = static_cast<MyTreeItemData*>(GetItemData(clickedItem));
    }
    wxDirDialog dirDialog(
        this,
        L"导入文件夹",
        wxEmptyString,
        wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST
    );
    if (dirDialog.ShowModal() == wxID_CANCEL)return;

    wxString rootPath = dirDialog.GetPath();

    // 3. 开始递归导入
    const OperationFeedback::ImportSummary summary = RecursiveImportFolder(clickedItem, rootPath);
    if (!summary.rolledBack && !summary.IsZeroFiles()){
        PostEventToCardViewPanel(clickedItem);
    }
    if (m_mainFrame){
        m_mainFrame->SetStatusText(
            wxString(OperationFeedback::FormatImportStatusMessage(summary, rootPath.ToStdWstring())),
            0);
    }
    if (summary.rolledBack){
        const wxString logPath = wxNotepadLog::GetErrorLogPath();
        wxMessageBox(
            wxString(OperationFeedback::FormatImportRollbackDialogMessage(summary, logPath.ToStdWstring())),
            wxString(OperationFeedback::FormatImportRollbackDialogTitle(summary)),
            wxOK | wxICON_ERROR,
            m_mainFrame);
    }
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
OperationFeedback::ExportSummary MyTreeCtrl::RecursiveExportNode(const wxString& currentBaseDir, const wxTreeItemId& item, const ExportOptions& options){
    OperationFeedback::ExportSummary summary;
    if (!item.IsOk()) return summary;
    sqlite3* db = GetMyAppInstance()->db;
    if (!db){
        _wxLogError("Export failed: database handle is null");
        summary.RecordFailure(currentBaseDir.ToStdWstring(), L"数据库未就绪");
        return summary;
    }

    NoteExportSession session;
    std::string errMsg;
    const bool needFullNote = (options.format != ExportFormat::PlainText) || options.includeMetadata;
    const auto queryMode = needFullNote
        ? NoteExportSession::QueryMode::FullNote
        : NoteExportSession::QueryMode::ContentOnly;
    const auto initStatus = session.Begin(db, queryMode, options.includeMetadata, &errMsg);
    if (initStatus == NoteExportSession::InitStatus::BeginTransactionFailed){
        _wxLogError("SQL begin error: %s", errMsg.c_str());
        const wxString reason = errMsg.empty()
            ? wxString(L"无法启动数据库读取事务")
            : (wxString(L"无法启动数据库读取事务：") + wxString::FromUTF8(errMsg.c_str()));
        summary.RecordFailure(currentBaseDir.ToStdWstring(), reason.ToStdWstring());
        return summary;
    }
    if (initStatus == NoteExportSession::InitStatus::PrepareFailed){
        _wxLogError("SQL prepare failed: %s", errMsg.c_str());
        const wxString reason = errMsg.empty()
            ? wxString(L"准备数据库查询失败")
            : (wxString(L"准备数据库查询失败：") + wxString::FromUTF8(errMsg.c_str()));
        summary.RecordFailure(currentBaseDir.ToStdWstring(), reason.ToStdWstring());
        return summary;
    }
    if (initStatus != NoteExportSession::InitStatus::Ok){
        _wxLogError("Export session init failed: %s", errMsg.c_str());
        summary.RecordFailure(currentBaseDir.ToStdWstring(), L"初始化导出会话失败");
        return summary;
    }

    std::unordered_set<std::wstring> rootUsedNames;
    RecursiveExportNode(currentBaseDir, item, options, session, rootUsedNames, summary);
    return summary;
}

void MyTreeCtrl::RecursiveExportNode(
    const wxString& currentBaseDir,
    const wxTreeItemId& item,
    const ExportOptions& options,
    NoteExportSession& session,
    std::unordered_set<std::wstring>& usedNames,
    OperationFeedback::ExportSummary& summary)
{
    if (!item.IsOk()) return;

    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (!itemData) return;

    // A. 文件夹处理
    if (itemData->IsFolder()){

        // 1. 获取唯一的文件夹名称
        wxString uniqueDirName = SanitizeAndGetUniqueName(
            currentBaseDir,
            itemData->GetName(),
            true, // 目标是文件夹
            usedNames
        );

        // 2. 构建当前节点的完整绝对路径
        wxFileName current_path_obj(currentBaseDir, wxEmptyString);
        current_path_obj.AppendDir(uniqueDirName); // 使用唯一名称作为目录
        wxString current_full_path = current_path_obj.GetFullPath();

        // 3. 创建目录
        if (!wxFileName::DirExists(current_full_path)){
            if (!wxFileName::Mkdir(current_full_path, 0777, wxPATH_MKDIR_FULL)){
                _wxLogError(L"无法创建导出目录：%s", current_full_path);
                summary.RecordFailure(current_full_path.ToStdWstring(), L"无法创建目录");
                return;
            }
            summary.RecordCreatedFolder();
        }

        // 4. 遍历子节点并递归调用
        if (HasChildren(item)){
            std::unordered_set<std::wstring> childUsedNames;
            wxTreeItemIdValue cookie;
            wxTreeItemId child = GetFirstChild(item, cookie);
            while (child.IsOk()){
                // 递归调用，将当前创建的唯一路径作为子节点的 BaseDir
                RecursiveExportNode(current_full_path, child, options, session, childUsedNames, summary);
                child = GetNextChild(item, cookie);
            }
        }
    }
    // B. 笔记处理（将路径拼接交给 ExportNode）
    else{
        ExportNode(currentBaseDir, item, options, session, usedNames, summary);
    }
}

// 读取文本
inline static wxString ReadFileContentWithEncoding(const wxString& filePath, bool& outOk){
    outOk = false;
    wxFile file;
    if (!file.Open(filePath, wxFile::read)){
        return wxEmptyString;
    }

    const wxFileOffset len = file.Length();
    if (len < 0){
        return wxEmptyString;
    }
    if (len == 0){
        outOk = true;
        return wxEmptyString;
    }
    char* rawBuffer = static_cast<char*>(malloc(static_cast<size_t>(len)));
    if (!rawBuffer){
        return wxEmptyString;
    }

    if (file.Read(rawBuffer, static_cast<size_t>(len)) != static_cast<ssize_t>(len)){
        free(rawBuffer);
        return wxEmptyString;
    }
    file.Close();

    size_t bomOffset = 0;
    const wxMBConv* convToUse = &wxConvUTF8;
    const unsigned char* uBuf = reinterpret_cast<const unsigned char*>(rawBuffer);
    if (len >= 3 && uBuf[0] == 0xEF && uBuf[1] == 0xBB && uBuf[2] == 0xBF){
        // UTF-8 with BOM
        bomOffset = 3;
        convToUse = &wxConvUTF8;
    } else if (len >= 2 && uBuf[0] == 0xFF && uBuf[1] == 0xFE){
        // UTF-16 Little Endian
        bomOffset = 2;
        static wxMBConvUTF16LE utf16le;
        convToUse = &utf16le;
    } else if (len >= 2 && uBuf[0] == 0xFE && uBuf[1] == 0xFF){
        // UTF-16 Big Endian
        bomOffset = 2;
        static wxMBConvUTF16BE utf16be;
        convToUse = &utf16be;
    }

    // 仅含 BOM 的空文件直接返回空串，避免回退本地编码把 BOM 解成乱码
    if (static_cast<size_t>(len) <= bomOffset){
        free(rawBuffer);
        outOk = true;
        return wxEmptyString;
    }

    wxString content(rawBuffer + bomOffset, *convToUse, static_cast<size_t>(len - bomOffset));

    if (content.IsEmpty() && bomOffset == 0 && len > 0){
        // 非 UTF-8 无 BOM 文件优先按系统本地编码（如中文 Windows GBK）解码，失败再回退 ISO-8859-1
        content = wxString(rawBuffer, wxConvLocal, static_cast<size_t>(len));
        if (content.IsEmpty()) {
            content = wxString(rawBuffer, wxConvISO8859_1, static_cast<size_t>(len));
        }
    }

    free(rawBuffer);
    outOk = true;

    return content;
}

bool MyTreeCtrl::ImportSingleNote(const wxTreeItemId& root, const wxString& filepath, std::vector<int>* createdIds, wxString* outErrorReason){
    auto setError = [outErrorReason](const wxString& reason){
        if (outErrorReason){
            *outErrorReason = reason;
        }
    };
    if (!root.IsOk()){
        setError(L"目标目录节点无效");
        return false;
    }
    auto rootData = static_cast<MyTreeItemData*>(GetItemData(root));
    if (!rootData){
        setError(L"目标目录数据无效");
        return false;
    }

    bool readOk = false;
    wxString noteString = ReadFileContentWithEncoding(filepath, readOk);
    if (!readOk){
        _wxLogError(L"无法读取要导入的文件：%s", filepath);
        setError(L"无法读取文件内容");
        return false;
    }

    int order = GetChildrenCount(root, false);
    int parentID = rootData->GetID();
    wxFileName file{ filepath };
    auto name = file.GetName();
    if (name.IsEmpty()){
        name = file.GetFullName();
    }
    sqlite3* db = GetMyAppInstance()->db;
    if (!db){
        setError(L"数据库未就绪");
        return false;
    }

    auto newItemID = AppendNewRecordToPaths(db, name, parentID, TreeIcon::ICON_NOTE, order, TreeIcon::ICON_NOTE, -1);
    if (newItemID == -1){
        _wxLogError(L"无法在数据库PATHS中创建新笔记。");
        setError(L"无法在数据库 PATHS 中创建新笔记");
        return false;
    }
    auto noteID = AppendNewRecordToNotes(db, noteString, newItemID);
    if (noteID == -1){
        _wxLogError(L"无法在数据库NOTES中创建新笔记。");
        setError(L"无法在数据库 NOTES 中创建新笔记");
        return false;
    }
    // 更新PATHS表中的NOTE_ID字段
    {
        const char* sql = "UPDATE PATHS SET NOTE_ID = ? WHERE ID = ?;";
        SqliteStmt stmt(db, sql);
        if (!stmt.ok() || stmt.bindInt(1, static_cast<int>(noteID)) != SQLITE_OK ||
            stmt.bindInt(2, static_cast<int>(newItemID)) != SQLITE_OK || stmt.step() != SQLITE_DONE){
            _wxLogError("SQL error updating NOTE_ID: %s", sqlite3_errmsg(db));
            setError(wxString(L"更新笔记关联记录失败：") + wxString::FromUTF8(sqlite3_errmsg(db)));
            return false;
        }
    }
    if (!noteString.IsEmpty()){
        if (!NoteLinkDb::SyncOutgoingLinksInTxn(db, static_cast<int>(newItemID), WxStringToUtf8StdString(noteString))){
            _wxLogError("SQL error syncing links for imported note: %s", sqlite3_errmsg(db));
            return false;
        }
    }
    if (!NoteLinkDb::RefreshTargetPathIdsForTitleInTxn(db, WxStringToUtf8StdString(name))){
        _wxLogError("SQL error refreshing target links for imported note: %s", sqlite3_errmsg(db));
        return false;
    }

    auto noteData = new MyTreeItemData(newItemID, parentID, name, order, TreeIcon::ICON_NOTE, noteID, false, false, false);
    auto noteItem = AppendItem(root, name, TreeIcon::ICON_NOTE, -1, noteData);
    if (!noteItem.IsOk()){
        _wxLogError(L"无法创建树节点。");
        setError(L"无法创建树节点");
        delete noteData;
        return false;
    }
    m_idToItem[newItemID] = noteItem;
    m_idToData[newItemID] = noteData;
    if (createdIds){
        createdIds->push_back(static_cast<int>(newItemID));
    }
    return true;
}

OperationFeedback::ImportSummary MyTreeCtrl::RecursiveImportFolder(const wxTreeItemId& root, const wxString& currentFolderPath){
    OperationFeedback::ImportSummary summary;
    summary.isFolderImport = true;

    if (!root.IsOk()){
        summary.RecordRollback(currentFolderPath.ToStdWstring(), L"目标目录节点无效");
        return summary;
    }
    auto rootData = static_cast<MyTreeItemData*>(GetItemData(root));
    if (!rootData){
        summary.RecordRollback(currentFolderPath.ToStdWstring(), L"目标目录数据无效");
        return summary;
    }
    int maxDepth = 0;
    auto Paths = GetTextFilesAndDirs(currentFolderPath, maxDepth);
    if (Paths.empty()){
        return summary;
    }
    //用于储存当前节点层级的数组
    std::vector<int> folderIndex(maxDepth + 1, 0);
    folderIndex[0] = rootData->GetID();

    wxString normalizedFolderPath = currentFolderPath;
    wxChar sep = wxFileName::GetPathSeparator();
    while (normalizedFolderPath.length() > 3 && normalizedFolderPath.EndsWith(sep)){
        normalizedFolderPath.RemoveLast();
    }
    wxFileName rootNameOnly(normalizedFolderPath);
    wxString rootDirName = rootNameOnly.GetFullName();
    wxString redundantPrefix = rootDirName.IsEmpty() ? wxString() : (rootDirName + sep);
    wxString baseDirWithSep = currentFolderPath.EndsWith(sep) ? currentFolderPath : (currentFolderPath + sep);

    sqlite3* db = GetMyAppInstance()->db;
    if (!db){
        summary.RecordRollback(currentFolderPath.ToStdWstring(), L"数据库未就绪");
        return summary;
    }
    Freeze();
    bool commitOk = false;
    std::vector<int> createdIds;
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error in RecursiveImportFolder: %s", tx.LastErrorMessage().c_str());
            const wxString reason = tx.LastErrorMessage().empty()
                ? wxString(L"无法启动数据库事务")
                : (wxString(L"无法启动数据库事务：") + wxString::FromUTF8(tx.LastErrorMessage().c_str()));
            summary.RecordRollback(currentFolderPath.ToStdWstring(), reason.ToStdWstring());
        } else {
            bool shouldRollback = false;
            for (auto& currentPath : Paths){
                int parentIndex = currentPath.depth - 1;
                if (parentIndex < 0 || parentIndex >= static_cast<int>(folderIndex.size())){
                    shouldRollback = true;
                    summary.RecordRollback(currentPath.fullpath.ToStdWstring(), L"目录层级无效");
                    break;
                }
                auto parentID = folderIndex[parentIndex];
                auto parentItem = m_idToItem[parentID];
                if (currentPath.isDir){
                    auto order = GetChildrenCount(parentItem, false);
                    auto name = currentPath.name;

                    auto newItemID = AppendNewRecordToPaths(db, name, parentID, TreeIcon::ICON_DEFAULT_FOLDER, order, TreeIcon::ICON_DEFAULT_FOLDER, -1);
                    if (newItemID == -1){
                        shouldRollback = true;
                        _wxLogError(L"无法在数据库中创建新文件夹。");
                        summary.RecordRollback(currentPath.fullpath.ToStdWstring(), L"无法在数据库中创建新文件夹");
                        break;
                    }
                    auto folderData = new MyTreeItemData(newItemID, parentID, name, order, TreeIcon::ICON_DEFAULT_FOLDER, -1, true, false, false);
                    auto folderItem = AppendItem(parentItem, name, TreeIcon::ICON_DEFAULT_FOLDER, -1, folderData);
                    if (!folderItem.IsOk()){
                        _wxLogError(L"无法创建树节点。");
                        shouldRollback = true;
                        summary.RecordRollback(currentPath.fullpath.ToStdWstring(), L"无法创建树节点");
                        delete folderData;
                        break;
                    }

                    m_idToItem[newItemID] = folderItem;
                    m_idToData[newItemID] = folderData;
                    createdIds.push_back(static_cast<int>(newItemID));
                    folderIndex[currentPath.depth] = newItemID;
                    summary.RecordCreatedFolder();
                } else{
                    wxString pathAfterCorrection = currentPath.fullpath;
                    if (!redundantPrefix.IsEmpty() && pathAfterCorrection.StartsWith(redundantPrefix)){
                        // 如果 fullpath 是 "a/xxx.txt"，则移除 "a/"（兼容目录名含点号如 "v1.0"）
                        pathAfterCorrection.Remove(0, redundantPrefix.Length());
                    }

                    wxString fullFilePath = baseDirWithSep + pathAfterCorrection;
                    wxString noteErrorReason;

                    if (!ImportSingleNote(parentItem, fullFilePath, &createdIds, &noteErrorReason)){
                        shouldRollback = true;
                        summary.RecordRollback(
                            fullFilePath.ToStdWstring(),
                            noteErrorReason.IsEmpty() ? std::wstring(L"导入文件失败") : noteErrorReason.ToStdWstring());
                        break;
                    }
                    summary.RecordImportedNote();
                }
            }
            if (!shouldRollback && tx.Commit()){
                commitOk = true;
            } else if (!shouldRollback){
                _wxLogError("SQL commit error in RecursiveImportFolder: %s", tx.LastErrorMessage().c_str());
                const wxString reason = tx.LastErrorMessage().empty()
                    ? wxString(L"提交数据库事务失败")
                    : (wxString(L"提交数据库事务失败：") + wxString::FromUTF8(tx.LastErrorMessage().c_str()));
                summary.RecordRollback(currentFolderPath.ToStdWstring(), reason.ToStdWstring());
            }
        }
    }
    if (!commitOk){
        AdvanceSelectionGeneration();
        SetEvtHandlerEnabled(false);
        for (auto it = createdIds.rbegin(); it != createdIds.rend(); ++it){
            auto itemIt = m_idToItem.find(*it);
            if (itemIt != m_idToItem.end() && itemIt->second.IsOk()){
                Delete(itemIt->second);
            }
            m_idToItem.erase(*it);
            m_idToData.erase(*it);
        }
        SetEvtHandlerEnabled(true);
        if (!createdIds.empty()){
            std::unordered_set<int> deletedSet(createdIds.begin(), createdIds.end());
            m_navHistory.RemoveIf([&deletedSet](const NavHistoryKey& key) {
                return key.kind == NavHistoryKey::Kind::PathOrRoot && deletedSet.count(key.id) > 0;
            });
        }
        _wxLogMessage(L"导入文件夹中断，已回滚更改。");
    }
    Thaw();
    if (commitOk){
        Expand(root);
    }
    return summary;
}

wxTreeItemId MyTreeCtrl::CopyItemRecursivelyAndMoveData(const wxTreeItemId& itemToCopy, const wxTreeItemId& parentItem, std::unordered_map<int, wxTreeItemId>& mapToUpdate){
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(itemToCopy));
    if (!itemData) return wxTreeItemId();
    wxTreeItemId newItem = AppendItem(parentItem, itemData->GetName(), GetIconIndex(itemData->GetStateIcon()), -1, nullptr);
    if (!newItem.IsOk()) return wxTreeItemId();
    SetItemData(itemToCopy, nullptr); // 确认新节点创建成功后再解绑转移所有权，避免泄漏
    SetItemData(newItem, itemData);
    mapToUpdate[itemData->GetID()] = newItem;
    m_idToItem[itemData->GetID()] = newItem;//直接覆盖原map值
    if (ItemHasChildren(itemToCopy)){
        wxTreeItemIdValue cookie;
        wxTreeItemId child = GetFirstChild(itemToCopy, cookie);
        while (child.IsOk()){
            CopyItemRecursivelyAndMoveData(child, newItem, mapToUpdate);
            child = GetNextChild(itemToCopy, cookie);
        }
    }
    return newItem;
}

bool MyTreeCtrl::UpdateNodeOrderForParent(sqlite3* db, wxTreeItemId parentItem){
    wxTreeItemIdValue cookie;
    wxTreeItemId currentItem = GetFirstChild(parentItem, cookie);
    int order = 0;
    const char* sql = "UPDATE PATHS SET NODE_ORDER = ? WHERE ID = ?;";
    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        _wxLogError(L"SQL 预处理错误: %s, SQL: %s", wxString::FromUTF8(sqlite3_errmsg(db)), wxString::FromUTF8(sql));
        return false;
    }
    while (currentItem.IsOk()){
        MyTreeItemData* currentData = static_cast<MyTreeItemData*>(GetItemData(currentItem));
        if (currentData){
            // 1. 更新内存数据
            currentData->SetNodeOrder(order);
            // 2. 更新数据库
            if (stmt.bindInt(1, order) != SQLITE_OK || stmt.bindInt(2, currentData->GetID()) != SQLITE_OK || stmt.step() != SQLITE_DONE){
                _wxLogError(L"SQL 执行错误或绑定失败: %s, ID: %d", wxString::FromUTF8(sqlite3_errmsg(db)), currentData->GetID());
                return false;
            }
            stmt.reset();
        }
        order++;
        currentItem = GetNextSibling(currentItem);
    }
    return true;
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

bool MyTreeCtrl::LoadFolderCardList(sqlite3* db, const wxTreeItemId& folderItem, std::vector<CardData>& cardList){
    auto parentData = static_cast<MyTreeItemData*>(GetItemData(folderItem));
    if (!parentData || !parentData->IsFolder() || !db){
        return false;
    }

    struct FolderNoteRow{
        wxString contentPreview;
        wxString tags;
        wxString modifyTime;
    };
    std::unordered_map<int, FolderNoteRow> noteRows;

    const char* sql =
        "SELECT p.ID, "
        "       substr(n.CONTENT, 1, " MAX_PREVIEW_FETCH_LEN_STR "), "
        "       n.MODIFY_TIME, "
        "       (SELECT GROUP_CONCAT(t.TAG_NAME, ', ') "
        "          FROM PATHS_TAGS pt "
        "          JOIN TAGS t ON pt.TAG_ID = t.ID "
        "         WHERE pt.PATH_ID = p.ID) AS TAGS "
        "FROM PATHS p "
        "LEFT JOIN NOTES n ON n.ID = p.NOTE_ID "
        "WHERE p.PARENT_ID = ? AND p.NOTE_ID != -1;";
    SqliteStmt stmt(db, sql);
    if (!stmt.ok()){
        _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
        return false;
    }
    if (stmt.bindInt(1, parentData->GetID()) != SQLITE_OK){
        _wxLogError("SQL bind failed: %s", sqlite3_errmsg(db));
        return false;
    }

    int rc = SQLITE_OK;
    while ((rc = stmt.step()) == SQLITE_ROW){
        int pathID = sqlite3_column_int(stmt.get(), 0);
        const unsigned char* cCol = sqlite3_column_text(stmt.get(), 1);
        const char* timeCol = reinterpret_cast<const char*>(sqlite3_column_text(stmt.get(), 2));
        const unsigned char* tagsCol = sqlite3_column_text(stmt.get(), 3);

        FolderNoteRow row;
        row.contentPreview = CutStringForPreview(cCol ? wxString::FromUTF8(reinterpret_cast<const char*>(cCol)) : wxString());
        row.modifyTime = CovertToLocalTime(timeCol);
        row.tags = (tagsCol && tagsCol[0] != '\0') ? wxString::FromUTF8(reinterpret_cast<const char*>(tagsCol)) : wxString(L"无标签");
        noteRows.emplace(pathID, std::move(row));
    }
    if (rc != SQLITE_DONE){
        _wxLogError("SQL step failed: %s", sqlite3_errmsg(db));
        return false;
    }

    wxTreeItemIdValue cookie;
    for (auto&& it = GetFirstChild(folderItem, cookie); it.IsOk(); it = GetNextChild(folderItem, cookie)){
        auto childData = static_cast<MyTreeItemData*>(GetItemData(it));
        if (!childData) continue;
        CardData cardData;
        cardData.id = childData->GetID();
        cardData.treeItemId = it;
        cardData.name = childData->GetName();

        if (childData->IsFolder()){
            CardViewLayout::SubfolderPreviewBuilder previewBuilder(MAX_PREVIEW_LINES, MAX_PREVIEW_LEN);
            wxTreeItemIdValue childCookie;
            for (auto&& child = GetFirstChild(it, childCookie); child.IsOk(); child = GetNextChild(it, childCookie)){
                auto childChildData = static_cast<MyTreeItemData*>(GetItemData(child));
                if (!childChildData) continue;
                if (!previewBuilder.AddChild(childChildData->IsFolder(), WxStringToUtf8StdString(childChildData->GetName()))){
                    break;
                }
            }
            const std::string& previewUtf8 = previewBuilder.GetResult();
            cardData.type = 0;
            cardData.noteId = -1;
            cardData.info = wxEmptyString;
            cardData.date = wxEmptyString;
            cardData.contentPreview = wxString::FromUTF8(previewUtf8.data(), previewUtf8.size());
        } else{
            int noteID = childData->GetNoteID();
            cardData.type = 1;
            cardData.noteId = noteID;

            auto rowIt = noteRows.find(childData->GetID());
            if (rowIt != noteRows.end()){
                cardData.contentPreview = std::move(rowIt->second.contentPreview);
                cardData.info = L"标签：" + rowIt->second.tags;
                cardData.date = L"修改时间：" + rowIt->second.modifyTime;
            } else{
                cardData.info = L"标签：无标签";
                cardData.date = L"修改时间：";
            }
        }
        cardList.push_back(std::move(cardData));
    }
    return true;
}

void MyTreeCtrl::PostEventToCardViewPanel(const wxTreeItemId& currentItem){
    auto data = static_cast<MyTreeItemData*>(GetItemData(currentItem));
    if (!data || !data->IsFolder())return;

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
    if ((stateicon & 0x80) == 0)return stateicon;
    int index_icon = stateicon & 0xF;
    int index_color = (stateicon >> 4) & 0x7;
    if (index_icon >= 12 || index_color >= 8){
        return 0;
    }
    if (m_IconCache[index_icon][index_color])return m_IconCache[index_icon][index_color];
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

wxTreeItemId MyTreeCtrl::TreeSwapSiblings(wxTreeItemId& currentItem, int direction){
    wxTreeItemId targetItem;
    if (direction == -1){
        targetItem = GetPrevSibling(currentItem);
    } else if (direction == 1){
        targetItem = GetNextSibling(currentItem);
    } else{
        return wxTreeItemId();
    }

    if (!targetItem.IsOk()){
        return currentItem;
    }
    wxTreeItemId oldUp, oldDown;
    if (direction == -1){
        oldUp = targetItem;
        oldDown = currentItem;
    } else{
        oldUp = currentItem;
        oldDown = targetItem;
    }
    wxTreeItemId parentItem = GetItemParent(oldDown);
    auto oldUpData = static_cast<MyTreeItemData*>(GetItemData(oldUp));
    auto oldDownData = static_cast<MyTreeItemData*>(GetItemData(oldDown));
    if (!parentItem.IsOk() || !oldUpData || !oldDownData){
        return currentItem;
    }

    // 1. 先预计算交换后的 NODE_ORDER 并提交数据库事务，失败则回滚且不破坏 UI
    std::vector<std::pair<int, int>> newOrders;
    int orderIdx = 0;
    wxTreeItemIdValue cookie;
    for (wxTreeItemId ch = GetFirstChild(parentItem, cookie); ch.IsOk(); ch = GetNextChild(parentItem, cookie)){
        if (ch == oldUp){
            newOrders.emplace_back(oldDownData->GetID(), orderIdx++);
        } else if (ch == oldDown){
            newOrders.emplace_back(oldUpData->GetID(), orderIdx++);
        } else if (auto* d = static_cast<MyTreeItemData*>(GetItemData(ch))){
            newOrders.emplace_back(d->GetID(), orderIdx++);
        }
    }

    sqlite3* db = GetMyAppInstance()->db;
    if (!db) return currentItem;
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error: %s", tx.LastErrorMessage().c_str());
            return currentItem;
        }
        {
            const char* sql = "UPDATE PATHS SET NODE_ORDER = ? WHERE ID = ?;";
            SqliteStmt stmt(db, sql);
            if (!stmt.ok()){
                _wxLogError("SQL prepare error updating NODE_ORDER: %s", sqlite3_errmsg(db));
                return currentItem;
            }
            for (const auto& [id, ord] : newOrders){
                if (stmt.bindInt(1, ord) != SQLITE_OK ||
                    stmt.bindInt(2, id) != SQLITE_OK ||
                    stmt.step() != SQLITE_DONE){
                    _wxLogError("SQL error updating NODE_ORDER: %s", sqlite3_errmsg(db));
                    return currentItem;
                }
                stmt.reset();
            }
        }
        if (!tx.Commit()){
            _wxLogError("SQL commit error updating NODE_ORDER: %s", tx.LastErrorMessage().c_str());
            return currentItem;
        }
    }

    // 2. 数据库提交成功后，再使用 GetPrevSibling 锚点同步 UI 树，避免依赖 GetNodeOrder() 位置索引
    Freeze();
    wxTreeItemId prevSib = GetPrevSibling(oldUp);
    wxTreeItemId newUp = prevSib.IsOk()
        ? InsertItem(parentItem, prevSib, oldDownData->GetName(), GetIconIndex(oldDownData->GetStateIcon()), -1, nullptr)
        : PrependItem(parentItem, oldDownData->GetName(), GetIconIndex(oldDownData->GetStateIcon()), -1, nullptr);
    if (!newUp.IsOk()){
        Thaw();
        return currentItem;
    }
    SetItemData(oldDown, nullptr);
    SetItemData(newUp, oldDownData);
    std::unordered_map<int, wxTreeItemId> mapToUpdate;
    m_idToItem[oldDownData->GetID()] = newUp;
    auto child = GetFirstChild(oldDown, cookie);
    while (child.IsOk()){
        CopyItemRecursivelyAndMoveData(child, newUp, mapToUpdate);
        child = GetNextChild(oldDown, cookie);
    }
    if (oldDown == GetSelection()){
        AdvanceSelectionGeneration();
    }
    SetEvtHandlerEnabled(false);
    Delete(oldDown);
    SetEvtHandlerEnabled(true);

    int syncOrder = 0;
    for (wxTreeItemId ch = GetFirstChild(parentItem, cookie); ch.IsOk(); ch = GetNextChild(parentItem, cookie), ++syncOrder){
        if (auto* d = static_cast<MyTreeItemData*>(GetItemData(ch))){
            d->SetNodeOrder(syncOrder);
        }
    }
    Thaw();
    return newUp;
}

wxTreeItemId MyTreeCtrl::FindOrCreateWebCollectionNote(const wxTreeItemId& parentItem, wxString& targetText){
    if (!parentItem.IsOk())return wxTreeItemId();
    wxTreeItemIdValue cookie;
    wxTreeItemId child = GetFirstChild(parentItem, cookie);
    while (child.IsOk()){
        auto itemData = static_cast<MyTreeItemData*>(GetItemData(child));
        if (itemData && !itemData->IsFolder() && itemData->GetName() == targetText){
            return child;
        }
        child = GetNextChild(parentItem, cookie);
    }
    //没找到，新建节点
    sqlite3* db = GetMyAppInstance()->db;
    if (!db) return wxTreeItemId();
    auto parentData = static_cast<MyTreeItemData*>(GetItemData(parentItem));
    if (!parentData) return wxTreeItemId();
    int order = GetChildrenCount(parentItem, false);
    int parentID = parentData->GetID();

    long long newItemID = -1;
    long long noteID = -1;
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error in FindOrCreateWebCollectionNote: %s", tx.LastErrorMessage().c_str());
            return wxTreeItemId();
        }
        newItemID = AppendNewRecordToPaths(db, targetText, parentID, TreeIcon::ICON_NOTE, order, TreeIcon::ICON_NOTE, -1);
        if (newItemID == -1){
            _wxLogError(L"无法在数据库PATHS中创建新笔记。");
            return wxTreeItemId();
        }
        wxString noteString = wxEmptyString;
        noteID = AppendNewRecordToNotes(db, noteString, newItemID);
        if (noteID == -1){
            _wxLogError(L"无法在数据库NOTES中创建新笔记。");
            return wxTreeItemId();
        }
        // 更新PATHS表中的NOTE_ID字段
        {
            const char* sql = "UPDATE PATHS SET NOTE_ID = ? WHERE ID = ?;";
            SqliteStmt stmt(db, sql);
            if (!stmt.ok() || stmt.bindInt(1, static_cast<int>(noteID)) != SQLITE_OK ||
                stmt.bindInt(2, static_cast<int>(newItemID)) != SQLITE_OK || stmt.step() != SQLITE_DONE){
                _wxLogError("SQL error updating NOTE_ID: %s", sqlite3_errmsg(db));
                return wxTreeItemId();
            }
        }
        if (!NoteLinkDb::RefreshTargetPathIdsForTitleInTxn(db, WxStringToUtf8StdString(targetText))){
            _wxLogError("SQL error refreshing target links for web collection note: %s", sqlite3_errmsg(db));
            return wxTreeItemId();
        }
        if (!tx.Commit()){
            _wxLogError("SQL commit error in FindOrCreateWebCollectionNote: %s", tx.LastErrorMessage().c_str());
            return wxTreeItemId();
        }
    }

    // 数据库提交成功后，再创建树节点并更新内存映射
    auto noteData = new MyTreeItemData(newItemID, parentID, targetText, order, TreeIcon::ICON_NOTE, noteID, false, false, false);
    auto noteItem = AppendItem(parentItem, targetText, TreeIcon::ICON_NOTE, -1, noteData);
    if (!noteItem.IsOk()){
        _wxLogError(L"无法创建树节点。");
        delete noteData;
        return wxTreeItemId();
    }

    m_idToItem[newItemID] = noteItem;
    m_idToData[newItemID] = noteData;
    if (!IsExpanded(parentItem)){ Expand(parentItem); }
    return noteItem;
}

//flag:2，3是跨根，1是不跨根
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

wxTreeItemId MyTreeCtrl::TreeMoveItem(wxTreeItemId fromItem, wxTreeItemId toItem, int flag, bool selectMovedItem){
    if (m_idToItem.count(TrashRootID) && toItem == m_idToItem[TrashRootID]){
        EnsureTrashLoaded();
    }
    MyTreeItemData* tempData = static_cast<MyTreeItemData*>(GetItemData(fromItem));
    if (!tempData) return wxTreeItemId();
    int oldID = tempData->GetID();
    //处理笔记保存（独立事务，必须在开移动事务前完成；失败则中止移动）
    if (!SaveEditableNoteBeforeMutation(fromItem, L"保存笔记失败，已取消移动")) {
        return wxTreeItemId();
    }

    wxTreeItemId oldParent = GetItemParent(fromItem);
    if (!oldParent.IsOk()) return wxTreeItemId();

    //确定新的父节点和插入点
    wxTreeItemId newItem, newParentItem, insertBeforeItem;
    auto newParentItemData = static_cast<MyTreeItemData*>(GetItemData(toItem));
    if (!newParentItemData) return wxTreeItemId();
    if (newParentItemData->IsFolder()){
        newParentItem = toItem;
    } else{
        newParentItem = GetItemParent(toItem);
        newParentItemData = newParentItem.IsOk() ? static_cast<MyTreeItemData*>(GetItemData(newParentItem)) : nullptr;
        insertBeforeItem = toItem;
    }
    if (!newParentItem.IsOk() || !newParentItemData) return wxTreeItemId();
    int newParentID = newParentItemData->GetID();

    // 1. 先只读收集子树 ID 与移动后的父节点顺序，先执行数据库事务（失败直接回滚，绝不破坏 UI 或 wxExit）
    std::vector<int> subtreeIds;
    {
        std::vector<wxTreeItemId> stack{ fromItem };
        while (!stack.empty()){
            wxTreeItemId cur = stack.back();
            stack.pop_back();
            if (auto* d = static_cast<MyTreeItemData*>(GetItemData(cur))){
                subtreeIds.push_back(d->GetID());
            }
            wxTreeItemIdValue ck;
            for (wxTreeItemId ch = GetFirstChild(cur, ck); ch.IsOk(); ch = GetNextChild(cur, ck)){
                stack.push_back(ch);
            }
        }
    }

    std::vector<std::pair<int, int>> orderUpdates;
    auto collectOrders = [&](wxTreeItemId parent, bool isNewParent){
        int ord = 0;
        bool inserted = false;
        wxTreeItemIdValue ck;
        for (wxTreeItemId ch = GetFirstChild(parent, ck); ch.IsOk(); ch = GetNextChild(parent, ck)){
            if (ch == fromItem) continue;
            if (isNewParent && insertBeforeItem.IsOk() && ch == insertBeforeItem){
                orderUpdates.emplace_back(oldID, ord++);
                inserted = true;
            }
            if (auto* d = static_cast<MyTreeItemData*>(GetItemData(ch))){
                orderUpdates.emplace_back(d->GetID(), ord++);
            }
        }
        if (isNewParent && !inserted){
            orderUpdates.emplace_back(oldID, ord++);
        }
    };
    if (newParentItem == oldParent){
        collectOrders(newParentItem, true);
    } else{
        collectOrders(newParentItem, true);
        collectOrders(oldParent, false);
    }

    sqlite3* db = GetMyAppInstance()->db;
    if (!db) return wxTreeItemId();
    {
        SqliteTransactionGuard tx(db);
        if (!tx.IsActive()){
            _wxLogError("SQL begin error: %s", tx.LastErrorMessage().c_str());
            return wxTreeItemId();
        }

        // 1.1 更新受影响节点的 NODE_ORDER
        {
            const char* sql = "UPDATE PATHS SET NODE_ORDER = ? WHERE ID = ?;";
            SqliteStmt stmt(db, sql);
            if (!stmt.ok()){
                _wxLogError("SQL prepare error updating NODE_ORDER: %s", sqlite3_errmsg(db));
                return wxTreeItemId();
            }
            for (const auto& [id, ord] : orderUpdates){
                if (stmt.bindInt(1, ord) != SQLITE_OK ||
                    stmt.bindInt(2, id) != SQLITE_OK ||
                    stmt.step() != SQLITE_DONE){
                    _wxLogError("SQL error updating NODE_ORDER: %s", sqlite3_errmsg(db));
                    return wxTreeItemId();
                }
                stmt.reset();
            }
        }

        // 1.2 更新顶层节点的 PARENT_ID
        {
            const char* sql = "UPDATE PATHS SET PARENT_ID = ? WHERE ID = ?;";
            SqliteStmt stmt(db, sql);
            if (!stmt.ok() || stmt.bindInt(1, newParentID) != SQLITE_OK ||
                stmt.bindInt(2, oldID) != SQLITE_OK || stmt.step() != SQLITE_DONE){
                _wxLogError("SQL error updating PARENT_ID: %s", sqlite3_errmsg(db));
                return wxTreeItemId();
            }
        }

        // 1.3 更新 TRASHED 字段
        if (flag == 2 || flag == 3){
            int isTrashed_int = (flag == 2) ? 1 : 0;
            const char* sql = "UPDATE PATHS SET TRASHED = ? WHERE ID = ?;";
            SqliteStmt stmt(db, sql);
            if (!stmt.ok()){
                _wxLogError(L"SQL 预处理错误: %s", wxString::FromUTF8(sqlite3_errmsg(db)));
                return wxTreeItemId();
            }
            for (int subId : subtreeIds){
                if (stmt.bindInt(1, isTrashed_int) != SQLITE_OK ||
                    stmt.bindInt(2, subId) != SQLITE_OK ||
                    stmt.step() != SQLITE_DONE){
                    _wxLogError(L"SQL 执行 UPDATE TRASHED 失败: %s, ID: %d", wxString::FromUTF8(sqlite3_errmsg(db)), subId);
                    return wxTreeItemId();
                }
                stmt.reset();
            }
        }

        // 1.4 清除 URL 字段
        if (flag == 2 || flag == 4){
            const char* sql = "UPDATE NOTES SET URL = NULL WHERE PATH_ID = ?;";
            SqliteStmt stmt(db, sql);
            if (!stmt.ok()){
                _wxLogError(L"SQL 预处理错误: %s", wxString::FromUTF8(sqlite3_errmsg(db)));
                return wxTreeItemId();
            }
            for (int subId : subtreeIds){
                if (stmt.bindInt(1, subId) != SQLITE_OK || stmt.step() != SQLITE_DONE){
                    _wxLogError(L"SQL 执行 UPDATE URL 失败: %s, ID: %d", wxString::FromUTF8(sqlite3_errmsg(db)), subId);
                    return wxTreeItemId();
                }
                stmt.reset();
            }
        }

        if (!tx.Commit()){
            _wxLogError("SQL commit error in TreeMoveItem: %s", tx.LastErrorMessage().c_str());
            return wxTreeItemId();
        }
    }

    // 2. 数据库提交成功后，再同步 UI 树与内存映射（使用 GetPrevSibling 锚点并校验 newItem.IsOk()）
    Freeze();
    std::unordered_map<int, wxTreeItemId> mapToUpdate;
    if (insertBeforeItem.IsOk()){
        wxTreeItemId prevSib = GetPrevSibling(insertBeforeItem);
        newItem = prevSib.IsOk()
            ? InsertItem(newParentItem, prevSib, tempData->GetName(), GetIconIndex(tempData->GetStateIcon()), -1, nullptr)
            : PrependItem(newParentItem, tempData->GetName(), GetIconIndex(tempData->GetStateIcon()), -1, nullptr);
        if (newItem.IsOk()){
            SetItemData(fromItem, nullptr);
            SetItemData(newItem, tempData);
            mapToUpdate[oldID] = newItem;
            m_idToItem[oldID] = newItem;
            wxTreeItemIdValue cookie;
            auto child = GetFirstChild(fromItem, cookie);
            while (child.IsOk()){
                CopyItemRecursivelyAndMoveData(child, newItem, mapToUpdate);
                child = GetNextChild(fromItem, cookie);
            }
        }
    } else{
        newItem = CopyItemRecursivelyAndMoveData(fromItem, newParentItem, mapToUpdate);
    }

    if (!newItem.IsOk()){
        Thaw();
        return wxTreeItemId();
    }

    AdvanceSelectionGeneration();
    SetEvtHandlerEnabled(false);
    Delete(fromItem);
    SetEvtHandlerEnabled(true);

    tempData->SetParentID(newParentID);
    if (flag == 2 || flag == 3){
        bool newTrashed = (flag == 2);
        for (int subId : subtreeIds){
            auto dIt = m_idToData.find(subId);
            if (dIt != m_idToData.end() && dIt->second){
                dIt->second->SetTrashed(newTrashed);
                if (flag == 2 && m_mainFrame && dIt->second->GetNoteID() > 0){
                    m_mainFrame->CancelPendingAccessTime(dIt->second->GetNoteID());
                }
            }
        }
    }
    auto syncMemOrder = [&](wxTreeItemId parent){
        int ord = 0;
        wxTreeItemIdValue ck;
        for (wxTreeItemId ch = GetFirstChild(parent, ck); ch.IsOk(); ch = GetNextChild(parent, ck), ++ord){
            if (auto* d = static_cast<MyTreeItemData*>(GetItemData(ch))){
                d->SetNodeOrder(ord);
            }
        }
    };
    syncMemOrder(newParentItem);
    if (oldParent != newParentItem){
        syncMemOrder(oldParent);
    }

    Thaw();
    if (selectMovedItem){
        SelectItem(newItem);
    }
    return newItem;
}