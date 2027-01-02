#include "pch.h"

#include "App.h"
#include "CardViewHelpers.h"
#include "events.h"
#include "Helper.h"
#include "mainFrame.h"
#include "MyCardViewPanel.h"
#include "MyTreeCtrl.h"
#include "SVG_ICON.h"
#include "SqliteTransactionGuard.h"
#include "TreeSearchHelper.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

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

    std::unordered_map<int, TreeSearchHelper::ActiveNoteInfo> activeNotes;
    activeNotes.reserve(m_idToData.size());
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
        activeNotes.emplace(pathId, TreeSearchHelper::ActiveNoteInfo{
            pathId,
            data->GetNoteID(),
            WxStringToUtf8StdString(data->GetName())
        });
    }

    auto formatPreview = [](std::string_view contentUtf8) -> std::string {
        if (contentUtf8.empty()) {
            return {};
        }
        wxString contentStr = wxString::FromUTF8(contentUtf8.data(), contentUtf8.size());
        wxString preview = CutStringForPreview(contentStr);
        return WxStringToUtf8StdString(preview);
    };

    auto lowerTitle = [](std::string_view titleUtf8) -> std::string {
        if (titleUtf8.empty()) {
            return {};
        }
        wxString titleStr = wxString::FromUTF8(titleUtf8.data(), titleUtf8.size());
        return WxStringToUtf8StdString(titleStr.Lower());
    };

    TreeSearchHelper::SearchDiagnostics diag;
    const auto merged = TreeSearchHelper::RunGlobalSearchQuery(
        db,
        WxStringToUtf8StdString(findText),
        activeNotes,
        formatPreview,
        &diag,
        lowerTitle);

    if (!diag.ftsError.empty()) {
        _wxLogError("FTS search failed: %s", diag.ftsError.c_str());
    }
    if (!diag.titlePreviewError.empty()) {
        _wxLogError("Title preview search failed: %s", diag.titlePreviewError.c_str());
    }

    auto formatUtcToLocal = [](const char* timeText) -> wxString {
        if (!timeText) return wxEmptyString;
        wxDateTime dt;
        if (dt.ParseDateTime(wxString::FromUTF8(timeText))) {
            dt.MakeFromTimezone(wxDateTime::UTC);
            return dt.Format("%Y-%m-%d %H:%M:%S");
        }
        return wxEmptyString;
    };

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
}

void MyTreeCtrl::OnHideSearch(wxCommandEvent& event){
    CloseGlobalSearch();
    event.Skip();
}

void MyTreeCtrl::ApplyNoteTagChanges(const wxString& newTagsText, const std::vector<int>& deletedTagIds){
    wxTreeItemId itemId = GetSelection();
    if (!itemId.IsOk()){
        return;
    }
    auto* itemData = static_cast<MyTreeItemData*>(GetItemData(itemId));
    if (!itemData || itemData->IsFolder()){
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
}

int MyTreeCtrl::CheckTagExits(wxString& name){
    for (const auto& [id, tagName] : m_TagsList){
        if (tagName == name){
            return id;
        }
    }
    return -1;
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
    AdvanceSelectionGeneration();
    Delete(item);
}
