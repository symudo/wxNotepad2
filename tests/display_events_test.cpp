#include "events.h"

#include <cstdlib>
#include <iostream>
#include <memory>
#include <queue>
#include <string>
#include <utility>
#include <vector>

wxDEFINE_EVENT(EVT_SHOW_NOTE_CONTENT, ShowNoteContentEvent);
wxDEFINE_EVENT(EVT_SHOW_FOLDER_CONTENT, ShowFolderContentEvent);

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

// Mirrors the generation + shutdown guard logic in MainFrame::OnShowNoteContent
// and MyCardViewPanel::OnShowFolderContent against real ShowNoteContentEvent /
// ShowFolderContentEvent instances queued via Clone().
struct MockDisplayController {
    static constexpr int FolderItemID = -17;
    static constexpr int WebCollectionItemID = -15;

    uint64_t selectionGeneration = 0;
    bool exiting = false;
    bool frameBeingDeleted = false;
    bool panelBeingDeleted = false;
    bool hasTree = true;
    bool hasScintilla = true;

    int currentNoteID = -1;
    std::string loadedContent;
    int loadedIndicatorState = 0;
    std::vector<uint32_t> loadedStyles;
    int touchAccessCount = 0;
    int noteLoadCount = 0;

    std::vector<CardData> loadedCards;
    int cardLoadCount = 0;

    std::queue<std::unique_ptr<wxEvent>> pendingQueue;

    uint64_t AdvanceGeneration() { return ++selectionGeneration; }

    void PostEvent(const wxEvent& evt) {
        pendingQueue.emplace(evt.Clone());
    }

    void HandleNoteEvent(ShowNoteContentEvent& event) {
        if (exiting || frameBeingDeleted || !hasTree || !hasScintilla) {
            return;
        }
        if (event.GetGeneration() != selectionGeneration) {
            return;
        }
        auto payload = event.GetPayload();
        if (!payload) {
            return;
        }
        currentNoteID = -1;
        loadedContent = payload->content;
        loadedIndicatorState = payload->indicatorState;
        loadedStyles = payload->styleData;
        ++noteLoadCount;
        if (!payload->isFolder && payload->noteID != -1 &&
            (payload->itemType == FolderItemID || payload->itemType == WebCollectionItemID)) {
            currentNoteID = payload->noteID;
            ++touchAccessCount;
        }
    }

    void HandleFolderEvent(ShowFolderContentEvent& event) {
        if (panelBeingDeleted) {
            return;
        }
        if (exiting || frameBeingDeleted || !hasTree) {
            return;
        }
        if (event.GetGeneration() != selectionGeneration) {
            return;
        }
        const auto& cards = event.GetCards();
        if (!cards) {
            return;
        }
        loadedCards = *cards;
        ++cardLoadCount;
    }

    void PumpAll() {
        while (!pendingQueue.empty()) {
            std::unique_ptr<wxEvent> evt = std::move(pendingQueue.front());
            pendingQueue.pop();
            if (evt->GetEventType() == EVT_SHOW_NOTE_CONTENT) {
                HandleNoteEvent(static_cast<ShowNoteContentEvent&>(*evt));
            } else if (evt->GetEventType() == EVT_SHOW_FOLDER_CONTENT) {
                HandleFolderEvent(static_cast<ShowFolderContentEvent&>(*evt));
            }
        }
    }

    void DropAllUnread() {
        while (!pendingQueue.empty()) {
            pendingQueue.pop();
        }
    }
};

void TestShowNoteContentEventCloneAndRAII() {
    std::weak_ptr<NoteContentPayload> weakPayload;
    {
        auto payload = std::make_shared<NoteContentPayload>();
        payload->generation = 42;
        payload->noteID = 101;
        payload->itemType = MockDisplayController::FolderItemID;
        payload->isFolder = false;
        payload->indicatorState = 6;
        payload->content = "Note body text";
        payload->styleData = { 1u, 2u, 3u, 4u };
        weakPayload = payload;

        ShowNoteContentEvent original(EVT_SHOW_NOTE_CONTENT, 7, std::move(payload));
        EXPECT_EQ(original.GetId(), 7);
        EXPECT_EQ(original.GetEventType(), static_cast<wxEventType>(EVT_SHOW_NOTE_CONTENT));
        EXPECT_EQ(original.GetGeneration(), 42u);
        EXPECT_EQ(original.GetNoteID(), 101);
        EXPECT_EQ(original.GetItemType(), MockDisplayController::FolderItemID);
        EXPECT_FALSE(original.IsFolder());
        EXPECT_EQ(original.GetIndicatorState(), 6);
        EXPECT_EQ(weakPayload.use_count(), 1);

        std::unique_ptr<wxEvent> cloned(original.Clone());
        auto* clonedNote = dynamic_cast<ShowNoteContentEvent*>(cloned.get());
        EXPECT_TRUE(clonedNote != nullptr);
        EXPECT_EQ(weakPayload.use_count(), 2);
        EXPECT_EQ(clonedNote->GetGeneration(), 42u);
        EXPECT_EQ(clonedNote->GetNoteID(), 101);
        EXPECT_EQ(clonedNote->GetPayload()->content, "Note body text");
        EXPECT_EQ(clonedNote->GetPayload()->styleData.size(), 4u);
    }
    // Both original and cloned events destroyed -> payload must be freed with zero leaks.
    EXPECT_TRUE(weakPayload.expired());
}

void TestShowFolderContentEventCloneAndRAII() {
    std::weak_ptr<std::vector<CardData>> weakCards;
    {
        auto cards = std::make_shared<std::vector<CardData>>();
        cards->push_back(CardData{ 1, "Note A", "Tag1", "2026-01-01", "Preview A", 10, wxTreeItemId(), 55 });
        cards->push_back(CardData{ 0, "Folder B", "", "", "Child 1", 11, wxTreeItemId(), -1 });
        weakCards = cards;

        ShowFolderContentEvent original(EVT_SHOW_FOLDER_CONTENT, 9, 99, std::move(cards));
        EXPECT_EQ(original.GetId(), 9);
        EXPECT_EQ(original.GetEventType(), static_cast<wxEventType>(EVT_SHOW_FOLDER_CONTENT));
        EXPECT_EQ(original.GetGeneration(), 99u);
        EXPECT_EQ(weakCards.use_count(), 1);

        std::unique_ptr<wxEvent> cloned(original.Clone());
        auto* clonedFolder = dynamic_cast<ShowFolderContentEvent*>(cloned.get());
        EXPECT_TRUE(clonedFolder != nullptr);
        EXPECT_EQ(weakCards.use_count(), 2);
        EXPECT_EQ(clonedFolder->GetGeneration(), 99u);
        EXPECT_EQ(clonedFolder->GetCards()->size(), 2u);
        EXPECT_EQ((*clonedFolder->GetCards())[0].name, "Note A");
    }
    EXPECT_TRUE(weakCards.expired());
}

void TestRapidNavigationDropsStaleEvents() {
    MockDisplayController ctrl;

    // Rapidly navigate Note 1 -> Note 2 -> Note 3 before message loop pumps.
    for (int i = 1; i <= 3; ++i) {
        const uint64_t gen = ctrl.AdvanceGeneration();
        auto payload = std::make_shared<NoteContentPayload>();
        payload->generation = gen;
        payload->noteID = 100 + i;
        payload->itemType = MockDisplayController::FolderItemID;
        payload->isFolder = false;
        payload->indicatorState = i << 1;
        payload->content = "Content " + std::to_string(i);
        payload->styleData = { static_cast<uint32_t>(i) };
        ShowNoteContentEvent evt(EVT_SHOW_NOTE_CONTENT, 1, std::move(payload));
        ctrl.PostEvent(evt);
    }

    ctrl.PumpAll();

    // Only the final note (Note 3) should be loaded; stale events must not overwrite state.
    EXPECT_EQ(ctrl.noteLoadCount, 1);
    EXPECT_EQ(ctrl.touchAccessCount, 1);
    EXPECT_EQ(ctrl.currentNoteID, 103);
    EXPECT_EQ(ctrl.loadedContent, "Content 3");
    EXPECT_EQ(ctrl.loadedIndicatorState, 6);
    EXPECT_EQ(ctrl.loadedStyles.size(), 1u);
    EXPECT_EQ(ctrl.loadedStyles[0], 3u);
}

void TestItemDeletionInvalidatesQueuedNoteAndFolderEvents() {
    MockDisplayController ctrl;

    const uint64_t genNote = ctrl.AdvanceGeneration();
    auto notePayload = std::make_shared<NoteContentPayload>();
    notePayload->generation = genNote;
    notePayload->noteID = 201;
    notePayload->itemType = MockDisplayController::FolderItemID;
    notePayload->content = "Deleted note";
    ctrl.PostEvent(ShowNoteContentEvent(EVT_SHOW_NOTE_CONTENT, 1, std::move(notePayload)));

    // Simulate item deletion advancing selection generation before delivery.
    ctrl.AdvanceGeneration();
    ctrl.PumpAll();

    EXPECT_EQ(ctrl.noteLoadCount, 0);
    EXPECT_EQ(ctrl.touchAccessCount, 0);
    EXPECT_EQ(ctrl.currentNoteID, -1);

    // Simulate folder selection followed by Empty Recycle Bin advancing generation and posting empty list.
    const uint64_t genOldFolder = ctrl.AdvanceGeneration();
    auto oldCards = std::make_shared<std::vector<CardData>>();
    oldCards->push_back(CardData{ 1, "Trashed Note", "", "", "preview", 5, wxTreeItemId(), 50 });
    ctrl.PostEvent(ShowFolderContentEvent(EVT_SHOW_FOLDER_CONTENT, 1, genOldFolder, std::move(oldCards)));

    ctrl.AdvanceGeneration(); // before DeleteChildren
    const uint64_t genEmpty = ctrl.AdvanceGeneration(); // before posting empty list
    ctrl.PostEvent(ShowFolderContentEvent(EVT_SHOW_FOLDER_CONTENT, 1, genEmpty, std::make_shared<std::vector<CardData>>()));

    ctrl.PumpAll();
    EXPECT_EQ(ctrl.cardLoadCount, 1);
    EXPECT_EQ(ctrl.loadedCards.size(), 0u);
}

void TestShutdownAndUnreadQueueDestructionLeakFree() {
    MockDisplayController ctrl;
    std::weak_ptr<NoteContentPayload> weakNote;
    std::weak_ptr<std::vector<CardData>> weakCards;

    {
        const uint64_t g1 = ctrl.AdvanceGeneration();
        auto notePayload = std::make_shared<NoteContentPayload>();
        notePayload->generation = g1;
        notePayload->noteID = 301;
        notePayload->itemType = MockDisplayController::FolderItemID;
        notePayload->content = "Pending note on close";
        notePayload->styleData = { 10u, 20u };
        weakNote = notePayload;
        ctrl.PostEvent(ShowNoteContentEvent(EVT_SHOW_NOTE_CONTENT, 1, std::move(notePayload)));

        const uint64_t g2 = ctrl.AdvanceGeneration();
        auto cards = std::make_shared<std::vector<CardData>>();
        cards->push_back(CardData{ 1, "Pending Card", "", "", "body", 9, wxTreeItemId(), 90 });
        weakCards = cards;
        ctrl.PostEvent(ShowFolderContentEvent(EVT_SHOW_FOLDER_CONTENT, 1, g2, std::move(cards)));
    }

    EXPECT_FALSE(weakNote.expired());
    EXPECT_FALSE(weakCards.expired());

    // Case 1: Delivered during m_exiting -> ignored, payloads freed.
    ctrl.exiting = true;
    ctrl.PumpAll();
    EXPECT_EQ(ctrl.noteLoadCount, 0);
    EXPECT_EQ(ctrl.cardLoadCount, 0);
    EXPECT_TRUE(weakNote.expired());
    EXPECT_TRUE(weakCards.expired());

    // Case 2: Discarded unread on window destruction -> payloads freed with zero leaks.
    ctrl.exiting = false;
    {
        const uint64_t g3 = ctrl.AdvanceGeneration();
        auto notePayload = std::make_shared<NoteContentPayload>();
        notePayload->generation = g3;
        notePayload->styleData = { 7u, 8u, 9u };
        weakNote = notePayload;
        ctrl.PostEvent(ShowNoteContentEvent(EVT_SHOW_NOTE_CONTENT, 1, std::move(notePayload)));

        const uint64_t g4 = ctrl.AdvanceGeneration();
        auto cards = std::make_shared<std::vector<CardData>>();
        cards->push_back(CardData{ 0, "Unread Folder", "", "", "", 12, wxTreeItemId(), -1 });
        weakCards = cards;
        ctrl.PostEvent(ShowFolderContentEvent(EVT_SHOW_FOLDER_CONTENT, 1, g4, std::move(cards)));
    }

    ctrl.DropAllUnread();
    EXPECT_TRUE(weakNote.expired());
    EXPECT_TRUE(weakCards.expired());
}

} // namespace

int main() {
    TestShowNoteContentEventCloneAndRAII();
    TestShowFolderContentEventCloneAndRAII();
    TestRapidNavigationDropsStaleEvents();
    TestItemDeletionInvalidatesQueuedNoteAndFolderEvents();
    TestShutdownAndUnreadQueueDestructionLeakFree();

    if (g_failures > 0) {
        std::cerr << g_failures << " display_events_test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All display_events_test assertions passed.\n";
    return EXIT_SUCCESS;
}
