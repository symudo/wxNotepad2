#include "CardMenuActionHelper.h"
#include "NoteReadHelper.h"
#include "SQLdefs.h"

#include <sqlite3.h>

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void ExpectTrue(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] line " << line << ": expected true: " << expr << "\n";
        ++g_failures;
    }
}

void ExpectFalse(bool cond, const char* expr, int line) {
    if (cond) {
        std::cerr << "[FAIL] line " << line << ": expected false: " << expr << "\n";
        ++g_failures;
    }
}

template <typename T, typename U>
void ExpectEq(const T& actual, const U& expected, const char* expr, int line) {
    if (!(actual == expected)) {
        std::cerr << "[FAIL] line " << line << ": mismatch for " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT_TRUE(x) ExpectTrue((x), #x, __LINE__)
#define EXPECT_FALSE(x) ExpectFalse((x), #x, __LINE__)
#define EXPECT_EQ(a, b) ExpectEq((a), (b), #a " == " #b, __LINE__)

// Mirrors MyTreeCtrl::SpecialTreeIDs
enum SpecialTreeIDs {
    TagItemID = -19,
    TrashItemID = -18,
    FolderItemID = -17,
    ErrorTypeID = -16,
    WebCollectionItemID = -15,
    WebCollectionRootID = -11,
    SearchRootID = -10,
    RecentAccessedID = -9,
    RecentModifiedID = -8,
    RecentCreatedID = -7,
    RecentRootID = -6,
    TagsRootID = -5,
    TrashRootID = -3,
    FolderRootID = -2,
    HiddenRootID = -1,
};

// Mirrors MainFrame::menuID subset
enum TestMenuIDs {
    MENU_UNDO = 100,
    MENU_REDO,
    MENU_CUT,
    MENU_COPY,
    MENU_PASTE,
    MENU_COPY_AS_TXT,
    MENU_COPY_AS_MD,
    MENU_COPY_WIKILINK,
    MENU_COPY_NOTE_URI,
    MENU_SEARCH_REPLACE,
    MENU_EDIT_TAGS,
    MENU_SET_STYLE_BOLD,
    MENU_SET_STYLE_LEVEL2,
    MENU_RENAME_ITEM,
    MENU_ASSIGN_HOTKEY,
    MENU_MOVE_TO_RECYCLE_BIN,
    MENU_RESTORE_FROM_TRASH,
    MENU_EXPORT_ITEM,
};

void TestEditableNoteTargetClassification() {
    // Locked state icon detection
    EXPECT_FALSE(CardMenuActionHelper::IsLockedNoteStateIcon(0));
    EXPECT_FALSE(CardMenuActionHelper::IsLockedNoteStateIcon(1));
    EXPECT_FALSE(CardMenuActionHelper::IsLockedNoteStateIcon(0x80 | (6 << 4) | 0));
    EXPECT_TRUE(CardMenuActionHelper::IsLockedNoteStateIcon(CardMenuActionHelper::kLockedStateIconStyle));
    EXPECT_TRUE(CardMenuActionHelper::IsLockedNoteStateIcon(0x80 | (6 << 4) | CardMenuActionHelper::kLockedStateIconStyle));

    // Note action targets (copy as file, copy link)
    EXPECT_TRUE(CardMenuActionHelper::IsNoteActionTarget(
        FolderItemID, false, 42, 101, FolderItemID, WebCollectionItemID));
    EXPECT_TRUE(CardMenuActionHelper::IsNoteActionTarget(
        WebCollectionItemID, false, 99, 202, FolderItemID, WebCollectionItemID));

    // Folders are not note targets
    EXPECT_FALSE(CardMenuActionHelper::IsNoteActionTarget(
        FolderItemID, true, 42, 101, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(CardMenuActionHelper::IsNoteActionTarget(
        WebCollectionItemID, true, 99, 202, FolderItemID, WebCollectionItemID));

    // Invalid pathId or noteId
    EXPECT_FALSE(CardMenuActionHelper::IsNoteActionTarget(
        FolderItemID, false, 0, 101, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(CardMenuActionHelper::IsNoteActionTarget(
        FolderItemID, false, -2, 101, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(CardMenuActionHelper::IsNoteActionTarget(
        FolderItemID, false, 42, 0, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(CardMenuActionHelper::IsNoteActionTarget(
        FolderItemID, false, 42, -1, FolderItemID, WebCollectionItemID));

    // Trash, Tag, Roots, Search, Recent are not note action targets
    const int nonNoteTypes[] = {
        TrashItemID, TagItemID, FolderRootID, WebCollectionRootID,
        TrashRootID, TagsRootID, SearchRootID, RecentRootID,
        RecentCreatedID, RecentModifiedID, RecentAccessedID,
        HiddenRootID, ErrorTypeID
    };
    for (int t : nonNoteTypes) {
        EXPECT_FALSE(CardMenuActionHelper::IsNoteActionTarget(
            t, false, 10, 101, FolderItemID, WebCollectionItemID));
        EXPECT_FALSE(CardMenuActionHelper::IsEditableNoteTarget(
            t, false, 10, 101, 0, FolderItemID, WebCollectionItemID));
    }

    // Editable note targets: unlocked notes allowed, locked notes blocked
    EXPECT_TRUE(CardMenuActionHelper::IsEditableNoteTarget(
        FolderItemID, false, 42, 101, 0, FolderItemID, WebCollectionItemID));
    EXPECT_TRUE(CardMenuActionHelper::IsEditableNoteTarget(
        WebCollectionItemID, false, 99, 202, 0x80 | (3 << 4) | 2, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(CardMenuActionHelper::IsEditableNoteTarget(
        FolderItemID, false, 42, 101, CardMenuActionHelper::kLockedStateIconStyle, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(CardMenuActionHelper::IsEditableNoteTarget(
        FolderItemID, false, 42, 101, 0x80 | (6 << 4) | CardMenuActionHelper::kLockedStateIconStyle, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(CardMenuActionHelper::IsEditableNoteTarget(
        WebCollectionItemID, false, 99, 202, 0x80 | (6 << 4) | CardMenuActionHelper::kLockedStateIconStyle, FolderItemID, WebCollectionItemID));
}

void TestEditorMenuOffScintillaRules() {
    const int copyOnlyIds[] = {
        MENU_COPY_AS_TXT,
        MENU_COPY_AS_MD,
        MENU_COPY_WIKILINK,
        MENU_COPY_NOTE_URI,
    };
    const int noteScopedIds[] = {
        MENU_COPY_AS_TXT,
        MENU_COPY_AS_MD,
        MENU_COPY_WIKILINK,
        MENU_COPY_NOTE_URI,
        MENU_EDIT_TAGS,
    };
    const int pureEditorIds[] = {
        MENU_UNDO,
        MENU_REDO,
        MENU_CUT,
        MENU_COPY,
        MENU_PASTE,
        MENU_SEARCH_REPLACE,
        MENU_SET_STYLE_BOLD,
        MENU_SET_STYLE_LEVEL2,
    };

    // Valid unlocked note card target in Card View: all 5 note-scoped actions enabled, pure editor actions disabled.
    for (int id : noteScopedIds) {
        EXPECT_TRUE(CardMenuActionHelper::ShouldEnableEditorMenuOffScintilla(
            id,
            MENU_COPY_AS_TXT,
            MENU_COPY_AS_MD,
            MENU_COPY_WIKILINK,
            MENU_COPY_NOTE_URI,
            MENU_EDIT_TAGS,
            true,
            false));
    }
    for (int id : pureEditorIds) {
        EXPECT_FALSE(CardMenuActionHelper::ShouldEnableEditorMenuOffScintilla(
            id,
            MENU_COPY_AS_TXT,
            MENU_COPY_AS_MD,
            MENU_COPY_WIKILINK,
            MENU_COPY_NOTE_URI,
            MENU_EDIT_TAGS,
            true,
            false));
    }

    // Valid LOCKED note card target in Card View: copy actions enabled, MENU_EDIT_TAGS disabled, pure editor disabled.
    for (int id : copyOnlyIds) {
        EXPECT_TRUE(CardMenuActionHelper::ShouldEnableEditorMenuOffScintilla(
            id,
            MENU_COPY_AS_TXT,
            MENU_COPY_AS_MD,
            MENU_COPY_WIKILINK,
            MENU_COPY_NOTE_URI,
            MENU_EDIT_TAGS,
            true,
            true));
    }
    EXPECT_FALSE(CardMenuActionHelper::ShouldEnableEditorMenuOffScintilla(
        MENU_EDIT_TAGS,
        MENU_COPY_AS_TXT,
        MENU_COPY_AS_MD,
        MENU_COPY_WIKILINK,
        MENU_COPY_NOTE_URI,
        MENU_EDIT_TAGS,
        true,
        true));
    for (int id : pureEditorIds) {
        EXPECT_FALSE(CardMenuActionHelper::ShouldEnableEditorMenuOffScintilla(
            id,
            MENU_COPY_AS_TXT,
            MENU_COPY_AS_MD,
            MENU_COPY_WIKILINK,
            MENU_COPY_NOTE_URI,
            MENU_EDIT_TAGS,
            true,
            true));
    }

    // Non-note target (folder card, trashed card, or container selection with no card menu): all disabled.
    for (int id : noteScopedIds) {
        EXPECT_FALSE(CardMenuActionHelper::ShouldEnableEditorMenuOffScintilla(
            id,
            MENU_COPY_AS_TXT,
            MENU_COPY_AS_MD,
            MENU_COPY_WIKILINK,
            MENU_COPY_NOTE_URI,
            MENU_EDIT_TAGS,
            false,
            false));
    }
    for (int id : pureEditorIds) {
        EXPECT_FALSE(CardMenuActionHelper::ShouldEnableEditorMenuOffScintilla(
            id,
            MENU_COPY_AS_TXT,
            MENU_COPY_AS_MD,
            MENU_COPY_WIKILINK,
            MENU_COPY_NOTE_URI,
            MENU_EDIT_TAGS,
            false,
            false));
    }
}

void TestItemMenuEnablementByTargetType() {
    auto eval = [](int menuId, int targetType) {
        return CardMenuActionHelper::ShouldEnableItemMenuAction(
            menuId,
            targetType,
            MENU_RENAME_ITEM,
            MENU_EXPORT_ITEM,
            MENU_RESTORE_FROM_TRASH,
            FolderItemID,
            WebCollectionItemID,
            TagItemID,
            TrashItemID,
            FolderRootID,
            WebCollectionRootID);
    };

    // Note or folder card in FolderItemID / WebCollectionItemID
    for (int type : {FolderItemID, WebCollectionItemID}) {
        EXPECT_TRUE(eval(MENU_RENAME_ITEM, type));
        EXPECT_TRUE(eval(MENU_MOVE_TO_RECYCLE_BIN, type));
        EXPECT_TRUE(eval(MENU_EXPORT_ITEM, type));
        EXPECT_TRUE(eval(MENU_ASSIGN_HOTKEY, type));
        EXPECT_FALSE(eval(MENU_RESTORE_FROM_TRASH, type));
    }

    // Trashed card in Recycle Bin Card View
    EXPECT_TRUE(eval(MENU_RESTORE_FROM_TRASH, TrashItemID));
    EXPECT_FALSE(eval(MENU_RENAME_ITEM, TrashItemID));
    EXPECT_FALSE(eval(MENU_MOVE_TO_RECYCLE_BIN, TrashItemID));
    EXPECT_FALSE(eval(MENU_EXPORT_ITEM, TrashItemID));

    // Tag card in Tags Root Card View
    EXPECT_TRUE(eval(MENU_RENAME_ITEM, TagItemID));
    EXPECT_FALSE(eval(MENU_MOVE_TO_RECYCLE_BIN, TagItemID));
    EXPECT_FALSE(eval(MENU_EXPORT_ITEM, TagItemID));
    EXPECT_FALSE(eval(MENU_RESTORE_FROM_TRASH, TagItemID));

    // Root containers (FolderRootID / WebCollectionRootID)
    for (int type : {FolderRootID, WebCollectionRootID}) {
        EXPECT_TRUE(eval(MENU_EXPORT_ITEM, type));
        EXPECT_FALSE(eval(MENU_RENAME_ITEM, type));
        EXPECT_FALSE(eval(MENU_MOVE_TO_RECYCLE_BIN, type));
        EXPECT_FALSE(eval(MENU_RESTORE_FROM_TRASH, type));
    }

    // Search / Recent / TrashRoot / ErrorType
    for (int type : {SearchRootID, RecentCreatedID, TrashRootID, TagsRootID, ErrorTypeID}) {
        EXPECT_FALSE(eval(MENU_RENAME_ITEM, type));
        EXPECT_FALSE(eval(MENU_MOVE_TO_RECYCLE_BIN, type));
        EXPECT_FALSE(eval(MENU_EXPORT_ITEM, type));
        EXPECT_FALSE(eval(MENU_RESTORE_FROM_TRASH, type));
    }
}

void TestCopyAsFileSourceAndCardViewPreservationRules() {
    // Active editor used ONLY when Scintilla page is active, editor exists, and target matches tree selection.
    EXPECT_TRUE(CardMenuActionHelper::ShouldReadNoteFromActiveEditor(true, true, true));
    EXPECT_FALSE(CardMenuActionHelper::ShouldReadNoteFromActiveEditor(false, true, true));
    EXPECT_FALSE(CardMenuActionHelper::ShouldReadNoteFromActiveEditor(false, true, false));
    EXPECT_FALSE(CardMenuActionHelper::ShouldReadNoteFromActiveEditor(true, true, false));
    EXPECT_FALSE(CardMenuActionHelper::ShouldReadNoteFromActiveEditor(true, false, true));

    // Card view preserved after move/restore/trash when on Card View page and target != active container selection.
    EXPECT_TRUE(CardMenuActionHelper::ShouldPreserveCardViewAfterMove(true, false));
    EXPECT_FALSE(CardMenuActionHelper::ShouldPreserveCardViewAfterMove(true, true));
    EXPECT_FALSE(CardMenuActionHelper::ShouldPreserveCardViewAfterMove(false, false));
    EXPECT_FALSE(CardMenuActionHelper::ShouldPreserveCardViewAfterMove(false, true));
}

bool ExecSql(sqlite3* db, const char* sql) {
    char* err = nullptr;
    int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::cerr << "SQLite error: " << (err ? err : sqlite3_errmsg(db)) << "\n";
        sqlite3_free(err);
        return false;
    }
    return true;
}

void TestHeadlessSqliteReadAndTagMutation() {
    sqlite3* db = nullptr;
    EXPECT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
    if (!db) {
        return;
    }

    EXPECT_TRUE(ExecSql(db, SQLITE_CREATE_TABLE_PATHS));
    EXPECT_TRUE(ExecSql(db, SQLITE_CREATE_TABLE_NOTES));
    EXPECT_TRUE(ExecSql(db, SQLITE_CREATE_TABLE_TAGS));
    EXPECT_TRUE(ExecSql(db, SQLITE_CREATE_TABLE_PATHS_TAGS));

    // Parent folder (ID=10, TYPE=1) and child note (ID=11, NOTE_ID=101)
    EXPECT_TRUE(ExecSql(db,
        "INSERT INTO PATHS (ID, PARENT_ID, NAME, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) "
        "VALUES (10, -2, 'Subfolder', 1, 0, 1, -1, 0);"
        "INSERT INTO PATHS (ID, PARENT_ID, NAME, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) "
        "VALUES (11, 10, 'TargetNote', 0, 0, 0, 101, 0);"
        "INSERT INTO NOTES (ID, PATH_ID, CONTENT) VALUES (101, 11, 'Headless SQLite body');"));

    // Test headless content-only helper used by OnCopyAsFile (preserving embedded NUL bytes without touching STYLEDATA)
    std::string contentUtf8;
    std::string errMsg;
    EXPECT_TRUE(NoteReadHelper::LoadNoteContentOnly(db, 101, contentUtf8, &errMsg));
    EXPECT_EQ(contentUtf8, std::string("Headless SQLite body"));

    // Insert a note containing an embedded NUL byte and verify LoadNoteContentOnly does not truncate at NUL
    {
        const std::string nulContent("BeforeNul\0AfterNul", 18);
        sqlite3_stmt* insStmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(db, "INSERT INTO NOTES (ID, PATH_ID, CONTENT) VALUES (102, 11, ?);", -1, &insStmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_bind_text(insStmt, 1, nulContent.data(), static_cast<int>(nulContent.size()), SQLITE_TRANSIENT), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(insStmt), SQLITE_DONE);
        sqlite3_finalize(insStmt);

        std::string loadedNul;
        EXPECT_TRUE(NoteReadHelper::LoadNoteContentOnly(db, 102, loadedNul, &errMsg));
        EXPECT_EQ(loadedNul.size(), nulContent.size());
        EXPECT_EQ(loadedNul, nulContent);
    }

    // Invalid noteId fails cleanly
    EXPECT_FALSE(NoteReadHelper::LoadNoteContentOnly(db, -1, contentUtf8, &errMsg));
    EXPECT_FALSE(NoteReadHelper::LoadNoteContentOnly(db, 9999, contentUtf8, &errMsg));

    // Simulate tag update targeting note ID 11 (not parent folder ID 10)
    EXPECT_TRUE(ExecSql(db,
        "INSERT INTO TAGS (ID, TAG_NAME) VALUES (1, 'CardTag');"
        "INSERT INTO PATHS_TAGS (PATH_ID, TAG_ID) VALUES (11, 1);"));

    sqlite3_stmt* tagStmt = nullptr;
    EXPECT_EQ(sqlite3_prepare_v2(db, "SELECT PATH_ID FROM PATHS_TAGS WHERE TAG_ID = 1;", -1, &tagStmt, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_step(tagStmt), SQLITE_ROW);
    EXPECT_EQ(sqlite3_column_int(tagStmt, 0), 11);
    EXPECT_EQ(sqlite3_step(tagStmt), SQLITE_DONE);
    sqlite3_finalize(tagStmt);

    sqlite3_close(db);
}

std::string ReadFileText(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return {};
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

std::string ExtractFunctionBody(const std::string& source, const std::string& signature) {
    const size_t pos = source.find(signature);
    if (pos == std::string::npos) {
        return {};
    }
    const size_t braceStart = source.find('{', pos);
    if (braceStart == std::string::npos) {
        return {};
    }
    int depth = 0;
    for (size_t i = braceStart; i < source.size(); ++i) {
        if (source[i] == '{') {
            ++depth;
        } else if (source[i] == '}') {
            --depth;
            if (depth == 0) {
                return source.substr(braceStart, i - braceStart + 1);
            }
        }
    }
    return {};
}

void TestSourceWiringRegressions() {
#ifdef WXNOTEPAD2_SOURCE_DIR
    const std::filesystem::path root(WXNOTEPAD2_SOURCE_DIR);
    const std::string mainFrameSrc =
        ReadFileText(root / "mainFrame.cpp") + "\n" +
        ReadFileText(root / "MainFramePersistence.cpp");
    const std::string treeCtrlSrc =
        ReadFileText(root / "MyTreeCtrl.cpp") + "\n" +
        ReadFileText(root / "MyTreeCtrlDragDrop.cpp") + "\n" +
        ReadFileText(root / "MyTreeCtrlImportExport.cpp") + "\n" +
        ReadFileText(root / "MyTreeCtrlMenus.cpp") + "\n" +
        ReadFileText(root / "MyTreeCtrlPersistence.cpp") + "\n" +
        ReadFileText(root / "MyTreeCtrlSearchTags.cpp") + "\n" +
        ReadFileText(root / "TreeDbHelper.h");
    const std::string treeCtrlHdr = ReadFileText(root / "MyTreeCtrl.h");

    EXPECT_FALSE(mainFrameSrc.empty());
    EXPECT_FALSE(treeCtrlSrc.empty());
    EXPECT_FALSE(treeCtrlHdr.empty());

    // Requirement 1: OnUpdateItemMenu uses GetMenuActionTarget(), not GetSelection()
    const std::string onUpdateItemMenu = ExtractFunctionBody(mainFrameSrc, "void MainFrame::OnUpdateItemMenu(");
    EXPECT_FALSE(onUpdateItemMenu.empty());
    EXPECT_TRUE(onUpdateItemMenu.find("m_tree->GetMenuActionTarget()") != std::string::npos);
    EXPECT_TRUE(onUpdateItemMenu.find("m_tree->GetSelection()") == std::string::npos);

    // Requirement 2 & 6: OnUpdateEditorMenu checks GetMenuActionTarget() and lock state off Scintilla
    const std::string onUpdateEditorMenu = ExtractFunctionBody(mainFrameSrc, "void MainFrame::OnUpdateEditorMenu(");
    EXPECT_FALSE(onUpdateEditorMenu.empty());
    EXPECT_TRUE(onUpdateEditorMenu.find("m_tree->GetMenuActionTarget()") != std::string::npos);
    EXPECT_TRUE(onUpdateEditorMenu.find("IsNoteActionTarget(") != std::string::npos);
    EXPECT_TRUE(onUpdateEditorMenu.find("IsLockedNoteStateIcon(") != std::string::npos);
    EXPECT_TRUE(onUpdateEditorMenu.find("ShouldEnableEditorMenuOffScintilla") != std::string::npos);
    EXPECT_TRUE(onUpdateEditorMenu.find("MENU_COPY_AS_TXT") != std::string::npos);
    EXPECT_TRUE(onUpdateEditorMenu.find("MENU_COPY_AS_MD") != std::string::npos);
    EXPECT_TRUE(onUpdateEditorMenu.find("MENU_COPY_WIKILINK") != std::string::npos);
    EXPECT_TRUE(onUpdateEditorMenu.find("MENU_COPY_NOTE_URI") != std::string::npos);
    EXPECT_TRUE(onUpdateEditorMenu.find("MENU_EDIT_TAGS") != std::string::npos);

    // Requirement 3: OnRestoreFromTrash and OnCopyNoteLink use GetMenuActionTarget() and guard target types
    const std::string onRestore = ExtractFunctionBody(treeCtrlSrc, "void MyTreeCtrl::OnRestoreFromTrash(");
    EXPECT_FALSE(onRestore.empty());
    EXPECT_TRUE(onRestore.find("GetMenuActionTarget()") != std::string::npos);

    const std::string onCopyNoteLink = ExtractFunctionBody(mainFrameSrc, "void MainFrame::OnCopyNoteLink(");
    EXPECT_FALSE(onCopyNoteLink.empty());
    EXPECT_TRUE(onCopyNoteLink.find("m_tree->GetMenuActionTarget()") != std::string::npos);
    EXPECT_TRUE(onCopyNoteLink.find("m_tree->GetSelection()") == std::string::npos);
    EXPECT_TRUE(onCopyNoteLink.find("GetTreeItemType(targetItem)") != std::string::npos);
    EXPECT_TRUE(onCopyNoteLink.find("IsNoteActionTarget(") != std::string::npos);
    EXPECT_TRUE(onCopyNoteLink.find("GetNoteID()") != std::string::npos);

    // Requirement 4: OnEditTags captures target before ShowModal, checks IsEditableNoteTarget (including lock flag) & IsTreeItemAlive
    const std::string onEditTags = ExtractFunctionBody(mainFrameSrc, "void MainFrame::OnEditTags(");
    EXPECT_FALSE(onEditTags.empty());
    EXPECT_TRUE(onEditTags.find("m_tree->GetMenuActionTarget()") != std::string::npos);
    EXPECT_TRUE(onEditTags.find("m_tree->IsTreeItemAlive(targetItem)") != std::string::npos);
    EXPECT_TRUE(onEditTags.find("IsEditableNoteTarget(") != std::string::npos);
    EXPECT_TRUE(onEditTags.find("GetStateIcon()") != std::string::npos);
    EXPECT_TRUE(onEditTags.find("ApplyNoteTagChanges(targetItem,") != std::string::npos);

    const std::string applyTags = ExtractFunctionBody(treeCtrlSrc, "void MyTreeCtrl::ApplyNoteTagChanges(");
    EXPECT_FALSE(applyTags.empty());
    EXPECT_TRUE(applyTags.find("IsTreeItemAlive(itemId)") != std::string::npos);
    EXPECT_TRUE(applyTags.find("IsEditableNoteTarget(") != std::string::npos);
    EXPECT_TRUE(applyTags.find("RefreshCardViewForSelection(") != std::string::npos);

    // Requirement 5: OnCopyAsFile resolves GetMenuActionTarget, guards type/noteId, and reads content-only headlessly
    const std::string onCopyAsFile = ExtractFunctionBody(mainFrameSrc, "void MainFrame::OnCopyAsFile(");
    EXPECT_FALSE(onCopyAsFile.empty());
    EXPECT_TRUE(onCopyAsFile.find("m_tree->GetMenuActionTarget()") != std::string::npos);
    EXPECT_TRUE(onCopyAsFile.find("GetTreeItemType(targetItem)") != std::string::npos);
    EXPECT_TRUE(onCopyAsFile.find("IsNoteActionTarget(") != std::string::npos);
    EXPECT_TRUE(onCopyAsFile.find("GetNoteID()") != std::string::npos);
    EXPECT_TRUE(onCopyAsFile.find("m_tree->GetNoteContentTextOnly(db, targetItem)") != std::string::npos);
    EXPECT_TRUE(onCopyAsFile.find("ShouldReadNoteFromActiveEditor") != std::string::npos);

    // GetNoteContent delegates to TreeDbHelper::GetNoteContent which passes sqlite3_column_bytes(stmt.get(), 0)
    const std::string getNoteContent = ExtractFunctionBody(treeCtrlSrc, "wxString MyTreeCtrl::GetNoteContent(");
    EXPECT_FALSE(getNoteContent.empty());
    EXPECT_TRUE(getNoteContent.find("TreeDbHelper::GetNoteContent(") != std::string::npos);
    const std::string getNoteContentHelper = ExtractFunctionBody(treeCtrlSrc, "inline NoteContentResult GetNoteContent(");
    EXPECT_FALSE(getNoteContentHelper.empty());
    EXPECT_TRUE(getNoteContentHelper.find("sqlite3_column_bytes(stmt.get(), 0)") != std::string::npos);

    // DeleteTrashedItemWithConfirm refreshes active Card View when a trashed card is deleted
    const std::string deleteTrashed = ExtractFunctionBody(treeCtrlSrc, "void MyTreeCtrl::DeleteTrashedItemWithConfirm(");
    EXPECT_FALSE(deleteTrashed.empty());
    EXPECT_TRUE(deleteTrashed.find("RefreshCardViewForSelection(") != std::string::npos);

    // RefreshCardViewForSelection uses dedicated helpers rather than synthesizing wxTreeEvent / calling OnSelChanged
    const std::string refreshCardView = ExtractFunctionBody(treeCtrlSrc, "void MyTreeCtrl::RefreshCardViewForSelection(");
    EXPECT_FALSE(refreshCardView.empty());
    EXPECT_TRUE(refreshCardView.find("OnSelChanged") == std::string::npos);
    EXPECT_TRUE(refreshCardView.find("wxTreeEvent") == std::string::npos);
    EXPECT_TRUE(refreshCardView.find("PostTagsRootToCardViewPanel(") != std::string::npos);
    EXPECT_TRUE(refreshCardView.find("PostTagItemToCardViewPanel(") != std::string::npos);
    EXPECT_TRUE(refreshCardView.find("PostRecentToCardViewPanel(") != std::string::npos);

    // Guardrail: OnMyCardViewPanelContextMenu keeps selectItem=false
    const std::string onCardContextMenu = ExtractFunctionBody(treeCtrlSrc, "void MyTreeCtrl::OnMyCardViewPanelContextMenu(");
    EXPECT_FALSE(onCardContextMenu.empty());
    EXPECT_TRUE(onCardContextMenu.find("ShowItemContextMenu(targetItem, ScreenToClient(screenPos), false)") != std::string::npos);
#endif
}

} // namespace

int main() {
    TestEditableNoteTargetClassification();
    TestEditorMenuOffScintillaRules();
    TestItemMenuEnablementByTargetType();
    TestCopyAsFileSourceAndCardViewPreservationRules();
    TestHeadlessSqliteReadAndTagMutation();
    TestSourceWiringRegressions();

    if (g_failures > 0) {
        std::cerr << g_failures << " assertion(s) failed.\n";
        return 1;
    }
    std::cout << "All card menu action tests passed.\n";
    return 0;
}
