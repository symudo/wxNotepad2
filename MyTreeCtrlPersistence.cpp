#include "pch.h"

#include "App.h"
#include "CardViewLayout.h"
#include "HelperCore.h"
#include "WxStringHelper.h"
#include "mainFrame.h"
#include "MyCardViewPanel.h"
#include "MyTreeCtrl.h"
#include "NoteLinkDb.h"
#include "NoteReadHelper.h"
#include "SVG_ICON.h"
#include "SqliteGuard.h"
#include "SqliteTransactionGuard.h"
#include "TreeDbHelper.h"
#include <string>
#include <unordered_map>
#include <vector>

long long MyTreeCtrl::AppendNewRecordToPaths(sqlite3* db, const wxString& name, int parentID, int type, int order, int stateIcon, int noteID, int trashed){
    std::string errMsg;
    const long long newId = TreeDbHelper::AppendNewRecordToPaths(
        db,
        WxStringToUtf8StdString(name),
        parentID,
        type,
        order,
        stateIcon,
        noteID,
        trashed,
        &errMsg);
    if (newId == -1){
        _wxLogError("SQL error inserting PATHS record: %s", errMsg.c_str());
    }
    return newId;
}

long long MyTreeCtrl::AppendNewRecordToNotes(sqlite3* db, const wxString& content, int pathId, const wxString& url){
    std::string errMsg;
    const long long newId = TreeDbHelper::AppendNewRecordToNotes(
        db,
        WxStringToUtf8StdString(content),
        pathId,
        WxStringToUtf8StdString(url),
        &errMsg);
    if (newId == -1){
        _wxLogError("SQL error inserting NOTES record: %s", errMsg.c_str());
    }
    return newId;
}

void MyTreeCtrl::UpdateStateIcon(sqlite3* db, wxTreeItemId item){
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (!itemData) return;
    TreeDbHelper::UpdateStateIcon(db, itemData->GetID(), itemData->GetStateIcon());
}

bool MyTreeCtrl::AddTagForNote(wxTreeItemId item, int tagID){
    // 获取源节点的ID
    if (!item.IsOk() || tagID <= 0) return false;
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (!itemData) return false;
    int pathID = itemData->GetID();

    sqlite3* db = GetMyAppInstance()->db;
    if (!db) return false;
    std::string errMsg;
    const bool ok = TreeDbHelper::AddTagForNote(db, pathID, tagID, &errMsg);
    if (!ok){
        _wxLogError("SQL error executing AddTagForNote: %s", errMsg.c_str());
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
    std::string errMsg;
    const bool ok = TreeDbHelper::RemoveTagForNote(db, pathID, tagID, &errMsg);
    if (!ok){
        _wxLogError("SQL error executing RemoveTagForNote: %s", errMsg.c_str());
    }
    return ok;
}

int MyTreeCtrl::AddNewTag(sqlite3* db, const wxString& name){
    std::string errMsg;
    const int tagId = TreeDbHelper::AddNewTag(db, WxStringToUtf8StdString(name), &errMsg);
    if (tagId <= 0){
        _wxLogError("SQL error inserting new record: %s", errMsg.c_str());
    }
    return tagId;
}

wxString MyTreeCtrl::GetNoteTags(sqlite3* db, int pathID){
    std::string errMsg;
    const std::string tagsUtf8 = TreeDbHelper::GetNoteTags(db, pathID, &errMsg);
    if (!errMsg.empty()){
        _wxLogError("SQL query failed in GetNoteTags: %s", errMsg.c_str());
        return L"无标签";
    }
    return wxString::FromUTF8(tagsUtf8.data(), tagsUtf8.size());
}

std::vector<std::string> MyTreeCtrl::GetNoteTagNames(sqlite3* db, int pathID){
    std::string errMsg;
    auto tags = TreeDbHelper::GetNoteTagNames(db, pathID, &errMsg);
    if (!errMsg.empty()){
        _wxLogError("SQL query failed in GetNoteTagNames: %s", errMsg.c_str());
    }
    return tags;
}

std::unordered_set<int> MyTreeCtrl::GetNoteTagList(sqlite3* db, int pathID){
    return TreeDbHelper::GetNoteTagList(db, pathID);
}

std::vector<int> MyTreeCtrl::GetRecentNotes(sqlite3* db, int type, int maxCount){
    if (type == 2 && m_mainFrame){
        m_mainFrame->FlushPendingAccessTime();
    }
    std::string errMsg;
    auto pathIDs = TreeDbHelper::GetRecentNotes(db, type, maxCount, &errMsg);
    if (!errMsg.empty()){
        _wxLogError("SQL query failed in GetRecentNotes: %s", errMsg.c_str());
    }
    return pathIDs;
}

wxString MyTreeCtrl::GetNoteTimestamp(sqlite3* db, int noteID, int type){
    std::string errMsg;
    const std::string tsUtc = TreeDbHelper::GetNoteTimestampUtc(db, noteID, type, &errMsg);
    if (!errMsg.empty()){
        _wxLogError("SQL query failed in GetNoteTimestamp: %s", errMsg.c_str());
        return wxEmptyString;
    }
    if (tsUtc.empty()){
        return wxEmptyString;
    }
    wxString timeStr = wxString::FromUTF8(tsUtc.data(), tsUtc.size());
    wxDateTime dt;
    if (dt.ParseDateTime(timeStr)){
        dt.MakeFromTimezone(wxDateTime::UTC);
        return dt.Format("%Y-%m-%d %H:%M:%S");
    }
    return wxEmptyString;
}

bool MyTreeCtrl::RemoveTagFromTags(sqlite3* db, int tagID){
    std::string errMsg;
    const bool ok = TreeDbHelper::RemoveTagFromTags(db, tagID, &errMsg);
    if (!ok){
        _wxLogError("SQL error deleting tag: %s", errMsg.c_str());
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

    std::string errMsg;
    auto res = TreeDbHelper::GetNoteContent(db, itemData->GetNoteID(), &errMsg);
    if (!res.found){
        _wxLogError("No note content found or query failed: %s", errMsg.c_str());
        return content;
    }
    content = wxString::FromUTF8(res.contentUtf8.data(), res.contentUtf8.size());
    styleData = std::move(res.styleData);
    return content;
}

wxString MyTreeCtrl::GetWebNoteUrl(sqlite3* db, const wxTreeItemId& item){
    wxString url = wxEmptyString;
    auto itemData = static_cast<MyTreeItemData*>(GetItemData(item));
    if (itemData == nullptr || itemData->GetNoteID() == -1){
        return url;
    }

    bool found = false;
    std::string errMsg;
    const std::string urlUtf8 = TreeDbHelper::GetWebNoteUrl(db, itemData->GetNoteID(), &found, &errMsg);
    if (!found){
        _wxLogError("No note url found or query failed: %s", errMsg.c_str());
        return url;
    }
    return wxString::FromUTF8(urlUtf8.data(), urlUtf8.size());
}

bool MyTreeCtrl::UpdateNodeOrderForParent(sqlite3* db, wxTreeItemId parentItem){
    std::vector<TreeDbHelper::NodeOrderItem> orders;
    wxTreeItemIdValue cookie;
    wxTreeItemId currentItem = GetFirstChild(parentItem, cookie);
    int order = 0;
    while (currentItem.IsOk()){
        MyTreeItemData* currentData = static_cast<MyTreeItemData*>(GetItemData(currentItem));
        if (currentData){
            // 1. 更新内存数据
            currentData->SetNodeOrder(order);
            orders.push_back(TreeDbHelper::NodeOrderItem{ currentData->GetID(), order });
        }
        order++;
        currentItem = GetNextSibling(currentItem);
    }

    // 2. 更新数据库
    std::string errMsg;
    if (!TreeDbHelper::UpdateNodeOrderForParent(db, orders, &errMsg)){
        _wxLogError(L"SQL 更新节点顺序失败: %s", wxString::FromUTF8(errMsg.c_str()));
        return false;
    }
    return true;
}

bool MyTreeCtrl::LoadFolderCardList(sqlite3* db, const wxTreeItemId& folderItem, std::vector<CardData>& cardList){
    auto parentData = static_cast<MyTreeItemData*>(GetItemData(folderItem));
    if (!parentData || !parentData->IsFolder() || !db){
        return false;
    }

    std::unordered_map<int, TreeDbHelper::FolderNoteCardRow> rawRows;
    std::string errMsg;
    if (!TreeDbHelper::LoadFolderNoteCards(db, parentData->GetID(), rawRows, &errMsg)){
        _wxLogError("SQL query failed in LoadFolderCardList: %s", errMsg.c_str());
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

            auto rowIt = rawRows.find(childData->GetID());
            if (rowIt != rawRows.end()){
                const auto& row = rowIt->second;
                wxString rawContent = row.contentUtf8.empty()
                    ? wxString()
                    : wxString::FromUTF8(row.contentUtf8.data(), row.contentUtf8.size());
                wxString tagsStr = row.tagsUtf8.empty()
                    ? wxString(L"无标签")
                    : wxString::FromUTF8(row.tagsUtf8.data(), row.tagsUtf8.size());
                wxString modifyTime = row.modifyTimeUtc.empty()
                    ? wxString()
                    : CovertToLocalTime(row.modifyTimeUtc.c_str());

                cardData.contentPreview = CutStringForPreview(rawContent);
                cardData.info = L"标签：" + tagsStr;
                cardData.date = L"修改时间：" + modifyTime;
            } else{
                cardData.info = L"标签：无标签";
                cardData.date = L"修改时间：";
            }
        }
        cardList.push_back(std::move(cardData));
    }
    return true;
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
    int order = static_cast<int>(GetChildrenCount(parentItem, false));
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
        noteID = AppendNewRecordToNotes(db, content, static_cast<int>(newItemID), url);
        if (noteID == -1){
            _wxLogError(L"无法在数据库NOTES中创建新笔记。");
            return false;
        }
        {
            std::string errMsg;
            if (!TreeDbHelper::UpdatePathNoteId(db, static_cast<int>(newItemID), static_cast<int>(noteID), &errMsg)){
                _wxLogError("SQL error updating NOTE_ID: %s", errMsg.c_str());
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
    auto noteData = new MyTreeItemData(static_cast<int>(newItemID), parentID, newNoteName, order, TreeIcon::ICON_NOTE, static_cast<int>(noteID), false, false, false);
    auto noteItem = AppendItem(parentItem, newNoteName, TreeIcon::ICON_NOTE, -1, noteData);
    if (!noteItem.IsOk()){
        _wxLogError(L"无法创建树节点。");
        delete noteData;
        return false;
    }

    m_idToItem[static_cast<int>(newItemID)] = noteItem;
    m_idToData[static_cast<int>(newItemID)] = noteData;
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

wxTreeItemId MyTreeCtrl::FindOrCreateWebCollectionNote(const wxTreeItemId& parentItem, const wxString& targetText){
    if (!parentItem.IsOk()) return wxTreeItemId();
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
    int order = static_cast<int>(GetChildrenCount(parentItem, false));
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
        noteID = AppendNewRecordToNotes(db, noteString, static_cast<int>(newItemID));
        if (noteID == -1){
            _wxLogError(L"无法在数据库NOTES中创建新笔记。");
            return wxTreeItemId();
        }
        // 更新PATHS表中的NOTE_ID字段
        {
            std::string errMsg;
            if (!TreeDbHelper::UpdatePathNoteId(db, static_cast<int>(newItemID), static_cast<int>(noteID), &errMsg)){
                _wxLogError("SQL error updating NOTE_ID: %s", errMsg.c_str());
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
    auto noteData = new MyTreeItemData(static_cast<int>(newItemID), parentID, targetText, order, TreeIcon::ICON_NOTE, static_cast<int>(noteID), false, false, false);
    auto noteItem = AppendItem(parentItem, targetText, TreeIcon::ICON_NOTE, -1, noteData);
    if (!noteItem.IsOk()){
        _wxLogError(L"无法创建树节点。");
        delete noteData;
        return wxTreeItemId();
    }

    m_idToItem[static_cast<int>(newItemID)] = noteItem;
    m_idToData[static_cast<int>(newItemID)] = noteData;
    if (!IsExpanded(parentItem)){ Expand(parentItem); }
    return noteItem;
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
        order = static_cast<int>(GetChildrenCount(parentItem, false));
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
            std::string errMsg;
            if (!TreeDbHelper::UpdatePathNoteId(db, static_cast<int>(newItemID), static_cast<int>(noteID), &errMsg)){
                _wxLogError("SQL error updating NOTE_ID: %s", errMsg.c_str());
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
            std::vector<TreeDbHelper::NodeOrderItem> siblingOrders;
            int i = order + 1;
            for (auto it = GetNextSibling(clickedItem); it.IsOk(); it = GetNextSibling(it)){
                auto itData = static_cast<MyTreeItemData*>(GetItemData(it));
                if (!itData) continue;
                siblingOrders.push_back(TreeDbHelper::NodeOrderItem{ itData->GetID(), i });
                i++;
            }
            std::string orderErr;
            if (!TreeDbHelper::UpdateNodeOrderForParent(db, siblingOrders, &orderErr)){
                _wxLogError("SQL error updating NODE_ORDER: %s", orderErr.c_str());
                return wxTreeItemId();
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
