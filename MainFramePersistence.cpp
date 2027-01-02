#include "pch.h"
#include "mainFrame.h"
#include "App.h"
#include "BacklinksPanel.h"
#include "CardMenuActionHelper.h"
#include "Dialogs.h"
#include "FindReplaceBar.h"
#include "ExportPathHelper.h"
#include "Win32ClipboardHelper.h"
#include "WxStringHelper.h"
#include "MyTreeCtrl.h"
#include "NoteLinkDb.h"
#include "NoteLinkHelper.h"
#include "QuickSwitchMatcher.h"
#include "SqliteGuard.h"
#include "SqliteTransactionGuard.h"
#include "StyleCodec.h"
#include "events.h"

bool MainFrame::SaveNoteContent(int noteID, bool forceRevision) {
    if (!m_scintilla || noteID == -1) {
        return false;
    }
    const bool contentModified = m_scintilla->GetModify();
    const bool styleModified = m_scintilla->m_styleModified;

    // 若内容和样式均未改动，直接返回，避免无谓的磁盘写事务
    if (!contentModified && !styleModified) {
        if (noteID == m_currentNoteID) {
            m_autoSaveTimer.Stop();
        }
        return true;
    }

    sqlite3* db = GetMyAppInstance()->db;
    bool success = false;

    std::vector<uint32_t> styleData;
    m_scintilla->GetStyleData(styleData);
    const std::vector<unsigned char> styleBuffer = EncodeStyleBlob(styleData);

    auto bindStyleBlob = [&styleBuffer](sqlite3_stmt* targetStmt, int paramIndex) {
        if (styleBuffer.empty()) {
            sqlite3_bind_null(targetStmt, paramIndex);
            return;
        }
        sqlite3_bind_blob(targetStmt, paramIndex, styleBuffer.data(), static_cast<int>(styleBuffer.size()), SQLITE_TRANSIENT);
    };

    SqliteTransactionGuard tx(db);
    if (!tx.IsActive()) {
        _wxLogError("SQL begin transaction failed: %s", tx.LastErrorMessage().c_str());
        return false;
    }

    // 检查内容是否被修改
    if (contentModified) {
        wxString currentContent = m_scintilla->GetValue();
        wxScopedCharBuffer utf8Buf = currentContent.ToUTF8();
        const std::string newContentUtf8(
            utf8Buf.data() ? utf8Buf.data() : "",
            utf8Buf.data() ? utf8Buf.length() : 0);

        // 在覆盖 NOTES 前按节流策略（或切换/退出强制）记录历史快照
        bool revOk = true;
        NoteRevision::MaybeCaptureRevisionInTx(
            db,
            noteID,
            newContentUtf8,
            styleBuffer,
            forceRevision,
            m_revisionConfig,
            {},
            &revOk);
        if (!revOk) {
            _wxLogError("SQL capture revision failed: %s", sqlite3_errmsg(db));
            return false;
        }

        // 内容有改动，更新CONTENT、MODIFY_TIME和ACCESS_TIME
        const char* sql_update = "UPDATE NOTES SET CONTENT = ?, STYLEDATA = ?, MODIFY_TIME = CURRENT_TIMESTAMP, ACCESS_TIME = CURRENT_TIMESTAMP WHERE ID = ?;";
        SqliteStmt stmt(db, sql_update);
        if (!stmt.ok()) {
            _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
            return false;
        }

        sqlite3_bind_text(stmt.get(), 1, newContentUtf8.data(), static_cast<int>(newContentUtf8.size()), SQLITE_TRANSIENT);
        bindStyleBlob(stmt.get(), 2);
        stmt.bindInt(3, noteID);

        success = stmt.step() == SQLITE_DONE;
        if (!success) {
            _wxLogError(L"无法更新笔记内容: %s", wxString::FromUTF8(sqlite3_errmsg(db)));
        }

        if (success) {
            int sourcePathId = NoteLinkDb::LookupPathIdForNoteId(db, noteID);
            if (sourcePathId > 0) {
                if (!NoteLinkDb::SyncOutgoingLinksInTxn(db, sourcePathId, newContentUtf8)) {
                    _wxLogError(L"无法同步笔记链接关系: %s", wxString::FromUTF8(sqlite3_errmsg(db)));
                    success = false;
                }
            }
        }
    } else if (styleModified) {
        const char* sql_update = "UPDATE NOTES SET STYLEDATA = ?, MODIFY_TIME = CURRENT_TIMESTAMP, ACCESS_TIME = CURRENT_TIMESTAMP WHERE ID = ?;";
        SqliteStmt stmt(db, sql_update);
        if (!stmt.ok()) {
            _wxLogError("SQL prepare failed: %s", sqlite3_errmsg(db));
            return false;
        }

        bindStyleBlob(stmt.get(), 1);
        stmt.bindInt(2, noteID);

        success = stmt.step() == SQLITE_DONE;
        if (!success) {
            _wxLogError(L"无法更新样式内容: %s", wxString::FromUTF8(sqlite3_errmsg(db)));
        }
    }

    if (!success) {
        return false;
    }

    if (!tx.Commit()) {
        _wxLogError("SQL commit failed: %s", tx.LastErrorMessage().c_str());
        return false;
    }

    if (noteID == m_currentNoteID) {
        m_autoSaveTimer.Stop();
    }
    CancelPendingAccessTime(noteID);
    if (contentModified || styleModified) {
        m_scintilla->SetSavePoint();
        m_scintilla->m_styleModified = false;
        if (m_tree) {
            wxTreeItemId selItem = m_tree->GetSelection();
            if (selItem.IsOk()) {
                auto selData = static_cast<MyTreeItemData*>(m_tree->GetItemData(selItem));
                if (selData && selData->GetNoteID() == noteID) {
                    wxString name = m_tree->GetItemText(selItem);
                    if (name.EndsWith("*")) {
                        name.RemoveLast(1);
                        m_tree->SetItemText(selItem, name);
                    }
                }
            }
        }
        if (contentModified) {
            RefreshBacklinks();
        }
    }
    return true;
}

void MainFrame::ScheduleAutoSave() {
    if (m_autoSaveDelayMs <= 0 || m_currentNoteID == -1 || !m_scintilla || m_scintilla->GetReadOnly()) {
        return;
    }
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage) {
        return;
    }
    int effectiveDelay = m_autoSaveDelayMs;
    // 大文档（>= 256 KB）自适应放宽防抖延迟，减少编辑中途频繁全量写盘
    if (m_scintilla->GetTextLength() >= 256 * 1024 && effectiveDelay < 3000) {
        effectiveDelay = 3000;
    }
    m_autoSaveTimer.Start(effectiveDelay, wxTIMER_ONE_SHOT);
}

void MainFrame::ResetAutoSaveSession() {
    m_autoSaveTimer.Stop();
    m_currentNoteID = -1;
    m_currentPathID = -1;
}

bool MainFrame::SaveCurrentNoteIfModified(bool forceRevision) {
    if (m_currentNoteID == -1 || !m_scintilla || m_scintilla->GetReadOnly()) {
        return false;
    }
    if (!m_scintilla->GetModify() && !m_scintilla->m_styleModified) {
        return false;
    }
    return SaveNoteContent(m_currentNoteID, forceRevision);
}

void MainFrame::FlushAutoSave(bool forceRevision) {
    m_autoSaveTimer.Stop();
    SaveCurrentNoteIfModified(forceRevision);
}

void MainFrame::OnAutoSaveTimer(wxTimerEvent& WXUNUSED(event)) {
    SaveCurrentNoteIfModified();
}

void MainFrame::OnActivate(wxActivateEvent& event) {
    if (m_autoSaveDelayMs > 0 && !event.GetActive() && !IsBeingDeleted()) {
        FlushAutoSave();
    }
    event.Skip();
}

void MainFrame::OnRepairEncoding(wxCommandEvent& event) {
    if (!m_scintilla || m_scintilla->GetReadOnly()) return;
    auto str = m_scintilla->GetText();
    auto rawBytes = str.mb_str(wxConvISO8859_1);
    size_t rawLen = rawBytes.length();
    //size_t rawLen = strlen(rawBytes.data());
    if (!rawLen)return;
    int id = event.GetId();
    wxCSConv targetConv((wxFontEncoding)(id - MENU_ENCODING_BASE));
    wxString fixedContent(rawBytes, targetConv, rawLen);
    if (fixedContent.IsEmpty()) {
        SetStatusText(L"所选编码无法解码当前内容，未修改笔记", 0);
        return;
    }
    m_scintilla->Freeze();
    m_scintilla->SetText(fixedContent);
    m_scintilla->Thaw();
}

void MainFrame::OnSaveNote(wxCommandEvent& WXUNUSED(event)) {
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage || m_currentNoteID == -1) {
        return;
    }
    if (!m_scintilla || m_scintilla->GetReadOnly()) {
        return;
    }
    if (m_scintilla->GetModify() || m_scintilla->m_styleModified) {
        if (SaveNoteContent(m_currentNoteID)) {
            SetStatusText(L"已保存", 0);
        }
    } else {
        m_autoSaveTimer.Stop();
        SetStatusText(L"当前内容已是最新", 0);
    }
}

void MainFrame::OnCopyAll(wxCommandEvent& WXUNUSED(event)) {
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage || !m_scintilla) {
        return;
    }
    wxString text = m_scintilla->GetText();
    if (text.IsEmpty()) {
        SetStatusText(L"当前笔记为空", 0);
        return;
    }
    if (WriteClipboardUnicodeText(m_hMainFrame, text)) {
        SetStatusText(wxString::Format(L"已复制全文 (%zu 字符)", text.length()), 0);
    } else {
        SetStatusText(L"无法访问剪贴板", 0);
    }
}

void MainFrame::OnReplacePaste(wxCommandEvent& WXUNUSED(event)) {
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage || !m_scintilla) {
        return;
    }
    if (m_scintilla->GetReadOnly()) {
        SetStatusText(L"当前笔记为只读，无法粘贴", 0);
        return;
    }
    wxString clipText;
    ReadClipboardUnicodeText(m_hMainFrame, clipText);
    if (clipText.IsEmpty()) {
        SetStatusText(L"剪贴板中没有文本内容", 0);
        return;
    }
    m_scintilla->BeginUndoAction();
    m_scintilla->SetTargetRange(0, m_scintilla->GetTextLength());
    m_scintilla->ReplaceTarget(clipText);
    m_scintilla->GotoPos(m_scintilla->GetTextLength());
    m_scintilla->EnsureCaretVisible();
    m_scintilla->EndUndoAction();
    m_scintilla->SetFocus();
    SetStatusText(wxString::Format(L"已覆盖粘贴 (%zu 字符)", clipText.length()), 0);
}

void MainFrame::OnCopyAsFile(const wxString& ext) {
    if (!m_tree) {
        return;
    }
    wxTreeItemId targetItem = m_tree->GetMenuActionTarget();
    if (!targetItem.IsOk() || !m_tree->IsTreeItemAlive(targetItem)) {
        return;
    }
    const int targetType = m_tree->GetTreeItemType(targetItem);
    auto* targetData = static_cast<MyTreeItemData*>(m_tree->GetItemData(targetItem));
    if (!targetData || !CardMenuActionHelper::IsNoteActionTarget(
            targetType,
            targetData->IsFolder(),
            targetData->GetID(),
            targetData->GetNoteID(),
            MyTreeCtrl::FolderItemID,
            MyTreeCtrl::WebCollectionItemID)) {
        return;
    }

    const bool useActiveEditor = CardMenuActionHelper::ShouldReadNoteFromActiveEditor(
        m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage,
        m_scintilla != nullptr,
        targetItem == m_tree->GetSelection());

    wxString text;
    if (useActiveEditor) {
        text = m_scintilla->GetText();
    } else {
        sqlite3* db = GetMyAppInstance()->db;
        if (!db) {
            return;
        }
        text = m_tree->GetNoteContentTextOnly(db, targetItem);
    }

    if (text.IsEmpty()) {
        SetStatusText(L"当前笔记内容为空，未生成文件", 0);
        return;
    }

    wxString noteTitle = targetData->GetName();
    if (noteTitle.IsEmpty()) {
        noteTitle = m_tree->GetItemText(targetItem);
        if (noteTitle.EndsWith(L"*")) {
            noteTitle.RemoveLast(1);
        }
    }

    wxString fileName;
    size_t byteCount = 0;
    if (CopyTextAsFileToClipboard(m_hMainFrame, noteTitle, ext, text, fileName, byteCount)) {
        wxString sizeStr = (byteCount >= 1024)
            ? wxString::Format(L"%.1f KB", byteCount / 1024.0)
            : wxString::Format(L"%zu 字节", byteCount);
        SetStatusText(wxString::Format(L"已复制为文件：%s（%s）", fileName, sizeStr), 0);
    } else {
        SetStatusText(L"复制为文件失败：无法写入临时文件或访问剪贴板", 0);
    }
}

void MainFrame::OnNewNoteFromClipboard(wxCommandEvent& WXUNUSED(event)) {
    if (!m_tree) return;
    wxString clipText;
    ReadClipboardUnicodeText(m_hMainFrame, clipText);
    if (clipText.IsEmpty()) {
        SetStatusText(L"剪贴板中没有文本内容", 0);
        return;
    }

    // 提取第一个非空行前 20 字作为默认标题
    wxString title;
    wxString normalized = clipText;
    normalized.Replace("\r\n", "\n");
    normalized.Replace("\r", "\n");
    wxArrayString lines = wxSplit(normalized, '\n', '\0');
    for (const auto& line : lines) {
        wxString trimmed = line;
        trimmed.Trim(true).Trim(false);
        if (!trimmed.IsEmpty()) {
            if (trimmed.length() > 20) {
                trimmed = trimmed.Left(20);
            }
            title = SanitizeName(trimmed);
            break;
        }
    }
    if (title.IsEmpty()) {
        title = L"剪贴板笔记";
    }

    if (m_tree->CreateNoteWithContent(title, clipText, false)) {
        CallAfter([this, title]() {
            if (m_scintilla && m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage) {
                m_scintilla->SetFocus();
            }
            SetStatusText(L"已从剪贴板创建笔记：" + title, 0);
        });
    }
}

void MainFrame::TouchNoteAccessTime(int noteID) {
    if (noteID <= 0) return;
    sqlite3* db = GetMyAppInstance()->db;
    NoteReadHelper::TouchNoteAccessTime(db, noteID);
}

void MainFrame::ScheduleTouchNoteAccessTime(int noteID) {
    if (noteID <= 0) return;
    m_accessTimeDebouncer.Schedule(noteID);
    m_accessTimeTimer.Start(NoteReadHelper::kDefaultAccessTimeDebounceMs, wxTIMER_ONE_SHOT);
}

void MainFrame::FlushPendingAccessTime() {
    m_accessTimeTimer.Stop();
    sqlite3* db = GetMyAppInstance()->db;
    m_accessTimeDebouncer.Flush(db);
}

void MainFrame::CancelPendingAccessTime(int noteID) {
    if (m_accessTimeDebouncer.ClearIfMatches(noteID)) {
        m_accessTimeTimer.Stop();
    }
}

void MainFrame::OnAccessTimeTimer(wxTimerEvent& WXUNUSED(event)) {
    FlushPendingAccessTime();
}

void MainFrame::OnShowNoteContent(ShowNoteContentEvent& event) {
    if (m_exiting || IsBeingDeleted() || !m_tree || !m_scintilla) {
        return;
    }
    if (event.GetGeneration() != m_tree->GetSelectionGeneration()) {
        return;
    }
    auto payload = event.GetPayload();
    if (!payload) {
        return;
    }
    ResetAutoSaveSession();
    m_scintilla->LoadContent(payload->content, payload->indicatorState, payload->styleData);
    if (m_findBar) {
        m_findBar->OnDocumentChanged();
    }
    bool isTrashed = (payload->itemType == MyTreeCtrl::TrashItemID);
    if (!payload->isFolder && payload->noteID != -1 &&
        (payload->itemType == MyTreeCtrl::FolderItemID ||
         payload->itemType == MyTreeCtrl::WebCollectionItemID)) {
        m_currentNoteID = payload->noteID;
        m_currentPathID = payload->pathID;
        ScheduleTouchNoteAccessTime(m_currentNoteID);
    } else {
        m_currentPathID = -1;
    }
    UpdateTrashBanner(isTrashed);
    RefreshBacklinks();
    m_outlineNeedUpdate = true;
    RefreshOutlineChoice();

    if (!m_pendingSearchQuery.IsEmpty()) {
        const bool targetMatches = (m_pendingSearchPathId <= 0 || payload->pathID == m_pendingSearchPathId);
        wxString pendingQuery = std::move(m_pendingSearchQuery);
        m_pendingSearchQuery.Clear();
        m_pendingSearchPathId = -1;
        if (targetMatches && m_findBar) {
            m_findBar->OpenAndJumpToFirstMatch(pendingQuery);
        }
    }
}

void MainFrame::OnNoteHistory(wxCommandEvent& WXUNUSED(event)) {
    if (m_exiting || IsBeingDeleted()) return;
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage || m_currentNoteID == -1 || !m_scintilla) {
        return;
    }

    sqlite3* db = GetMyAppInstance()->db;
    if (!db) return;

    wxString noteTitle;
    int noteState = 0;
    wxTreeItemId selItem;
    if (m_tree) {
        selItem = m_tree->GetSelection();
        if (selItem.IsOk()) {
            auto selData = static_cast<MyTreeItemData*>(m_tree->GetItemData(selItem));
            if (selData) {
                noteTitle = selData->GetName();
                int type = m_tree->GetTreeItemType(selItem);
                noteState = (selData->GetStateIcon() << 1) | (type == MyTreeCtrl::TrashItemID ? 1 : 0);
            }
            if (noteTitle.IsEmpty()) {
                noteTitle = m_tree->GetItemText(selItem);
                if (noteTitle.EndsWith(L"*")) {
                    noteTitle.RemoveLast(1);
                }
            }
        }
    }

    const bool isReadOnly = m_scintilla->GetReadOnly();
    const int targetNoteId = m_currentNoteID;
    NoteHistoryDialog dlg(this, db, targetNoteId, noteTitle, isReadOnly);
    if (dlg.ShowModal() != wxID_OK || m_exiting || IsBeingDeleted()) {
        return;
    }

    const int64_t selectedRevisionId = dlg.GetSelectedRevisionId();
    if (selectedRevisionId <= 0 || isReadOnly || m_currentNoteID != targetNoteId) {
        return;
    }

    // 捕获当前编辑器中的内容和样式作为恢复前的安全快照
    wxString currentText = m_scintilla->GetValue();
    wxScopedCharBuffer utf8Buf = currentText.ToUTF8();
    const std::string currentContentUtf8(
        utf8Buf.data() ? utf8Buf.data() : "",
        utf8Buf.data() ? utf8Buf.length() : 0);
    std::vector<uint32_t> currentStyles;
    m_scintilla->GetStyleData(currentStyles);
    const std::vector<unsigned char> currentStyleBlob = EncodeStyleBlob(currentStyles);

    NoteRevision::NoteRevisionRecord restored;
    if (!NoteRevision::RestoreRevision(
            db,
            targetNoteId,
            selectedRevisionId,
            currentContentUtf8,
            currentStyleBlob,
            m_revisionConfig,
            restored)) {
        wxMessageBox(L"恢复历史版本失败，请稍后重试。", L"恢复失败", wxOK | wxICON_ERROR, this);
        return;
    }

    m_autoSaveTimer.Stop();
    wxString restoredText = wxString::FromUTF8(restored.content.data(), restored.content.size());
    std::vector<uint32_t> restoredStyles;
    if (!restored.styleData.empty()) {
        DecodeStyleBlob(restored.styleData.data(), restored.styleData.size(), restoredStyles);
    }
    m_scintilla->LoadContent(restoredText, noteState, restoredStyles);
    if (m_findBar) {
        m_findBar->OnDocumentChanged();
    }

    if (m_tree && selItem.IsOk()) {
        auto selData = static_cast<MyTreeItemData*>(m_tree->GetItemData(selItem));
        if (selData && selData->GetNoteID() == targetNoteId) {
            wxString name = m_tree->GetItemText(selItem);
            if (name.EndsWith(L"*")) {
                name.RemoveLast(1);
                m_tree->SetItemText(selItem, name);
            }
        }
    }

    RefreshBacklinks();
    m_outlineNeedUpdate = true;
    RefreshOutlineChoice();
    m_scintilla->SetFocus();
    SetStatusText(L"已恢复历史版本（当前内容已自动保存为历史快照）", 0);
}

void MainFrame::RefreshBacklinks() {
    if (!m_backlinksPanel) {
        return;
    }
    if (m_currentPathID <= 0 || !m_tree) {
        m_backlinksPanel->ClearBacklinks();
        return;
    }
    auto* app = GetMyAppInstance();
    if (!app || !app->db) {
        m_backlinksPanel->ClearBacklinks();
        return;
    }

    wxString activeTitle;
    auto it = m_tree->m_idToItem.find(m_currentPathID);
    if (it != m_tree->m_idToItem.end() && it->second.IsOk()) {
        if (auto* data = static_cast<MyTreeItemData*>(m_tree->GetItemData(it->second))) {
            activeTitle = data->GetName();
        }
    }
    std::string activeTitleUtf8 = WxStringToUtf8StdString(activeTitle);
    auto backlinks = NoteLinkDb::QueryBacklinksForNote(app->db, m_currentPathID, activeTitleUtf8);
    m_backlinksPanel->SetBacklinks(std::move(backlinks));
}

bool MainFrame::NavigateToNoteById(int pathId) {
    if (m_exiting || IsBeingDeleted() || !m_tree || pathId <= 0) {
        return false;
    }
    m_tree->CommitPendingLabelEdit();
    FlushAutoSave();
    if (!m_tree->SelectNoteById(pathId)) {
        return false;
    }
    CallAfter([this]() {
        if (m_exiting || IsBeingDeleted()) {
            return;
        }
        if (m_scintilla && m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage) {
            m_scintilla->SetFocus();
        }
    });
    return true;
}

void MainFrame::NavigateToNoteLink(const wxString& rawLink) {
    if (m_exiting || IsBeingDeleted() || !m_tree) {
        return;
    }
    std::string tokenUtf8 = WxStringToUtf8StdString(rawLink);
    auto parsed = NoteLinkHelper::ParseSingleNoteLink(tokenUtf8);
    if (!parsed.has_value()) {
        return;
    }

    if (parsed->kind == NoteLinkHelper::NoteLinkKind::NoteUri) {
        if (!NavigateToNoteById(parsed->targetPathId)) {
            wxMessageBox(
                wxString::Format(L"未找到目标笔记 (note://%d)，可能已被删除或位于回收站中。", parsed->targetPathId),
                L"打开笔记链接",
                wxOK | wxICON_INFORMATION,
                this);
        }
        return;
    }

    wxString targetTitle = wxString::FromUTF8(parsed->targetTitle.data(), parsed->targetTitle.size());
    if (targetTitle.IsEmpty()) {
        return;
    }

    auto entries = m_tree->CollectQuickSwitchEntries(0);
    std::vector<QuickSwitchEntry> exactMatches;
    std::vector<QuickSwitchEntry> foldedMatches;
    std::u32string foldedTarget = QuickSwitchMatcher::DecodeUtf8AndFold(parsed->targetTitle);

    for (const auto& entry : entries) {
        if (entry.title == targetTitle) {
            exactMatches.push_back(entry);
        } else if (QuickSwitchMatcher::DecodeUtf8AndFold(WxStringToUtf8StdString(entry.title)) == foldedTarget) {
            foldedMatches.push_back(entry);
        }
    }

    const auto& matches = !exactMatches.empty() ? exactMatches : foldedMatches;
    if (matches.size() == 1) {
        NavigateToNoteById(matches[0].pathId);
        return;
    }

    if (matches.size() > 1) {
        NoteLinkDisambiguationDialog dlg(this, targetTitle, matches);
        if (dlg.ShowModal() == wxID_OK && !m_exiting && !IsBeingDeleted()) {
            int chosenId = dlg.GetSelectedPathId();
            if (chosenId > 0) {
                NavigateToNoteById(chosenId);
            }
        }
        return;
    }

    int answer = wxMessageBox(
        wxString::Format(L"未找到名为 \"%s\" 的笔记。\n是否创建该笔记并打开？", targetTitle),
        L"创建链接目标笔记",
        wxYES_NO | wxICON_QUESTION,
        this);
    if (answer == wxYES && !m_exiting && !IsBeingDeleted()) {
        FlushAutoSave();
        if (m_tree->CreateNoteWithContent(targetTitle, wxEmptyString, false)) {
            RefreshBacklinks();
            CallAfter([this]() {
                if (!m_exiting && !IsBeingDeleted() && m_scintilla &&
                    m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage) {
                    m_scintilla->SetFocus();
                }
            });
        }
    }
}

void MainFrame::OnCopyNoteLink(bool asWikiLink) {
    if (!m_tree) {
        return;
    }
    wxTreeItemId targetItem = m_tree->GetMenuActionTarget();
    if (!targetItem.IsOk() || !m_tree->IsTreeItemAlive(targetItem)) {
        return;
    }
    const int targetType = m_tree->GetTreeItemType(targetItem);
    auto* data = static_cast<MyTreeItemData*>(m_tree->GetItemData(targetItem));
    if (!data || !CardMenuActionHelper::IsNoteActionTarget(
            targetType,
            data->IsFolder(),
            data->GetID(),
            data->GetNoteID(),
            MyTreeCtrl::FolderItemID,
            MyTreeCtrl::WebCollectionItemID)) {
        return;
    }

    wxString linkText = asWikiLink
        ? wxString::Format(L"[[%s]]", data->GetName())
        : wxString::Format(L"note://%d", data->GetID());

    if (WriteClipboardUnicodeText((HWND)GetHWND(), linkText)) {
        SetStatusText(L"已复制链接: " + linkText, 0);
    }
}

void MainFrame::OnEditTags(wxCommandEvent& event) {
    if (!m_tree) {
        return;
    }
    wxTreeItemId targetItem = m_tree->GetMenuActionTarget();
    if (!targetItem.IsOk() || !m_tree->IsTreeItemAlive(targetItem)) return;
    int type = m_tree->GetTreeItemType(targetItem);
    MyTreeItemData* data = static_cast<MyTreeItemData*>(this->m_tree->GetItemData(targetItem));
    if (!data || !CardMenuActionHelper::IsEditableNoteTarget(
            type,
            data->IsFolder(),
            data->GetID(),
            data->GetNoteID(),
            data->GetStateIcon(),
            MyTreeCtrl::FolderItemID,
            MyTreeCtrl::WebCollectionItemID)) {
        return;
    }

    sqlite3* db = GetMyAppInstance()->db;
    auto currentTaglist = m_tree->GetNoteTagList(db, data->GetID());
    TagDialog tagDialog(this, currentTaglist, m_tree->m_TagsList);
    if (tagDialog.ShowModal() == wxID_OK && !m_exiting && !IsBeingDeleted()) {
        if (!targetItem.IsOk() || !m_tree->IsTreeItemAlive(targetItem)) {
            return;
        }
        int postType = m_tree->GetTreeItemType(targetItem);
        auto* postData = static_cast<MyTreeItemData*>(this->m_tree->GetItemData(targetItem));
        if (!postData || !CardMenuActionHelper::IsEditableNoteTarget(
                postType,
                postData->IsFolder(),
                postData->GetID(),
                postData->GetNoteID(),
                postData->GetStateIcon(),
                MyTreeCtrl::FolderItemID,
                MyTreeCtrl::WebCollectionItemID)) {
            return;
        }
        const auto* deletedIds = tagDialog.GetDeletedTagIds();
        m_tree->ApplyNoteTagChanges(targetItem, tagDialog.GetNewTagsString(),
            deletedIds ? *deletedIds : std::vector<int>{});
    }
}
