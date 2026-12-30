#include "TreeSaveGate.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <unordered_map>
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
    SearchItemID = -20,
    TagItemID = -19,
    TrashItemID = -18,
    FolderItemID = -17,
    ErrorTypeID = -16,
    WebCollectionItemID = -15,
    WebCollectionRootID = -11,
    TrashRootID = -3,
    FolderRootID = -2,
    HiddenRootID = -1,
};

struct FakeTreeNode {
    int pathId = 0;
    int parentId = 0;
    int itemType = FolderItemID;
    int noteId = -1;
    int stateIcon = 0;
    std::string label;
};

// Lightweight harness mirroring MainFrame::SaveNoteContent + MyTreeCtrl mutation handlers
// so we can verify end-to-end save-gate behavior without wxWidgets GUI dependencies.
struct FakeAppHarness {
    std::vector<FakeTreeNode> nodes;
    std::unordered_map<int, std::string> dbNoteContent;

    size_t selectedIndex = 0;
    int currentNoteId = -1;
    std::string editorText;
    bool editorModified = false;
    bool editorReadOnly = false;
    bool autoSaveTimerRunning = false;
    bool rejectDbWrites = false;
    int dbWriteCount = 0;
    std::string statusText;

    void SelectIndex(size_t idx) {
        selectedIndex = idx;
        const auto& node = nodes[idx];
        currentNoteId = node.noteId;
        if (node.noteId != -1) {
            editorText = dbNoteContent[node.noteId];
        } else {
            editorText.clear();
        }
        editorModified = false;
        editorReadOnly = (node.itemType == TrashItemID) || ((node.stateIcon & 0x0F) == 7);
    }

    void EditCurrentNote(const std::string& newText) {
        editorText = newText;
        editorModified = true;
        autoSaveTimerRunning = true;
        auto& label = nodes[selectedIndex].label;
        if (label.empty() || label.back() != '*') {
            label.push_back('*');
        }
    }

    // Mirrors MainFrame::SaveNoteContent(int noteID):
    // - Fast path when unmodified (no DB writes).
    // - Returns false on DB failure without clearing dirty marker or save point.
    // - On commit success, clears save point and strips trailing '*' from selected item.
    bool SaveNoteContent(int noteId) {
        if (noteId == -1) {
            return false;
        }
        if (!editorModified) {
            if (noteId == currentNoteId) {
                autoSaveTimerRunning = false;
            }
            return true;
        }
        if (rejectDbWrites) {
            return false;
        }
        dbNoteContent[noteId] = editorText;
        ++dbWriteCount;
        if (noteId == currentNoteId) {
            autoSaveTimerRunning = false;
        }
        editorModified = false;
        auto& selNode = nodes[selectedIndex];
        if (selNode.noteId == noteId && !selNode.label.empty() && selNode.label.back() == '*') {
            selNode.label.pop_back();
        }
        return true;
    }

    void ResetAutoSaveSession() {
        autoSaveTimerRunning = false;
        currentNoteId = -1;
    }

    bool SaveEditableNoteBeforeMutation(size_t idx, const std::string& failureMsg) {
        const auto& node = nodes[idx];
        return TreeSaveGate::EnsureSavedBeforeMutation(
            node.itemType,
            node.noteId,
            FolderItemID,
            WebCollectionItemID,
            [this](int noteId) { return SaveNoteContent(noteId); },
            [this, &failureMsg]() { statusText = failureMsg; }
        );
    }

    // Mirrors MyTreeCtrl::OnTreeKeyDown Ctrl+Up (-1) / Ctrl+Down (+1)
    bool HandleCtrlArrowSwap(int direction) {
        const auto& node = nodes[selectedIndex];
        if (node.itemType != TrashItemID && node.itemType != WebCollectionItemID && node.itemType != FolderItemID) {
            return false;
        }
        if (!SaveEditableNoteBeforeMutation(selectedIndex, "保存笔记失败，已取消移动")) {
            return false;
        }
        if (direction == -1 && selectedIndex > 0) {
            std::swap(nodes[selectedIndex], nodes[selectedIndex - 1]);
            // Mirrors TreeSwapSiblings deleting oldDown with events disabled + SelectItem(newUp)
            // which reloads content from SQLite in OnSelChanged.
            SelectIndex(selectedIndex - 1);
            return true;
        }
        if (direction == 1 && selectedIndex + 1 < nodes.size()) {
            std::swap(nodes[selectedIndex], nodes[selectedIndex + 1]);
            selectedIndex += 1;
            return true;
        }
        return false;
    }

    // Mirrors MyTreeCtrl::OnSelChanging
    bool HandleSelectionChange(size_t targetIndex) {
        if (!SaveEditableNoteBeforeMutation(selectedIndex, "保存笔记失败，已取消切换")) {
            // event.Veto(): do not call ResetAutoSaveSession(), keep current selection & note ID
            return false;
        }
        ResetAutoSaveSession();
        SelectIndex(targetIndex);
        return true;
    }

    // Mirrors MyTreeCtrl::TreeMoveItem
    bool HandleTreeMoveItem(size_t fromIndex, int targetParentId) {
        if (!SaveEditableNoteBeforeMutation(fromIndex, "保存笔记失败，已取消移动")) {
            return false;
        }
        nodes[fromIndex].parentId = targetParentId;
        return true;
    }

    // Mirrors MyTreeCtrl::OnChangeIconStyle for TREE_ICON_STYLE_LOCKED (7)
    bool HandleLockIconStyle(size_t idx) {
        constexpr int kLockedStyle = 7;
        if (!SaveEditableNoteBeforeMutation(idx, "保存笔记失败，已取消锁定")) {
            return false;
        }
        nodes[idx].stateIcon = 0x80 | (6 << 4) | kLockedStyle;
        editorReadOnly = true;
        return true;
    }
};

void TestEditableNoteEligibility() {
    EXPECT_TRUE(TreeSaveGate::IsEditableNote(FolderItemID, 1, FolderItemID, WebCollectionItemID));
    EXPECT_TRUE(TreeSaveGate::IsEditableNote(FolderItemID, 0, FolderItemID, WebCollectionItemID));
    EXPECT_TRUE(TreeSaveGate::IsEditableNote(WebCollectionItemID, 42, FolderItemID, WebCollectionItemID));

    // Folders have noteId == -1 and are not editable notes
    EXPECT_FALSE(TreeSaveGate::IsEditableNote(FolderItemID, -1, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(TreeSaveGate::IsEditableNote(WebCollectionItemID, -1, FolderItemID, WebCollectionItemID));

    // Trash, tags, search, roots are never editable notes even with a valid noteId
    EXPECT_FALSE(TreeSaveGate::IsEditableNote(TrashItemID, 10, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(TreeSaveGate::IsEditableNote(TagItemID, 10, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(TreeSaveGate::IsEditableNote(SearchItemID, 10, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(TreeSaveGate::IsEditableNote(ErrorTypeID, 10, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(TreeSaveGate::IsEditableNote(FolderRootID, -1, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(TreeSaveGate::IsEditableNote(WebCollectionRootID, -1, FolderItemID, WebCollectionItemID));
    EXPECT_FALSE(TreeSaveGate::IsEditableNote(TrashRootID, -1, FolderItemID, WebCollectionItemID));
}

void TestWebCollectionCtrlUpPersistsEditsAndClearsDirtyMarker() {
    FakeAppHarness app;
    app.nodes = {
        { 1, WebCollectionRootID, WebCollectionItemID, 101, 0, "Web Note A" },
        { 2, WebCollectionRootID, WebCollectionItemID, 102, 0, "Web Note B" },
    };
    app.dbNoteContent[101] = "Old A";
    app.dbNoteContent[102] = "Old B";

    app.SelectIndex(1);
    app.EditCurrentNote("Updated Web Note B");
    EXPECT_EQ(app.nodes[1].label, "Web Note B*");

    EXPECT_TRUE(app.HandleCtrlArrowSwap(-1));
    EXPECT_EQ(app.selectedIndex, 0u);
    EXPECT_EQ(app.nodes[0].pathId, 2);
    EXPECT_EQ(app.dbNoteContent[102], "Updated Web Note B");
    EXPECT_EQ(app.editorText, "Updated Web Note B");
    EXPECT_EQ(app.nodes[0].label, "Web Note B");
    EXPECT_FALSE(app.editorModified);
    EXPECT_EQ(app.dbWriteCount, 1);
    EXPECT_TRUE(app.statusText.empty());
}

void TestFolderAndWebCollectionCleanFastPathAvoidsDiskWrites() {
    FakeAppHarness app;
    app.nodes = {
        { 1, FolderRootID, FolderItemID, 201, 0, "Note 1" },
        { 2, FolderRootID, FolderItemID, 202, 0, "Note 2" },
    };
    app.dbNoteContent[201] = "Content 1";
    app.dbNoteContent[202] = "Content 2";

    app.SelectIndex(1);
    EXPECT_TRUE(app.HandleCtrlArrowSwap(-1));
    EXPECT_EQ(app.dbWriteCount, 0);
    EXPECT_EQ(app.nodes[0].pathId, 2);
    EXPECT_EQ(app.editorText, "Content 2");
}

void TestSaveFailureAbortsSwapMoveSelectionAndLock() {
    for (int itemType : { FolderItemID, WebCollectionItemID }) {
        FakeAppHarness app;
        const int rootId = (itemType == FolderItemID) ? FolderRootID : WebCollectionRootID;
        app.nodes = {
            { 10, rootId, itemType, 301, 0, "First" },
            { 11, rootId, itemType, 302, 0, "Second" },
            { 12, rootId, itemType, 303, 0, "Third" },
        };
        app.dbNoteContent[301] = "Initial 1";
        app.dbNoteContent[302] = "Initial 2";
        app.dbNoteContent[303] = "Initial 3";

        app.SelectIndex(1);
        app.EditCurrentNote("Unsaved edits that must not be lost");
        app.rejectDbWrites = true;

        // 1. Ctrl+Up aborts
        app.statusText.clear();
        EXPECT_FALSE(app.HandleCtrlArrowSwap(-1));
        EXPECT_EQ(app.selectedIndex, 1u);
        EXPECT_EQ(app.nodes[1].pathId, 11);
        EXPECT_EQ(app.nodes[1].label, "Second*");
        EXPECT_EQ(app.editorText, "Unsaved edits that must not be lost");
        EXPECT_TRUE(app.editorModified);
        EXPECT_FALSE(app.statusText.empty());

        // 2. Ctrl+Down aborts
        app.statusText.clear();
        EXPECT_FALSE(app.HandleCtrlArrowSwap(1));
        EXPECT_EQ(app.selectedIndex, 1u);
        EXPECT_EQ(app.nodes[1].pathId, 11);
        EXPECT_EQ(app.nodes[1].label, "Second*");
        EXPECT_EQ(app.editorText, "Unsaved edits that must not be lost");
        EXPECT_TRUE(app.editorModified);
        EXPECT_FALSE(app.statusText.empty());

        // 3. Drag-and-drop / TreeMoveItem aborts
        app.statusText.clear();
        EXPECT_FALSE(app.HandleTreeMoveItem(1, TrashRootID));
        EXPECT_EQ(app.nodes[1].parentId, rootId);
        EXPECT_EQ(app.nodes[1].label, "Second*");
        EXPECT_EQ(app.editorText, "Unsaved edits that must not be lost");
        EXPECT_TRUE(app.editorModified);
        EXPECT_FALSE(app.statusText.empty());

        // 4. Selection change vetoes and preserves m_currentNoteID for retry
        app.statusText.clear();
        EXPECT_FALSE(app.HandleSelectionChange(0));
        EXPECT_EQ(app.selectedIndex, 1u);
        EXPECT_EQ(app.currentNoteId, 302);
        EXPECT_EQ(app.nodes[1].label, "Second*");
        EXPECT_EQ(app.editorText, "Unsaved edits that must not be lost");
        EXPECT_TRUE(app.editorModified);
        EXPECT_FALSE(app.statusText.empty());

        // 5. Locking icon style aborts without setting read-only or changing icon
        app.statusText.clear();
        EXPECT_FALSE(app.HandleLockIconStyle(1));
        EXPECT_FALSE(app.editorReadOnly);
        EXPECT_EQ(app.nodes[1].stateIcon, 0);
        EXPECT_EQ(app.nodes[1].label, "Second*");
        EXPECT_EQ(app.editorText, "Unsaved edits that must not be lost");
        EXPECT_TRUE(app.editorModified);
        EXPECT_FALSE(app.statusText.empty());

        // 6. Once DB recovers, Ctrl+S retry still targets preserved m_currentNoteID and clears '*'
        app.rejectDbWrites = false;
        EXPECT_TRUE(app.SaveNoteContent(app.currentNoteId));
        EXPECT_EQ(app.dbNoteContent[302], "Unsaved edits that must not be lost");
        EXPECT_EQ(app.nodes[1].label, "Second");
        EXPECT_FALSE(app.editorModified);

        // 7. Locking now succeeds cleanly
        EXPECT_TRUE(app.HandleLockIconStyle(1));
        EXPECT_TRUE(app.editorReadOnly);
        EXPECT_EQ(app.nodes[1].stateIcon & 0x0F, 7);
    }
}

void TestNonEditableItemsBypassSaveGate() {
    int saveCalls = 0;
    int abortCalls = 0;
    auto saveFn = [&](int) {
        ++saveCalls;
        return false;
    };
    auto abortFn = [&]() {
        ++abortCalls;
    };

    // Trash note with valid noteId still bypasses save gate
    EXPECT_TRUE(TreeSaveGate::EnsureSavedBeforeMutation(
        TrashItemID, 99, FolderItemID, WebCollectionItemID, saveFn, abortFn));
    // Folder with noteId == -1 bypasses save gate
    EXPECT_TRUE(TreeSaveGate::EnsureSavedBeforeMutation(
        FolderItemID, -1, FolderItemID, WebCollectionItemID, saveFn, abortFn));

    EXPECT_EQ(saveCalls, 0);
    EXPECT_EQ(abortCalls, 0);
}

} // namespace

int main() {
    TestEditableNoteEligibility();
    TestWebCollectionCtrlUpPersistsEditsAndClearsDirtyMarker();
    TestFolderAndWebCollectionCleanFastPathAvoidsDiskWrites();
    TestSaveFailureAbortsSwapMoveSelectionAndLock();
    TestNonEditableItemsBypassSaveGate();

    if (g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All tree_save_gate_tests passed!\n";
    return EXIT_SUCCESS;
}
