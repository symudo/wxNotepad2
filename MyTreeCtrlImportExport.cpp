#include "pch.h"

#include "App.h"
#include "Dialogs.h"
#include "ExportSerializer.h"
#include "ExportPathHelper.h"
#include "WxStringHelper.h"
#include "mainFrame.h"
#include "MyTreeCtrl.h"
#include "NoteExportHelper.h"
#include "NoteLinkDb.h"
#include "SVG_ICON.h"
#include "SqliteGuard.h"
#include "SqliteTransactionGuard.h"
#include "StyleCodec.h"
#include "TreeDbHelper.h"
#include <string>
#include <unordered_set>
#include <vector>
#include <wx/filefn.h>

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
    auto removePartialFile = [&fullFilePath](){
        if (wxFileName::FileExists(fullFilePath) && !wxRemoveFile(fullFilePath)){
            _wxLogError("无法清理未写完的导出文件：%s", fullFilePath);
        }
    };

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
            removePartialFile();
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
        removePartialFile();
        summary.RecordFailure(fullFilePath.ToStdWstring(), L"写入文件内容失败");
        return;
    }
    summary.RecordExportedNote();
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
static wxString ReadFileContentWithEncoding(const wxString& filePath, bool& outOk){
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

    int order = static_cast<int>(GetChildrenCount(root, false));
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
    auto noteID = AppendNewRecordToNotes(db, noteString, static_cast<int>(newItemID));
    if (noteID == -1){
        _wxLogError(L"无法在数据库NOTES中创建新笔记。");
        setError(L"无法在数据库 NOTES 中创建新笔记");
        return false;
    }
    // 更新PATHS表中的NOTE_ID字段
    {
        std::string errMsg;
        if (!TreeDbHelper::UpdatePathNoteId(db, static_cast<int>(newItemID), static_cast<int>(noteID), &errMsg)){
            _wxLogError("SQL error updating NOTE_ID: %s", errMsg.c_str());
            setError(wxString(L"更新笔记关联记录失败：") + wxString::FromUTF8(errMsg.c_str()));
            return false;
        }
    }
    if (!noteString.IsEmpty()){
        if (!NoteLinkDb::SyncOutgoingLinksInTxn(db, static_cast<int>(newItemID), WxStringToUtf8StdString(noteString))){
            _wxLogError("SQL error syncing links for imported note: %s", sqlite3_errmsg(db));
            setError(wxString(L"同步笔记双链索引失败：") + wxString::FromUTF8(sqlite3_errmsg(db)));
            return false;
        }
    }
    if (!NoteLinkDb::RefreshTargetPathIdsForTitleInTxn(db, WxStringToUtf8StdString(name))){
        _wxLogError("SQL error refreshing target links for imported note: %s", sqlite3_errmsg(db));
        setError(wxString(L"刷新入链目标索引失败：") + wxString::FromUTF8(sqlite3_errmsg(db)));
        return false;
    }

    auto noteData = new MyTreeItemData(static_cast<int>(newItemID), parentID, name, order, TreeIcon::ICON_NOTE, static_cast<int>(noteID), false, false, false);
    auto noteItem = AppendItem(root, name, TreeIcon::ICON_NOTE, -1, noteData);
    if (!noteItem.IsOk()){
        _wxLogError(L"无法创建树节点。");
        setError(L"无法创建树节点");
        delete noteData;
        return false;
    }
    m_idToItem[static_cast<int>(newItemID)] = noteItem;
    m_idToData[static_cast<int>(newItemID)] = noteData;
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
                    int order = static_cast<int>(GetChildrenCount(parentItem, false));
                    auto name = currentPath.name;

                    auto newItemID = AppendNewRecordToPaths(db, name, parentID, TreeIcon::ICON_DEFAULT_FOLDER, order, TreeIcon::ICON_DEFAULT_FOLDER, -1);
                    if (newItemID == -1){
                        shouldRollback = true;
                        _wxLogError(L"无法在数据库中创建新文件夹。");
                        summary.RecordRollback(currentPath.fullpath.ToStdWstring(), L"无法在数据库中创建新文件夹");
                        break;
                    }
                    auto folderData = new MyTreeItemData(static_cast<int>(newItemID), parentID, name, order, TreeIcon::ICON_DEFAULT_FOLDER, -1, true, false, false);
                    auto folderItem = AppendItem(parentItem, name, TreeIcon::ICON_DEFAULT_FOLDER, -1, folderData);
                    if (!folderItem.IsOk()){
                        _wxLogError(L"无法创建树节点。");
                        shouldRollback = true;
                        summary.RecordRollback(currentPath.fullpath.ToStdWstring(), L"无法创建树节点");
                        delete folderData;
                        break;
                    }

                    m_idToItem[static_cast<int>(newItemID)] = folderItem;
                    m_idToData[static_cast<int>(newItemID)] = folderData;
                    createdIds.push_back(static_cast<int>(newItemID));
                    folderIndex[currentPath.depth] = static_cast<int>(newItemID);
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

void MyTreeCtrl::OnImportNote(wxCommandEvent&){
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

    if (openFileDialog.ShowModal() == wxID_CANCEL) return;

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

void MyTreeCtrl::OnExportItem(wxCommandEvent&){
    auto item = GetMenuActionTarget();
    if (!item.IsOk()) return;
    auto type = GetTreeItemType(item);
    if (type != FolderItemID && type != FolderRootID && type != WebCollectionItemID && type != WebCollectionRootID) return;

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

void MyTreeCtrl::OnImportFolder(wxCommandEvent&){
    auto clickedItem = GetMenuActionTarget();
    int itemType = GetTreeItemType(clickedItem);
    MyTreeItemData* clickedItemData = nullptr;
    if (itemType != FolderRootID && itemType != FolderItemID){
        clickedItem = m_idToItem[FolderRootID];
    }
    clickedItemData = static_cast<MyTreeItemData*>(GetItemData(clickedItem));
    if (!clickedItemData->IsFolder()){
        clickedItem = GetItemParent(clickedItem);
    }
    wxDirDialog dirDialog(
        this,
        L"导入文件夹",
        wxEmptyString,
        wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST
    );
    if (dirDialog.ShowModal() == wxID_CANCEL) return;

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
