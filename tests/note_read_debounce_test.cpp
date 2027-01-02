#include "../NoteReadHelper.h"
#include "../SQLdefs.h"

#include <sqlite3.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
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

template <typename T, typename U>
void ExpectEq(const T& actual, const U& expected, const char* expr, int line) {
    if (!(actual == expected)) {
        std::cerr << "[FAIL] line " << line << ": mismatch for " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT_TRUE(x) ExpectTrue((x), #x, __LINE__)
#define EXPECT_EQ(a, b) ExpectEq((a), (b), #a " == " #b, __LINE__)

struct SqlCounters {
    int selectCount = 0;
    int updateCount = 0;
    int otherCount = 0;

    void Reset() {
        selectCount = 0;
        updateCount = 0;
        otherCount = 0;
    }
};

int TraceCallback(unsigned reason, void* ctx, void* p, void* x) {
    (void)p;
    if (reason != SQLITE_TRACE_STMT || !ctx || !x) {
        return 0;
    }
    auto* counters = static_cast<SqlCounters*>(ctx);
    const char* sql = static_cast<const char*>(x);
    while (*sql == ' ' || *sql == '\t' || *sql == '\r' || *sql == '\n') {
        ++sql;
    }
    auto startsWithCI = [](const char* text, const char* prefix) {
        while (*prefix) {
            char a = *text;
            char b = *prefix;
            if (a >= 'a' && a <= 'z') a = static_cast<char>(a - 'a' + 'A');
            if (b >= 'a' && b <= 'z') b = static_cast<char>(b - 'a' + 'A');
            if (a != b) return false;
            ++text;
            ++prefix;
        }
        return true;
    };
    if (startsWithCI(sql, "SELECT")) {
        ++counters->selectCount;
    } else if (startsWithCI(sql, "UPDATE")) {
        ++counters->updateCount;
    } else {
        ++counters->otherCount;
    }
    return 0;
}

bool ExecSql(sqlite3* db, const char* sql) {
    char* err = nullptr;
    int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::cerr << "SQLite error: " << (err ? err : sqlite3_errmsg(db)) << "\nSQL: " << sql << "\n";
        sqlite3_free(err);
        return false;
    }
    return true;
}

sqlite3* OpenTestDatabase(const std::string& path) {
    sqlite3* db = nullptr;
    if (sqlite3_open(path.c_str(), &db) != SQLITE_OK) {
        std::cerr << "Failed to open SQLite DB: " << (db ? sqlite3_errmsg(db) : "null") << "\n";
        if (db) sqlite3_close(db);
        return nullptr;
    }
    // Mirror App.cpp:135-172 database initialization (excluding custom FTS5 char tokenizer).
    if (!ExecSql(db, "PRAGMA foreign_keys = ON;") ||
        !ExecSql(db, "PRAGMA journal_mode = WAL;") ||
        !ExecSql(db, "PRAGMA synchronous = NORMAL;") ||
        !ExecSql(db, "PRAGMA cache_size = -16384;") ||
        !ExecSql(db, "PRAGMA temp_store = MEMORY;")) {
        sqlite3_close(db);
        return nullptr;
    }

    const std::string schemaSql =
        std::string("BEGIN TRANSACTION;") +
        SQLITE_CREATE_TABLE_PATHS +
        SQLITE_CREATE_TABLE_NOTES +
        SQLITE_CREATE_TABLE_NOTE_REVISIONS +
        SQLITE_CREATE_TABLE_TAGS +
        SQLITE_CREATE_TABLE_PATHS_TAGS +
        "COMMIT;";
    if (!ExecSql(db, schemaSql.c_str()) ||
        !ExecSql(db, "ALTER TABLE NOTES ADD COLUMN URL TEXT;") ||
        !ExecSql(db, "CREATE INDEX IF NOT EXISTS IDX_NOTES_URL ON NOTES(URL);") ||
        !ExecSql(db, SQLITE_CREATE_CORE_INDEXES)) {
        sqlite3_close(db);
        return nullptr;
    }
    return db;
}

std::vector<unsigned char> BuildV2StyleBlob(const std::vector<uint32_t>& styles) {
    int32_t magic = NoteReadHelper::kStyleBlobV2Magic;
    int32_t count = static_cast<int32_t>(styles.size());
    std::vector<unsigned char> buf(sizeof(int32_t) * 2 + styles.size() * sizeof(uint32_t));
    std::memcpy(buf.data(), &magic, sizeof(int32_t));
    std::memcpy(buf.data() + sizeof(int32_t), &count, sizeof(int32_t));
    if (!styles.empty()) {
        std::memcpy(buf.data() + sizeof(int32_t) * 2, styles.data(), styles.size() * sizeof(uint32_t));
    }
    return buf;
}

std::vector<unsigned char> BuildV1StyleBlob(const std::vector<std::pair<int, int>>& entries) {
    int32_t count = static_cast<int32_t>(entries.size());
    std::vector<unsigned char> buf(sizeof(int32_t) + entries.size() * sizeof(uint16_t));
    std::memcpy(buf.data(), &count, sizeof(int32_t));
    for (size_t i = 0; i < entries.size(); ++i) {
        int style = entries[i].first;
        int pos = entries[i].second;
        int mapped = (style == 0) ? 0 : (style - 39);
        uint16_t encoded = static_cast<uint16_t>(((mapped & 0x0F) << 12) | (pos & 0x0FFF));
        std::memcpy(buf.data() + sizeof(int32_t) + i * sizeof(uint16_t), &encoded, sizeof(uint16_t));
    }
    return buf;
}

int InsertTag(sqlite3* db, const std::string& tagName) {
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, "INSERT INTO TAGS (TAG_NAME) VALUES (?);", -1, &stmt, nullptr) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_text(stmt, 1, tagName.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) return -1;
    return static_cast<int>(sqlite3_last_insert_rowid(db));
}

struct InsertedNote {
    int pathID = -1;
    int noteID = -1;
};

InsertedNote InsertNote(
    sqlite3* db,
    const std::string& name,
    const std::string& content,
    const std::vector<unsigned char>& styleBlob,
    const std::string& createTimeUtc,
    const std::string& accessTimeUtc,
    const std::string& url,
    const std::vector<int>& tagIds,
    int parentID = -2) {
    InsertedNote out;

    sqlite3_stmt* pathStmt = nullptr;
    if (sqlite3_prepare_v2(
            db,
            "INSERT INTO PATHS (NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) "
            "VALUES (?, ?, 0, 0, 0, -1, 0);",
            -1, &pathStmt, nullptr) != SQLITE_OK) {
        return out;
    }
    sqlite3_bind_text(pathStmt, 1, name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(pathStmt, 2, parentID);
    if (sqlite3_step(pathStmt) == SQLITE_DONE) {
        out.pathID = static_cast<int>(sqlite3_last_insert_rowid(db));
    }
    sqlite3_finalize(pathStmt);
    if (out.pathID <= 0) return out;

    sqlite3_stmt* noteStmt = nullptr;
    if (sqlite3_prepare_v2(
            db,
            "INSERT INTO NOTES (PATH_ID, CONTENT, STYLEDATA, CREATE_TIME, MODIFY_TIME, ACCESS_TIME, URL) "
            "VALUES (?, ?, ?, ?, ?, ?, ?);",
            -1, &noteStmt, nullptr) != SQLITE_OK) {
        return out;
    }
    sqlite3_bind_int(noteStmt, 1, out.pathID);
    sqlite3_bind_text(noteStmt, 2, content.c_str(), static_cast<int>(content.size()), SQLITE_TRANSIENT);
    if (styleBlob.empty()) {
        sqlite3_bind_null(noteStmt, 3);
    } else {
        sqlite3_bind_blob(noteStmt, 3, styleBlob.data(), static_cast<int>(styleBlob.size()), SQLITE_TRANSIENT);
    }
    sqlite3_bind_text(noteStmt, 4, createTimeUtc.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(noteStmt, 5, createTimeUtc.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(noteStmt, 6, accessTimeUtc.c_str(), -1, SQLITE_TRANSIENT);
    if (url.empty()) {
        sqlite3_bind_null(noteStmt, 7);
    } else {
        sqlite3_bind_text(noteStmt, 7, url.c_str(), -1, SQLITE_TRANSIENT);
    }
    if (sqlite3_step(noteStmt) == SQLITE_DONE) {
        out.noteID = static_cast<int>(sqlite3_last_insert_rowid(db));
    }
    sqlite3_finalize(noteStmt);
    if (out.noteID <= 0) return out;

    sqlite3_stmt* linkStmt = nullptr;
    if (sqlite3_prepare_v2(db, "UPDATE PATHS SET NOTE_ID = ? WHERE ID = ?;", -1, &linkStmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_int(linkStmt, 1, out.noteID);
        sqlite3_bind_int(linkStmt, 2, out.pathID);
        sqlite3_step(linkStmt);
        sqlite3_finalize(linkStmt);
    }

    for (int tagId : tagIds) {
        sqlite3_stmt* ptStmt = nullptr;
        if (sqlite3_prepare_v2(db, "INSERT INTO PATHS_TAGS (PATH_ID, TAG_ID) VALUES (?, ?);", -1, &ptStmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int(ptStmt, 1, out.pathID);
            sqlite3_bind_int(ptStmt, 2, tagId);
            sqlite3_step(ptStmt);
            sqlite3_finalize(ptStmt);
        }
    }
    return out;
}

std::string QueryAccessTime(sqlite3* db, int noteID) {
    sqlite3_stmt* stmt = nullptr;
    std::string result;
    if (sqlite3_prepare_v2(db, "SELECT ACCESS_TIME FROM NOTES WHERE ID = ?;", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, noteID);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            if (const unsigned char* col = sqlite3_column_text(stmt, 0)) {
                result.assign(reinterpret_cast<const char*>(col));
            }
        }
        sqlite3_finalize(stmt);
    }
    return result;
}

std::vector<int> QueryRecentAccessedPathIds(sqlite3* db, int limit) {
    std::vector<int> ids;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT NOTES.PATH_ID FROM NOTES "
        "JOIN PATHS ON NOTES.PATH_ID = PATHS.ID "
        "WHERE PATHS.TRASHED = 0 "
        "ORDER BY NOTES.ACCESS_TIME DESC LIMIT ?;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, limit);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            ids.push_back(sqlite3_column_int(stmt, 0));
        }
        sqlite3_finalize(stmt);
    }
    return ids;
}

void TestConsolidatedReadSingleStatement() {
    sqlite3* db = OpenTestDatabase(":memory:");
    EXPECT_TRUE(db != nullptr);
    if (!db) return;

    int tagWork = InsertTag(db, "Work");
    int tagUrgent = InsertTag(db, "Urgent");
    EXPECT_TRUE(tagWork > 0 && tagUrgent > 0);

    std::vector<uint32_t> expectedV2 = {
        NoteReadHelper::CompressStyleInfoV2(40, 0),
        NoteReadHelper::CompressStyleInfoV2(42, 18),
        NoteReadHelper::CompressStyleInfoV2(0, 64),
    };
    auto regularNote = InsertNote(
        db, "RegularNote", "Hello wxNotepad2!", BuildV2StyleBlob(expectedV2),
        "2026-06-15 10:20:30", "2020-01-01 00:00:00", "", { tagWork, tagUrgent });

    std::vector<std::pair<int, int>> v1Entries = { { 40, 5 }, { 43, 120 }, { 0, 200 } };
    auto legacyV1Note = InsertNote(
        db, "LegacyV1Note", "Legacy styled note", BuildV1StyleBlob(v1Entries),
        "2026-06-16 11:22:33", "2020-01-01 00:00:00", "", {});

    auto emptyNote = InsertNote(
        db, "EmptyNote", "", {}, "2026-06-17 08:00:00", "2020-01-01 00:00:00", "", {});

    auto webNote = InsertNote(
        db, "WebClipNote", "Clipped article body", BuildV2StyleBlob(expectedV2),
        "2026-06-18 12:34:56", "2020-01-01 00:00:00", "https://example.com/article", {}, -11);

    SqlCounters counters;
    sqlite3_trace_v2(db, SQLITE_TRACE_STMT, TraceCallback, &counters);

    // 1. Regular note: 1 SELECT, 0 UPDATE, exact tags/timestamp/content/V2 styles.
    {
        counters.Reset();
        NoteReadHelper::NoteRecord rec;
        EXPECT_TRUE(NoteReadHelper::LoadNoteRecord(db, regularNote.pathID, regularNote.noteID, rec));
        EXPECT_EQ(counters.selectCount, 1);
        EXPECT_EQ(counters.updateCount, 0);
        EXPECT_EQ(rec.contentUtf8, std::string("Hello wxNotepad2!"));
        EXPECT_EQ(rec.createTimeUtc, std::string("2026-06-15 10:20:30"));
        EXPECT_EQ(rec.tagsUtf8, std::string("Work, Urgent"));
        EXPECT_EQ(rec.styleData, expectedV2);
    }

    // 2. Legacy V1 style note with no tags: 1 SELECT, 0 UPDATE, "无标签" fallback, V1->V2 decode.
    {
        counters.Reset();
        NoteReadHelper::NoteRecord rec;
        EXPECT_TRUE(NoteReadHelper::LoadNoteRecord(db, legacyV1Note.pathID, legacyV1Note.noteID, rec));
        EXPECT_EQ(counters.selectCount, 1);
        EXPECT_EQ(counters.updateCount, 0);
        EXPECT_EQ(rec.contentUtf8, std::string("Legacy styled note"));
        EXPECT_EQ(rec.tagsUtf8, std::string(NoteReadHelper::kNoTagsFallbackUtf8));
        EXPECT_EQ(rec.styleData.size(), v1Entries.size());
        for (size_t i = 0; i < v1Entries.size(); ++i) {
            EXPECT_EQ(rec.styleData[i], NoteReadHelper::CompressStyleInfoV2(v1Entries[i].first, v1Entries[i].second));
        }
    }

    // 3. Empty note: 1 SELECT, 0 UPDATE, empty content/styles, "无标签" fallback.
    {
        counters.Reset();
        NoteReadHelper::NoteRecord rec;
        EXPECT_TRUE(NoteReadHelper::LoadNoteRecord(db, emptyNote.pathID, emptyNote.noteID, rec));
        EXPECT_EQ(counters.selectCount, 1);
        EXPECT_EQ(counters.updateCount, 0);
        EXPECT_TRUE(rec.contentUtf8.empty());
        EXPECT_TRUE(rec.styleData.empty());
        EXPECT_EQ(rec.tagsUtf8, std::string(NoteReadHelper::kNoTagsFallbackUtf8));
    }

    // 4. Web collection note: 1 SELECT, 0 UPDATE, URL + content + styles.
    {
        counters.Reset();
        NoteReadHelper::NoteRecord rec;
        EXPECT_TRUE(NoteReadHelper::LoadNoteRecord(db, webNote.pathID, webNote.noteID, rec));
        EXPECT_EQ(counters.selectCount, 1);
        EXPECT_EQ(counters.updateCount, 0);
        EXPECT_EQ(rec.urlUtf8, std::string("https://example.com/article"));
        EXPECT_EQ(rec.contentUtf8, std::string("Clipped article body"));
        EXPECT_EQ(rec.styleData, expectedV2);
    }

    sqlite3_close(db);
}

void TestAccessTimeDebouncingAndFlushing() {
    sqlite3* db = OpenTestDatabase(":memory:");
    EXPECT_TRUE(db != nullptr);
    if (!db) return;

    std::vector<InsertedNote> notes;
    for (int i = 0; i < 10; ++i) {
        notes.push_back(InsertNote(
            db, "Note" + std::to_string(i), "Body " + std::to_string(i), {},
            "2026-01-01 00:00:00", "2020-01-01 00:00:0" + std::to_string(i), "", {}));
    }

    SqlCounters counters;
    sqlite3_trace_v2(db, SQLITE_TRACE_STMT, TraceCallback, &counters);

    NoteReadHelper::AccessTimeDebouncer debouncer;

    // Step rapidly across 10 notes within debounce window: 10 SELECTs, 0 UPDATEs.
    counters.Reset();
    for (const auto& n : notes) {
        NoteReadHelper::NoteRecord rec;
        EXPECT_TRUE(NoteReadHelper::LoadNoteRecord(db, n.pathID, n.noteID, rec));
        debouncer.Schedule(n.noteID);
    }
    EXPECT_EQ(counters.selectCount, 10);
    EXPECT_EQ(counters.updateCount, 0);
    EXPECT_TRUE(debouncer.HasPending());
    EXPECT_EQ(debouncer.GetPendingNoteID(), notes.back().noteID);

    // Debounce timer fires once for the latest note only.
    EXPECT_TRUE(debouncer.Flush(db));
    EXPECT_EQ(counters.updateCount, 1);
    EXPECT_TRUE(!debouncer.HasPending());
    EXPECT_TRUE(QueryAccessTime(db, notes.back().noteID) > "2020-01-01 00:00:09");
    EXPECT_EQ(QueryAccessTime(db, notes[0].noteID), std::string("2020-01-01 00:00:00"));

    // Subsequent flush is a no-op (0 extra UPDATEs).
    EXPECT_TRUE(!debouncer.Flush(db));
    EXPECT_EQ(counters.updateCount, 1);

    // Flush before RecentAccessedID / GetRecentNotes(type=2) puts newly selected note on top.
    EXPECT_TRUE(ExecSql(db, "UPDATE NOTES SET ACCESS_TIME = '2020-01-01 00:00:00';"));
    counters.Reset();
    debouncer.Schedule(notes[3].noteID);
    EXPECT_EQ(counters.updateCount, 0);
    EXPECT_TRUE(debouncer.Flush(db));
    EXPECT_EQ(counters.updateCount, 1);
    auto recentIds = QueryRecentAccessedPathIds(db, 5);
    EXPECT_TRUE(!recentIds.empty());
    EXPECT_EQ(recentIds[0], notes[3].pathID);

    // SaveNoteContent clears pending access-time ID when saving the same note (avoiding duplicate UPDATE).
    counters.Reset();
    debouncer.Schedule(notes[5].noteID);
    EXPECT_TRUE(!debouncer.ClearIfMatches(notes[4].noteID)); // different note keeps pending
    EXPECT_EQ(debouncer.GetPendingNoteID(), notes[5].noteID);
    EXPECT_TRUE(debouncer.ClearIfMatches(notes[5].noteID));  // same note clears pending
    EXPECT_TRUE(!debouncer.HasPending());
    EXPECT_TRUE(!debouncer.Flush(db));
    EXPECT_EQ(counters.updateCount, 0);

    // Trashing / deleting a note within the debounce window cancels pending ACCESS_TIME write.
    counters.Reset();
    debouncer.Schedule(notes[6].noteID);
    EXPECT_TRUE(debouncer.ClearIfMatches(notes[6].noteID));
    EXPECT_TRUE(!debouncer.HasPending());
    EXPECT_TRUE(!debouncer.Flush(db));
    EXPECT_EQ(counters.updateCount, 0);
    EXPECT_EQ(QueryAccessTime(db, notes[6].noteID), std::string("2020-01-01 00:00:00"));

    // PersistStateBeforeExit / OnClose / wxEVT_ICONIZE flushes pending note.
    debouncer.Schedule(notes[7].noteID);
    EXPECT_TRUE(debouncer.Flush(db));
    EXPECT_EQ(counters.updateCount, 1);
    EXPECT_TRUE(QueryAccessTime(db, notes[7].noteID) > "2020-01-01 00:00:00");

    sqlite3_close(db);
}

std::string ReadWholeFile(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

void TestSourceRegressionGuards() {
#ifdef WXNOTEPAD2_SOURCE_DIR
    const std::filesystem::path root(WXNOTEPAD2_SOURCE_DIR);
    const std::string treeSrc = ReadWholeFile(root / "MyTreeCtrl.cpp");
    const std::string treePersistenceSrc = ReadWholeFile(root / "MyTreeCtrlPersistence.cpp");
    const std::string menusSrc = ReadWholeFile(root / "MyTreeCtrlMenus.cpp");
    const std::string dragDropSrc = ReadWholeFile(root / "MyTreeCtrlDragDrop.cpp");
    const std::string frameSrc = ReadWholeFile(root / "mainFrame.cpp");
    const std::string framePersistenceSrc = ReadWholeFile(root / "MainFramePersistence.cpp");
    EXPECT_TRUE(!treeSrc.empty());
    EXPECT_TRUE(!treePersistenceSrc.empty());
    EXPECT_TRUE(!menusSrc.empty());
    EXPECT_TRUE(!dragDropSrc.empty());
    EXPECT_TRUE(!frameSrc.empty());
    EXPECT_TRUE(!framePersistenceSrc.empty());

    // Extract MyTreeCtrl::OnSelChanged body up to TagsRootID case.
    auto selPos = treeSrc.find("void MyTreeCtrl::OnSelChanged(");
    auto tagsRootPos = treeSrc.find("case TagsRootID:", selPos);
    EXPECT_TRUE(selPos != std::string::npos && tagsRootPos != std::string::npos);
    if (selPos != std::string::npos && tagsRootPos != std::string::npos) {
        std::string selNoteBranch = treeSrc.substr(selPos, tagsRootPos - selPos);
        EXPECT_TRUE(selNoteBranch.find("LoadNoteForSelection(") != std::string::npos);
        EXPECT_TRUE(selNoteBranch.find("GetNoteTags(") == std::string::npos);
        EXPECT_TRUE(selNoteBranch.find("GetNoteTimestamp(") == std::string::npos);
        EXPECT_TRUE(selNoteBranch.find("GetNoteContent(") == std::string::npos);
        EXPECT_TRUE(selNoteBranch.find("GetWebNoteUrl(") == std::string::npos);
    }

    // Verify existing helpers remain intact in MyTreeCtrlPersistence.cpp for ExportNode / other callers.
    EXPECT_TRUE(treePersistenceSrc.find("bool MyTreeCtrl::LoadNoteForSelection(") != std::string::npos);
    EXPECT_TRUE(treePersistenceSrc.find("wxString MyTreeCtrl::GetNoteTags(") != std::string::npos);
    EXPECT_TRUE(treePersistenceSrc.find("wxString MyTreeCtrl::GetNoteTimestamp(") != std::string::npos);
    EXPECT_TRUE(treePersistenceSrc.find("wxString MyTreeCtrl::GetNoteContent(") != std::string::npos);
    EXPECT_TRUE(treePersistenceSrc.find("wxString MyTreeCtrl::GetWebNoteUrl(") != std::string::npos);

    // Verify FlushPendingAccessTime is called in RecentAccessedID (MyTreeCtrl.cpp) and GetRecentNotes (MyTreeCtrlPersistence.cpp).
    auto recentAccPos = treeSrc.find("itemType == RecentAccessedID");
    EXPECT_TRUE(recentAccPos != std::string::npos);
    if (recentAccPos != std::string::npos) {
        std::string recentBlock = treeSrc.substr(recentAccPos, 200);
        EXPECT_TRUE(recentBlock.find("FlushPendingAccessTime()") != std::string::npos);
    }
    auto getRecentPos = treePersistenceSrc.find("std::vector<int> MyTreeCtrl::GetRecentNotes(");
    EXPECT_TRUE(getRecentPos != std::string::npos);
    if (getRecentPos != std::string::npos) {
        std::string getRecentBlock = treePersistenceSrc.substr(getRecentPos, 250);
        EXPECT_TRUE(getRecentBlock.find("FlushPendingAccessTime()") != std::string::npos);
    }

    // Extract MainFrame::OnShowNoteContent body and verify it schedules debounce instead of sync TouchNoteAccessTime.
    auto showPos = framePersistenceSrc.find("void MainFrame::OnShowNoteContent(");
    auto nextFnPos = framePersistenceSrc.find("void MainFrame::OnNoteHistory(", showPos);
    EXPECT_TRUE(showPos != std::string::npos && nextFnPos != std::string::npos);
    if (showPos != std::string::npos && nextFnPos != std::string::npos) {
        std::string showBody = framePersistenceSrc.substr(showPos, nextFnPos - showPos);
        EXPECT_TRUE(showBody.find("ScheduleTouchNoteAccessTime(") != std::string::npos);
        EXPECT_TRUE(showBody.find("\n        TouchNoteAccessTime(") == std::string::npos);
    }

    // Verify PersistStateBeforeExit, OnClose, and SaveNoteContent hooks.
    auto persistPos = frameSrc.find("bool MainFrame::PersistStateBeforeExit(");
    EXPECT_TRUE(persistPos != std::string::npos);
    if (persistPos != std::string::npos) {
        std::string persistHead = frameSrc.substr(persistPos, 350);
        EXPECT_TRUE(persistHead.find("FlushPendingAccessTime()") != std::string::npos);
    }
    auto onClosePos = frameSrc.find("void MainFrame::OnClose(");
    EXPECT_TRUE(onClosePos != std::string::npos);
    if (onClosePos != std::string::npos) {
        std::string closeBody = frameSrc.substr(onClosePos, 350);
        EXPECT_TRUE(closeBody.find("FlushPendingAccessTime()") != std::string::npos);
    }
    auto iconizePos = frameSrc.find("Bind(wxEVT_ICONIZE,");
    EXPECT_TRUE(iconizePos != std::string::npos);
    if (iconizePos != std::string::npos) {
        std::string iconizeLine = frameSrc.substr(iconizePos, 250);
        EXPECT_TRUE(iconizeLine.find("FlushPendingAccessTime()") != std::string::npos);
    }
    auto savePos = framePersistenceSrc.find("bool MainFrame::SaveNoteContent(");
    auto schedPos = framePersistenceSrc.find("void MainFrame::ScheduleAutoSave(", savePos);
    EXPECT_TRUE(savePos != std::string::npos && schedPos != std::string::npos);
    if (savePos != std::string::npos && schedPos != std::string::npos) {
        std::string saveBody = framePersistenceSrc.substr(savePos, schedPos - savePos);
        EXPECT_TRUE(saveBody.find("CancelPendingAccessTime(noteID)") != std::string::npos);
    }
    auto cancelPos = framePersistenceSrc.find("void MainFrame::CancelPendingAccessTime(");
    EXPECT_TRUE(cancelPos != std::string::npos);
    if (cancelPos != std::string::npos) {
        std::string cancelBody = framePersistenceSrc.substr(cancelPos, 200);
        EXPECT_TRUE(cancelBody.find("m_accessTimeDebouncer.ClearIfMatches(noteID)") != std::string::npos);
    }

    // Verify deletion, recycle bin empty, and trash-move cancel pending ACCESS_TIME updates.
    auto deleteConfirmPos = menusSrc.find("void MyTreeCtrl::DeleteTrashedItemWithConfirm(");
    auto emptyBinPos = menusSrc.find("void MyTreeCtrl::OnEmptyRecycleBin(", deleteConfirmPos);
    EXPECT_TRUE(deleteConfirmPos != std::string::npos && emptyBinPos != std::string::npos);
    if (deleteConfirmPos != std::string::npos && emptyBinPos != std::string::npos) {
        std::string deleteConfirmBody = menusSrc.substr(deleteConfirmPos, emptyBinPos - deleteConfirmPos);
        EXPECT_TRUE(deleteConfirmBody.find("CancelPendingAccessTime(") != std::string::npos);
    }
    auto onDeletePos = menusSrc.find("void MyTreeCtrl::OnDeleteItem(", emptyBinPos);
    EXPECT_TRUE(emptyBinPos != std::string::npos && onDeletePos != std::string::npos);
    if (emptyBinPos != std::string::npos && onDeletePos != std::string::npos) {
        std::string emptyBinBody = menusSrc.substr(emptyBinPos, onDeletePos - emptyBinPos);
        EXPECT_TRUE(emptyBinBody.find("CancelPendingAccessTime(") != std::string::npos);
    }
    auto moveItemPos = dragDropSrc.find("wxTreeItemId MyTreeCtrl::TreeMoveItem(");
    EXPECT_TRUE(moveItemPos != std::string::npos);
    if (moveItemPos != std::string::npos) {
        std::string moveBody = dragDropSrc.substr(moveItemPos);
        EXPECT_TRUE(moveBody.find("CancelPendingAccessTime(") != std::string::npos);
    }
#endif
}

// Baseline (pre-optimization) 3-SELECT + 1-sync-UPDATE path mirroring original MyTreeCtrl + MainFrame.
void RunBaselineNoteSwitch(sqlite3* db, int pathID, int noteID) {
    // 1. GetNoteTags
    {
        sqlite3_stmt* stmt = nullptr;
        const char* sql =
            "SELECT T.TAG_NAME FROM PATHS_TAGS PT "
            "JOIN TAGS T ON PT.TAG_ID = T.ID WHERE PT.PATH_ID = ?;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int(stmt, 1, pathID);
            while (sqlite3_step(stmt) == SQLITE_ROW) {
                (void)sqlite3_column_text(stmt, 0);
            }
            sqlite3_finalize(stmt);
        }
    }
    // 2. GetNoteTimestamp
    {
        sqlite3_stmt* stmt = nullptr;
        const char* sql = "SELECT CREATE_TIME FROM NOTES WHERE ID = ?;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int(stmt, 1, noteID);
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                (void)sqlite3_column_text(stmt, 0);
            }
            sqlite3_finalize(stmt);
        }
    }
    // 3. GetNoteContent
    {
        sqlite3_stmt* stmt = nullptr;
        const char* sql = "SELECT CONTENT, STYLEDATA FROM NOTES WHERE ID = ?;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int(stmt, 1, noteID);
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                (void)sqlite3_column_text(stmt, 0);
                std::vector<uint32_t> styles;
                NoteReadHelper::DecodeStyleBlob(sqlite3_column_blob(stmt, 1), sqlite3_column_bytes(stmt, 1), styles);
            }
            sqlite3_finalize(stmt);
        }
    }
    // 4. Synchronous TouchNoteAccessTime
    NoteReadHelper::TouchNoteAccessTime(db, noteID);
}

void RunBeforeAfterBenchmark() {
    const std::filesystem::path benchDir = std::filesystem::temp_directory_path();
    const std::filesystem::path benchDbPath = benchDir / "wxnotepad2_note_switch_bench.db";
    const std::filesystem::path benchWalPath = benchDir / "wxnotepad2_note_switch_bench.db-wal";
    const std::filesystem::path benchShmPath = benchDir / "wxnotepad2_note_switch_bench.db-shm";
    const std::string dbPath = benchDbPath.string();
    std::error_code removeEc;
    std::filesystem::remove(benchDbPath, removeEc);
    std::filesystem::remove(benchWalPath, removeEc);
    std::filesystem::remove(benchShmPath, removeEc);

    sqlite3* db = OpenTestDatabase(dbPath);
    EXPECT_TRUE(db != nullptr);
    if (!db) return;

    std::vector<int> tagIds;
    for (int t = 0; t < 12; ++t) {
        tagIds.push_back(InsertTag(db, "Tag_" + std::to_string(t)));
    }

    std::vector<uint32_t> sampleStyles;
    for (int s = 0; s < 32; ++s) {
        sampleStyles.push_back(NoteReadHelper::CompressStyleInfoV2(40 + (s % 5), s * 32));
    }
    const auto styleBlob = BuildV2StyleBlob(sampleStyles);
    const std::string body(2048, 'A');

    constexpr int kTotalNotes = 500;
    constexpr int kRapidSwitches = 100;
    std::vector<InsertedNote> notes;
    notes.reserve(kTotalNotes);

    EXPECT_TRUE(ExecSql(db, "BEGIN TRANSACTION;"));
    for (int i = 0; i < kTotalNotes; ++i) {
        std::vector<int> noteTags = {
            tagIds[static_cast<size_t>(i % tagIds.size())],
            tagIds[static_cast<size_t>((i + 3) % tagIds.size())],
        };
        notes.push_back(InsertNote(
            db, "BenchNote_" + std::to_string(i), body, styleBlob,
            "2026-01-01 00:00:00", "2020-01-01 00:00:00", "", noteTags));
    }
    EXPECT_TRUE(ExecSql(db, "COMMIT;"));

    SqlCounters beforeCounters;
    sqlite3_trace_v2(db, SQLITE_TRACE_STMT, TraceCallback, &beforeCounters);
    auto beforeStart = std::chrono::steady_clock::now();
    for (int i = 0; i < kRapidSwitches; ++i) {
        const auto& n = notes[static_cast<size_t>(i * 5)];
        RunBaselineNoteSwitch(db, n.pathID, n.noteID);
    }
    auto beforeEnd = std::chrono::steady_clock::now();
    auto beforeUs = std::chrono::duration_cast<std::chrono::microseconds>(beforeEnd - beforeStart).count();

    SqlCounters afterCounters;
    sqlite3_trace_v2(db, SQLITE_TRACE_STMT, TraceCallback, &afterCounters);
    NoteReadHelper::AccessTimeDebouncer debouncer;
    NoteReadHelper::NoteRecord rec;
    auto afterStart = std::chrono::steady_clock::now();
    for (int i = 0; i < kRapidSwitches; ++i) {
        const auto& n = notes[static_cast<size_t>(i * 5)];
        EXPECT_TRUE(NoteReadHelper::LoadNoteRecord(db, n.pathID, n.noteID, rec));
        debouncer.Schedule(n.noteID);
    }
    EXPECT_TRUE(debouncer.Flush(db));
    auto afterEnd = std::chrono::steady_clock::now();
    auto afterUs = std::chrono::duration_cast<std::chrono::microseconds>(afterEnd - afterStart).count();

    std::cout << "\n=== 100 Rapid Note Switches Benchmark (500-note WAL SQLite DB) ===\n"
              << "Before: SELECT=" << beforeCounters.selectCount
              << ", UPDATE=" << beforeCounters.updateCount
              << ", elapsed=" << std::fixed << std::setprecision(2) << (beforeUs / 1000.0) << " ms"
              << " (avg " << (beforeUs / 1000.0 / kRapidSwitches) << " ms/switch)\n"
              << "After : SELECT=" << afterCounters.selectCount
              << ", UPDATE=" << afterCounters.updateCount
              << ", elapsed=" << std::fixed << std::setprecision(2) << (afterUs / 1000.0) << " ms"
              << " (avg " << (afterUs / 1000.0 / kRapidSwitches) << " ms/switch)\n"
              << "Speedup: " << std::fixed << std::setprecision(2)
              << (afterUs > 0 ? static_cast<double>(beforeUs) / static_cast<double>(afterUs) : 0.0) << "x\n";

    EXPECT_EQ(beforeCounters.selectCount, kRapidSwitches * 3);
    EXPECT_EQ(beforeCounters.updateCount, kRapidSwitches);
    EXPECT_EQ(afterCounters.selectCount, kRapidSwitches);
    EXPECT_EQ(afterCounters.updateCount, 1);
    EXPECT_TRUE(afterUs < beforeUs);

    sqlite3_close(db);
    std::filesystem::remove(benchDbPath, removeEc);
    std::filesystem::remove(benchWalPath, removeEc);
    std::filesystem::remove(benchShmPath, removeEc);
}

} // namespace

int main() {
    TestConsolidatedReadSingleStatement();
    TestAccessTimeDebouncingAndFlushing();
    TestSourceRegressionGuards();
    RunBeforeAfterBenchmark();

    if (g_failures > 0) {
        std::cerr << "\nFAILED with " << g_failures << " failure(s).\n";
        return 1;
    }
    std::cout << "\nAll note_read_debounce_test checks passed.\n";
    return 0;
}
