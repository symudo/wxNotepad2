#include "pch.h"

#include "App.h"
#include "mainFrame.h"
#include "MyTreeCtrl.h"
#include "SqliteGuard.h"
#include "SqliteTransactionGuard.h"
#include "TreeDbHelper.h"
#include <string>
#include <unordered_map>
#include <vector>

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

bool MyTreeCtrl::IsTreeItemDescendant(wxTreeItemId parent, wxTreeItemId child){
    if (!parent.IsOk() || !child.IsOk()) return false;
    //判断child是否是parent的子节点
    for (auto currentItem = GetItemParent(child); currentItem.IsOk() && currentItem != m_hiddenRoot; currentItem = GetItemParent(currentItem)){
        if (currentItem == parent){
            return true;
        }
    }
    return false;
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

wxTreeItemId MyTreeCtrl::TreeSwapSiblings(const wxTreeItemId& currentItem, int direction){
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
    std::vector<TreeDbHelper::NodeOrderItem> newOrders;
    int orderIdx = 0;
    wxTreeItemIdValue cookie;
    for (wxTreeItemId ch = GetFirstChild(parentItem, cookie); ch.IsOk(); ch = GetNextChild(parentItem, cookie)){
        if (ch == oldUp){
            newOrders.push_back(TreeDbHelper::NodeOrderItem{ oldDownData->GetID(), orderIdx++ });
        } else if (ch == oldDown){
            newOrders.push_back(TreeDbHelper::NodeOrderItem{ oldUpData->GetID(), orderIdx++ });
        } else if (auto* d = static_cast<MyTreeItemData*>(GetItemData(ch))){
            newOrders.push_back(TreeDbHelper::NodeOrderItem{ d->GetID(), orderIdx++ });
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
            std::string orderErr;
            if (!TreeDbHelper::UpdateNodeOrderForParent(db, newOrders, &orderErr)){
                _wxLogError("SQL error updating NODE_ORDER: %s", orderErr.c_str());
                return currentItem;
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

//flag:2，3是跨根，1是不跨根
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

    std::vector<TreeDbHelper::NodeOrderItem> orderUpdates;
    auto collectOrders = [&](wxTreeItemId parent, bool isNewParent){
        int ord = 0;
        bool inserted = false;
        wxTreeItemIdValue ck;
        for (wxTreeItemId ch = GetFirstChild(parent, ck); ch.IsOk(); ch = GetNextChild(parent, ck)){
            if (ch == fromItem) continue;
            if (isNewParent && insertBeforeItem.IsOk() && ch == insertBeforeItem){
                orderUpdates.push_back(TreeDbHelper::NodeOrderItem{ oldID, ord++ });
                inserted = true;
            }
            if (auto* d = static_cast<MyTreeItemData*>(GetItemData(ch))){
                orderUpdates.push_back(TreeDbHelper::NodeOrderItem{ d->GetID(), ord++ });
            }
        }
        if (isNewParent && !inserted){
            orderUpdates.push_back(TreeDbHelper::NodeOrderItem{ oldID, ord++ });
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
            std::string orderErr;
            if (!TreeDbHelper::UpdateNodeOrderForParent(db, orderUpdates, &orderErr)){
                _wxLogError("SQL error updating NODE_ORDER: %s", orderErr.c_str());
                return wxTreeItemId();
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
