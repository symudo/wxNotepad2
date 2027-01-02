#include "pch.h"

#include "App.h"
#include "CardMenuActionHelper.h"
#include "events.h"
#include "ExportPathHelper.h"
#include "WxStringHelper.h"
#include "mainFrame.h"
#include "MyCardViewPanel.h"
#include "MyTreeCtrl.h"
#include "NoteLinkDb.h"
#include "SVG_ICON.h"
#include "SqliteGuard.h"
#include "SqliteTransactionGuard.h"
#include "TreeDbHelper.h"
#include <algorithm>
#include <commctrl.h>
#include <memory>
#include <string>
#include <wx/weakref.h>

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
    if (oldName == name) return;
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
                std::vector<TreeDbHelper::NodeOrderItem> siblingOrders;
                int order = 0;
                wxTreeItemIdValue cookie;
                for (wxTreeItemId sib = GetFirstChild(parentItem, cookie); sib.IsOk(); sib = GetNextChild(parentItem, cookie)){
                    if (sib == item) continue;
                    auto* sibData = static_cast<MyTreeItemData*>(GetItemData(sib));
                    if (!sibData) continue;
                    siblingOrders.push_back(TreeDbHelper::NodeOrderItem{ sibData->GetID(), order });
                    updatedSiblingOrders.emplace_back(sibData, order);
                    order++;
                }
                std::string orderErr;
                if (!TreeDbHelper::UpdateNodeOrderForParent(db, siblingOrders, &orderErr)){
                    _wxLogError(L"SQL 更新兄弟节点顺序失败: %s", wxString::FromUTF8(orderErr.c_str()));
                    reorderOk = false;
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
