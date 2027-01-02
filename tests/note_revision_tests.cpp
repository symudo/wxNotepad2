#include "NoteRevisionManager.h"
#include "SQLdefs.h"

#include <sqlite3.h>
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

void ExecOrDie(sqlite3* db, const char* sql) {
    char* err = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::cerr << "SQLite error: " << (err ? err : sqlite3_errmsg(db)) << "\nSQL: " << sql << "\n";
        sqlite3_free(err);
        std::abort();
    }
}

int QueryInt(sqlite3* db, const char* sql) {
    sqlite3_stmt* stmt = nullptr;
    assert(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_ROW);
    int val = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return val;
}

std::string QueryNoteContent(sqlite3* db, int noteId) {
    sqlite3_stmt* stmt = nullptr;
    assert(sqlite3_prepare_v2(db, "SELECT CONTENT FROM NOTES WHERE ID = ?;", -1, &stmt, nullptr) == SQLITE_OK);
    sqlite3_bind_int(stmt, 1, noteId);
    assert(sqlite3_step(stmt) == SQLITE_ROW);
    std::string res = NoteRevision::ReadColumnText(stmt, 0);
    sqlite3_finalize(stmt);
    return res;
}

std::vector<unsigned char> QueryNoteStyle(sqlite3* db, int noteId) {
    sqlite3_stmt* stmt = nullptr;
    assert(sqlite3_prepare_v2(db, "SELECT STYLEDATA FROM NOTES WHERE ID = ?;", -1, &stmt, nullptr) == SQLITE_OK);
    sqlite3_bind_int(stmt, 1, noteId);
    assert(sqlite3_step(stmt) == SQLITE_ROW);
    std::vector<unsigned char> res = NoteRevision::ReadColumnBlob(stmt, 0);
    sqlite3_finalize(stmt);
    return res;
}

int CountFtsMatches(sqlite3* db, const char* query) {
    sqlite3_stmt* stmt = nullptr;
    assert(sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM NOTES_FTS WHERE NOTES_FTS MATCH ?;", -1, &stmt, nullptr) == SQLITE_OK);
    sqlite3_bind_text(stmt, 1, query, -1, SQLITE_TRANSIENT);
    assert(sqlite3_step(stmt) == SQLITE_ROW);
    int count = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return count;
}

// Simulates MainFrame::SaveNoteContent transaction: capture revision -> update NOTES -> commit.
bool SimulateSaveNoteInTx(
    sqlite3* db,
    int noteId,
    const std::string& newContent,
    const std::vector<unsigned char>& newStyle,
    bool forceRevision,
    const NoteRevision::RevisionConfig& cfg,
    const std::string& nowUtc) {
    ExecOrDie(db, "BEGIN TRANSACTION;");
    bool ok = true;
    bool captured = NoteRevision::MaybeCaptureRevisionInTx(
        db, noteId, newContent, newStyle, forceRevision, cfg, nowUtc, &ok);
    assert(ok);

    sqlite3_stmt* stmt = nullptr;
    assert(sqlite3_prepare_v2(
        db,
        "UPDATE NOTES SET CONTENT = ?, STYLEDATA = ?, MODIFY_TIME = CURRENT_TIMESTAMP, ACCESS_TIME = CURRENT_TIMESTAMP WHERE ID = ?;",
        -1,
        &stmt,
        nullptr) == SQLITE_OK);
    sqlite3_bind_text(stmt, 1, newContent.data(), static_cast<int>(newContent.size()), SQLITE_TRANSIENT);
    NoteRevision::BindBlobOrNull(stmt, 2, newStyle);
    sqlite3_bind_int(stmt, 3, noteId);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);

    ExecOrDie(db, "COMMIT;");
    return captured;
}

sqlite3* CreateTestDatabase() {
    sqlite3* db = nullptr;
    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);
    ExecOrDie(db, "PRAGMA foreign_keys = ON;");

    // Use standard unicode61 tokenizer for FTS5 in standalone tests while reusing the exact
    // table definitions, indexes, and triggers from SQLdefs.h.
    ExecOrDie(db, SQLITE_CREATE_TABLE_PATHS);
    ExecOrDie(db, SQLITE_CREATE_TABLE_NOTES);
    ExecOrDie(db, SQLITE_CREATE_TABLE_TAGS);
    ExecOrDie(db, SQLITE_CREATE_TABLE_PATHS_TAGS);
    ExecOrDie(db,
        "CREATE VIRTUAL TABLE IF NOT EXISTS NOTES_FTS USING fts5("
        "CONTENT, CONTENT='NOTES', CONTENT_ROWID='ID');");
    ExecOrDie(db, SQLITE_CREATE_TRIGGER_NOTES_AI);
    ExecOrDie(db, SQLITE_CREATE_TRIGGER_NOTES_AU);
    ExecOrDie(db, SQLITE_CREATE_TRIGGER_NOTES_AD);
    return db;
}

int InsertSampleNote(sqlite3* db, const std::string& title, const std::string& content, const std::vector<unsigned char>& style) {
    sqlite3_stmt* stmt = nullptr;
    assert(sqlite3_prepare_v2(
        db,
        "INSERT INTO PATHS (NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES (?, -2, 0, 0, 0, -1, 0);",
        -1,
        &stmt,
        nullptr) == SQLITE_OK);
    sqlite3_bind_text(stmt, 1, title.c_str(), -1, SQLITE_TRANSIENT);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
    const int pathId = static_cast<int>(sqlite3_last_insert_rowid(db));

    assert(sqlite3_prepare_v2(
        db,
        "INSERT INTO NOTES (PATH_ID, CONTENT, STYLEDATA) VALUES (?, ?, ?);",
        -1,
        &stmt,
        nullptr) == SQLITE_OK);
    sqlite3_bind_int(stmt, 1, pathId);
    sqlite3_bind_text(stmt, 2, content.data(), static_cast<int>(content.size()), SQLITE_TRANSIENT);
    NoteRevision::BindBlobOrNull(stmt, 3, style);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
    const int noteId = static_cast<int>(sqlite3_last_insert_rowid(db));

    assert(sqlite3_prepare_v2(db, "UPDATE PATHS SET NOTE_ID = ? WHERE ID = ?;", -1, &stmt, nullptr) == SQLITE_OK);
    sqlite3_bind_int(stmt, 1, noteId);
    sqlite3_bind_int(stmt, 2, pathId);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
    return noteId;
}

void TestIdempotentMigrationOnExistingDb() {
    sqlite3* db = CreateTestDatabase();
    const int noteId = InsertSampleNote(db, "ExistingNote", "Existing content stays intact", {});

    // Simulate opening an existing pre-revision database twice.
    for (int i = 0; i < 2; ++i) {
        ExecOrDie(db, SQLITE_CREATE_TABLE_NOTE_REVISIONS);
        ExecOrDie(db, SQLITE_CREATE_CORE_INDEXES);
    }

    assert(QueryInt(db, "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='NOTE_REVISIONS';") == 1);
    assert(QueryInt(db, "SELECT COUNT(*) FROM sqlite_master WHERE type='index' AND name='IDX_NOTE_REVISIONS_NOTE_TIME';") == 1);
    assert(QueryNoteContent(db, noteId) == "Existing content stays intact");

    sqlite3_close(db);
    std::cout << "[PASS] TestIdempotentMigrationOnExistingDb\n";
}

void TestThrottlingDuplicateSuppressionAndForceCapture() {
    sqlite3* db = CreateTestDatabase();
    ExecOrDie(db, SQLITE_CREATE_TABLE_NOTE_REVISIONS);
    ExecOrDie(db, SQLITE_CREATE_CORE_INDEXES);

    const int noteId = InsertSampleNote(db, "Note1", "Version 1", {});
    NoteRevision::RevisionConfig cfg;
    cfg.snapshotIntervalMinutes = 5;
    cfg.maxRevisionsPerNote = 50;
    cfg.retentionDays = 30;

    // 1. Idle save with identical content adds no snapshot.
    assert(!SimulateSaveNoteInTx(db, noteId, "Version 1", {}, false, cfg, "2026-12-30 10:00:00"));
    assert(NoteRevision::ListRevisions(db, noteId).empty());

    // 2. First content edit captures "Version 1".
    assert(SimulateSaveNoteInTx(db, noteId, "Version 2", {}, false, cfg, "2026-12-30 10:00:00"));
    assert(NoteRevision::ListRevisions(db, noteId).size() == 1);

    // 3. Rapid 1-second auto-save within throttle window does NOT create another revision.
    assert(!SimulateSaveNoteInTx(db, noteId, "Version 2b", {}, false, cfg, "2026-12-30 10:00:01"));
    assert(!SimulateSaveNoteInTx(db, noteId, "Version 2c", {}, false, cfg, "2026-12-30 10:04:59"));
    assert(NoteRevision::ListRevisions(db, noteId).size() == 1);

    // 4. After 5-minute throttle window elapses, captures "Version 2c".
    assert(SimulateSaveNoteInTx(db, noteId, "Version 3", {}, false, cfg, "2026-12-30 10:05:00"));
    assert(NoteRevision::ListRevisions(db, noteId).size() == 2);

    // 5. Note switch / close (forceRevision = true) captures immediately even within throttle window.
    assert(SimulateSaveNoteInTx(db, noteId, "Version 4", {}, true, cfg, "2026-12-30 10:05:10"));
    auto revs = NoteRevision::ListRevisions(db, noteId);
    assert(revs.size() == 3);

    // Verify newest-first ordering.
    NoteRevision::NoteRevisionRecord r0, r1, r2;
    assert(NoteRevision::GetRevisionById(db, revs[0].id, r0));
    assert(NoteRevision::GetRevisionById(db, revs[1].id, r1));
    assert(NoteRevision::GetRevisionById(db, revs[2].id, r2));
    assert(r0.content == "Version 3");
    assert(r1.content == "Version 2c");
    assert(r2.content == "Version 1");

    sqlite3_close(db);
    std::cout << "[PASS] TestThrottlingDuplicateSuppressionAndForceCapture\n";
}

void TestStylePreservationRestoreAndFtsSync() {
    sqlite3* db = CreateTestDatabase();
    ExecOrDie(db, SQLITE_CREATE_TABLE_NOTE_REVISIONS);
    ExecOrDie(db, SQLITE_CREATE_CORE_INDEXES);

    const std::vector<unsigned char> styleV1 = { 0xFE, 0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x20 };
    const std::vector<unsigned char> styleV2 = { 0xFE, 0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x00, 0x00, 0x42, 0x00, 0x00, 0x30 };

    const int noteId = InsertSampleNote(db, "StyledNote", "Original alpha paragraph", styleV1);
    assert(CountFtsMatches(db, "alpha") == 1);

    NoteRevision::RevisionConfig cfg;
    assert(SimulateSaveNoteInTx(db, noteId, "Accidental omega paste", styleV2, true, cfg, "2026-12-30 11:00:00"));
    assert(CountFtsMatches(db, "alpha") == 0);
    assert(CountFtsMatches(db, "omega") == 1);

    auto revsBeforeRestore = NoteRevision::ListRevisions(db, noteId);
    assert(revsBeforeRestore.size() == 1);
    const int64_t v1RevId = revsBeforeRestore[0].id;

    // Restore v1 while saving pre-restore safety snapshot of v2.
    NoteRevision::NoteRevisionRecord restored;
    assert(NoteRevision::RestoreRevision(
        db,
        noteId,
        v1RevId,
        "Accidental omega paste",
        styleV2,
        cfg,
        restored,
        "2026-12-30 11:02:00"));

    assert(restored.content == "Original alpha paragraph");
    assert(restored.styleData == styleV1);
    assert(QueryNoteContent(db, noteId) == "Original alpha paragraph");
    assert(QueryNoteStyle(db, noteId) == styleV1);

    // FTS5 must be immediately synchronized via TRIGGER_NOTES_AU.
    assert(CountFtsMatches(db, "alpha") == 1);
    assert(CountFtsMatches(db, "omega") == 0);

    // Pre-restore safety snapshot must exist as the newest revision and preserve styleV2.
    auto revsAfterRestore = NoteRevision::ListRevisions(db, noteId);
    assert(revsAfterRestore.size() == 2);
    NoteRevision::NoteRevisionRecord preRestoreSnap;
    assert(NoteRevision::GetRevisionById(db, revsAfterRestore[0].id, preRestoreSnap));
    assert(preRestoreSnap.content == "Accidental omega paste");
    assert(preRestoreSnap.styleData == styleV2);

    sqlite3_close(db);
    std::cout << "[PASS] TestStylePreservationRestoreAndFtsSync\n";
}

void TestCascadeDeleteFromPaths() {
    sqlite3* db = CreateTestDatabase();
    ExecOrDie(db, SQLITE_CREATE_TABLE_NOTE_REVISIONS);
    ExecOrDie(db, SQLITE_CREATE_CORE_INDEXES);

    const int noteId = InsertSampleNote(db, "TrashMe", "Initial text", {});
    NoteRevision::RevisionConfig cfg;
    assert(SimulateSaveNoteInTx(db, noteId, "Second text", {}, true, cfg, "2026-12-30 12:00:00"));
    assert(SimulateSaveNoteInTx(db, noteId, "Third text", {}, true, cfg, "2026-12-30 12:10:00"));
    assert(NoteRevision::ListRevisions(db, noteId).size() == 2);

    // Permanently deleting from PATHS (as Recycle Bin does) must cascade to NOTES and NOTE_REVISIONS.
    ExecOrDie(db, "DELETE FROM PATHS WHERE NAME = 'TrashMe';");
    assert(QueryInt(db, "SELECT COUNT(*) FROM NOTES;") == 0);
    assert(QueryInt(db, "SELECT COUNT(*) FROM NOTE_REVISIONS;") == 0);

    sqlite3_close(db);
    std::cout << "[PASS] TestCascadeDeleteFromPaths\n";
}

void TestRetentionPruningByCountAndAge() {
    sqlite3* db = CreateTestDatabase();
    ExecOrDie(db, SQLITE_CREATE_TABLE_NOTE_REVISIONS);
    ExecOrDie(db, SQLITE_CREATE_CORE_INDEXES);

    const int noteId = InsertSampleNote(db, "PruneNote", "v0", {});
    NoteRevision::RevisionConfig cfg;
    cfg.snapshotIntervalMinutes = 1;
    cfg.maxRevisionsPerNote = 3;
    cfg.retentionDays = 10;

    // Insert 5 revisions on day 0..4; count cap (3) must keep only the 3 newest.
    assert(SimulateSaveNoteInTx(db, noteId, "v1", {}, true, cfg, "2026-12-01 10:00:00"));
    assert(SimulateSaveNoteInTx(db, noteId, "v2", {}, true, cfg, "2026-12-02 10:00:00"));
    assert(SimulateSaveNoteInTx(db, noteId, "v3", {}, true, cfg, "2026-12-03 10:00:00"));
    assert(SimulateSaveNoteInTx(db, noteId, "v4", {}, true, cfg, "2026-12-04 10:00:00"));
    assert(SimulateSaveNoteInTx(db, noteId, "v5", {}, true, cfg, "2026-12-05 10:00:00"));

    auto revsAfterCountPrune = NoteRevision::ListRevisions(db, noteId);
    assert(revsAfterCountPrune.size() == 3);
    NoteRevision::NoteRevisionRecord newest, oldest;
    assert(NoteRevision::GetRevisionById(db, revsAfterCountPrune.front().id, newest));
    assert(NoteRevision::GetRevisionById(db, revsAfterCountPrune.back().id, oldest));
    assert(newest.content == "v4");
    assert(oldest.content == "v2");

    // Advance 20 days (> retentionDays=10) and save again: older revisions must be pruned by age.
    assert(SimulateSaveNoteInTx(db, noteId, "v6", {}, true, cfg, "2026-12-25 10:00:00"));
    auto revsAfterAgePrune = NoteRevision::ListRevisions(db, noteId);
    assert(revsAfterAgePrune.size() == 1);
    NoteRevision::NoteRevisionRecord remaining;
    assert(NoteRevision::GetRevisionById(db, revsAfterAgePrune[0].id, remaining));
    assert(remaining.content == "v5");

    sqlite3_close(db);
    std::cout << "[PASS] TestRetentionPruningByCountAndAge\n";
}

void TestConfigNormalization() {
    assert(NoteRevision::NormalizeRevisionIntervalMinutes(-5) == NoteRevision::kMinSnapshotIntervalMinutes);
    assert(NoteRevision::NormalizeRevisionIntervalMinutes(0) == NoteRevision::kMinSnapshotIntervalMinutes);
    assert(NoteRevision::NormalizeRevisionIntervalMinutes(5) == 5);
    assert(NoteRevision::NormalizeRevisionIntervalMinutes(99999) == NoteRevision::kMaxSnapshotIntervalMinutes);

    assert(NoteRevision::NormalizeRevisionMaxCount(0) == NoteRevision::kMinMaxRevisionsPerNote);
    assert(NoteRevision::NormalizeRevisionMaxCount(50) == 50);
    assert(NoteRevision::NormalizeRevisionMaxCount(50000) == NoteRevision::kMaxMaxRevisionsPerNote);

    assert(NoteRevision::NormalizeRevisionRetentionDays(-1) == NoteRevision::kMinRetentionDays);
    assert(NoteRevision::NormalizeRevisionRetentionDays(30) == 30);
    assert(NoteRevision::NormalizeRevisionRetentionDays(99999) == NoteRevision::kMaxRetentionDays);
    std::cout << "[PASS] TestConfigNormalization\n";
}

void TestThrottlePreCheckUsesCoveringIndexAndSkipsBlobReads() {
    sqlite3* db = CreateTestDatabase();
    ExecOrDie(db, SQLITE_CREATE_TABLE_NOTE_REVISIONS);
    ExecOrDie(db, SQLITE_CREATE_CORE_INDEXES);

    // 1. Verify EXPLAIN QUERY PLAN uses COVERING INDEX IDX_NOTE_REVISIONS_NOTE_TIME.
    {
        sqlite3_stmt* stmt = nullptr;
        const char* explainSql =
            "EXPLAIN QUERY PLAN "
            "SELECT CREATE_TIME "
            "FROM NOTE_REVISIONS "
            "WHERE NOTE_ID = ? "
            "ORDER BY CREATE_TIME DESC, ID DESC "
            "LIMIT 1;";
        assert(sqlite3_prepare_v2(db, explainSql, -1, &stmt, nullptr) == SQLITE_OK);
        bool usesCoveringIndex = false;
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const std::string detail = NoteRevision::ReadColumnText(stmt, 3);
            if (detail.find("COVERING INDEX IDX_NOTE_REVISIONS_NOTE_TIME") != std::string::npos) {
                usesCoveringIndex = true;
            }
        }
        sqlite3_finalize(stmt);
        assert(usesCoveringIndex);
    }

    const std::string contentV1(64 * 1024, 'A');
    const std::string contentV2(64 * 1024, 'B');
    const std::string contentV3(64 * 1024, 'C');
    const std::string contentV4(64 * 1024, 'D');
    const std::vector<unsigned char> styleV1(4096, 0x11);
    const std::vector<unsigned char> styleV2(4096, 0x22);

    const int noteId = InsertSampleNote(db, "ThrottleFastPathNote", contentV1, styleV1);
    NoteRevision::RevisionConfig cfg;
    cfg.snapshotIntervalMinutes = 5;

    // Seed initial revision at 10:00:00.
    assert(SimulateSaveNoteInTx(db, noteId, contentV2, styleV2, false, cfg, "2026-12-30 10:00:00"));
    assert(NoteRevision::ListRevisions(db, noteId).size() == 1);

    struct ReadAudit {
        int selectStatements = 0;
        int notesReads = 0;
        int revisionBlobReads = 0;
        int revisionCreateTimeReads = 0;
    } audit;

    auto authorizer = [](void* userData, int actionCode, const char* arg1, const char* arg2, const char*, const char*) -> int {
        auto* stats = static_cast<ReadAudit*>(userData);
        if (actionCode == SQLITE_SELECT) {
            stats->selectStatements++;
        } else if (actionCode == SQLITE_READ && arg1 && arg2) {
            if (std::strcmp(arg1, "NOTES") == 0) {
                stats->notesReads++;
            } else if (std::strcmp(arg1, "NOTE_REVISIONS") == 0) {
                if (std::strcmp(arg2, "CONTENT") == 0 || std::strcmp(arg2, "STYLEDATA") == 0) {
                    stats->revisionBlobReads++;
                } else if (std::strcmp(arg2, "CREATE_TIME") == 0) {
                    stats->revisionCreateTimeReads++;
                }
            }
        }
        return SQLITE_OK;
    };
    assert(sqlite3_set_authorizer(db, authorizer, &audit) == SQLITE_OK);

    // 2. Throttled save inside window must query only CREATE_TIME and skip NOTES/blob reads.
    // Note: Newer SQLite (e.g. 3.55.0) may internally reprepare the ORDER BY ... LIMIT 1 query
    // once the bound parameter is known, triggering SQLITE_SELECT a second time for the same query.
    {
        bool ok = true;
        bool captured = NoteRevision::MaybeCaptureRevisionInTx(
            db, noteId, contentV3, styleV1, false, cfg, "2026-12-30 10:01:00", &ok);
        assert(ok);
        assert(!captured);
        assert(audit.selectStatements >= 1 && audit.selectStatements <= 2);
        assert(audit.revisionCreateTimeReads > 0);
        assert(audit.notesReads == 0);
        assert(audit.revisionBlobReads == 0);
    }

    // 3. Forced capture skips pre-check: idle forced save touches NOTES only and never queries NOTE_REVISIONS.
    audit = {};
    {
        bool ok = true;
        bool captured = NoteRevision::MaybeCaptureRevisionInTx(
            db, noteId, contentV2, styleV2, true, cfg, "2026-12-30 10:01:15", &ok);
        assert(ok);
        assert(!captured);
        assert(audit.selectStatements >= 1 && audit.selectStatements <= 2);
        assert(audit.notesReads > 0);
        assert(audit.revisionCreateTimeReads == 0);
        assert(audit.revisionBlobReads == 0);
    }

    // 4. Forced capture with modified content captures immediately even within throttle window.
    audit = {};
    {
        bool ok = true;
        bool captured = NoteRevision::MaybeCaptureRevisionInTx(
            db, noteId, contentV3, styleV1, true, cfg, "2026-12-30 10:01:30", &ok);
        assert(ok);
        assert(captured);
        assert(audit.notesReads > 0);
        assert(audit.revisionBlobReads > 0);
    }

    // 5. Missing NOTES row returns false with ok == true.
    {
        bool ok = true;
        bool captured = NoteRevision::MaybeCaptureRevisionInTx(
            db, 99999, contentV3, styleV1, false, cfg, "2026-12-30 10:02:00", &ok);
        assert(ok);
        assert(!captured);
    }

    assert(sqlite3_set_authorizer(db, nullptr, nullptr) == SQLITE_OK);

    // 6. Malformed CREATE_TIME in latest revision falls through and captures normally.
    assert(NoteRevision::InsertRevisionRowInTx(db, noteId, contentV1, styleV1, "not-a-timestamp"));
    {
        bool ok = true;
        bool captured = NoteRevision::MaybeCaptureRevisionInTx(
            db, noteId, contentV4, styleV1, false, cfg, "2026-12-30 10:02:00", &ok);
        assert(ok);
        assert(captured);
    }

    sqlite3_close(db);

    // 7. SQLite prepare error during pre-check sets *okOut = false and returns false.
    sqlite3* noRevDb = CreateTestDatabase();
    const int noRevNoteId = InsertSampleNote(noRevDb, "NoRevTableNote", "v1", {});
    {
        bool ok = true;
        bool captured = NoteRevision::MaybeCaptureRevisionInTx(
            noRevDb, noRevNoteId, "v2", {}, false, cfg, "2026-12-30 10:00:00", &ok);
        assert(!ok);
        assert(!captured);
    }
    sqlite3_close(noRevDb);

    std::cout << "[PASS] TestThrottlePreCheckUsesCoveringIndexAndSkipsBlobReads\n";
}

void SyncLinksForNoteInTx(sqlite3* db, int noteId, const std::string& content) {
    const int pathId = NoteLinkDb::LookupPathIdForNoteId(db, noteId);
    assert(pathId > 0);
    ExecOrDie(db, "BEGIN TRANSACTION;");
    assert(NoteLinkDb::SyncOutgoingLinksInTxn(db, pathId, content));
    ExecOrDie(db, "COMMIT;");
}

void TestRestoreRevisionSyncsNoteLinksAndBacklinks() {
    sqlite3* db = CreateTestDatabase();
    ExecOrDie(db, SQLITE_CREATE_TABLE_NOTE_REVISIONS);
    ExecOrDie(db, SQLITE_CREATE_CORE_INDEXES);
    assert(NoteLinkDb::EnsureNoteLinksSchemaAndBackfill(db));

    const int targetANoteId = InsertSampleNote(db, "TargetA", "Body A", {});
    const int targetBNoteId = InsertSampleNote(db, "TargetB", "Body B", {});
    const int targetAPathId = NoteLinkDb::LookupPathIdForNoteId(db, targetANoteId);
    const int targetBPathId = NoteLinkDb::LookupPathIdForNoteId(db, targetBNoteId);
    assert(targetAPathId > 0 && targetBPathId > 0);

    const std::string v1Content = "See [[TargetA]] and note://" + std::to_string(targetAPathId);
    const std::string v2Content = "Plain text without links";
    const std::string v3Content = "Now links to [[TargetB]]";

    const int sourceNoteId = InsertSampleNote(db, "SourceNote", v1Content, {});
    const int sourcePathId = NoteLinkDb::LookupPathIdForNoteId(db, sourceNoteId);
    assert(sourcePathId > 0);
    SyncLinksForNoteInTx(db, sourceNoteId, v1Content);

    NoteRevision::RevisionConfig cfg;
    assert(SimulateSaveNoteInTx(db, sourceNoteId, v2Content, {}, true, cfg, "2026-12-30 13:00:00"));
    SyncLinksForNoteInTx(db, sourceNoteId, v2Content);
    assert(SimulateSaveNoteInTx(db, sourceNoteId, v3Content, {}, true, cfg, "2026-12-30 13:10:00"));
    SyncLinksForNoteInTx(db, sourceNoteId, v3Content);

    assert(NoteLinkDb::QueryBacklinksForNote(db, targetAPathId, "TargetA").empty());
    auto backlinksB = NoteLinkDb::QueryBacklinksForNote(db, targetBPathId, "TargetB");
    assert(backlinksB.size() == 1);
    assert(backlinksB[0].sourcePathId == sourcePathId);

    // Revisions are newest-first: [0] = v2Content, [1] = v1Content.
    auto revs = NoteRevision::ListRevisions(db, sourceNoteId);
    assert(revs.size() == 2);
    const int64_t v2RevId = revs[0].id;
    const int64_t v1RevId = revs[1].id;

    // 1. Restore v1 (adds TargetA links, removes TargetB link).
    NoteRevision::NoteRevisionRecord restored;
    assert(NoteRevision::RestoreRevision(
        db, sourceNoteId, v1RevId, v3Content, {}, cfg, restored, "2026-12-30 13:20:00"));
    assert(restored.content == v1Content);

    auto backlinksA = NoteLinkDb::QueryBacklinksForNote(db, targetAPathId, "TargetA");
    assert(backlinksA.size() == 1);
    assert(backlinksA[0].sourcePathId == sourcePathId);
    assert(NoteLinkDb::QueryBacklinksForNote(db, targetBPathId, "TargetB").empty());

    // Simulate application restart: EnsureNoteLinksSchemaAndBackfill returns early when NOTE_LINKS exists.
    assert(NoteLinkDb::EnsureNoteLinksSchemaAndBackfill(db));
    auto backlinksAAfterRestart = NoteLinkDb::QueryBacklinksForNote(db, targetAPathId, "TargetA");
    assert(backlinksAAfterRestart.size() == 1);
    assert(backlinksAAfterRestart[0].sourcePathId == sourcePathId);
    assert(NoteLinkDb::QueryBacklinksForNote(db, targetBPathId, "TargetB").empty());

    // 2. Restore v2 (removes all outgoing links).
    assert(NoteRevision::RestoreRevision(
        db, sourceNoteId, v2RevId, v1Content, {}, cfg, restored, "2026-12-30 13:25:00"));
    assert(restored.content == v2Content);
    assert(NoteLinkDb::QueryBacklinksForNote(db, targetAPathId, "TargetA").empty());
    assert(NoteLinkDb::QueryBacklinksForNote(db, targetBPathId, "TargetB").empty());
    assert(QueryInt(db, "SELECT COUNT(*) FROM NOTE_LINKS;") == 0);

    sqlite3_close(db);
    std::cout << "[PASS] TestRestoreRevisionSyncsNoteLinksAndBacklinks\n";
}

void TestRestoreRevisionEnablesRenameLinkRewrite() {
    sqlite3* db = CreateTestDatabase();
    ExecOrDie(db, SQLITE_CREATE_TABLE_NOTE_REVISIONS);
    ExecOrDie(db, SQLITE_CREATE_CORE_INDEXES);
    assert(NoteLinkDb::EnsureNoteLinksSchemaAndBackfill(db));

    const int targetNoteId = InsertSampleNote(db, "TargetNote", "Target body", {});
    const int targetPathId = NoteLinkDb::LookupPathIdForNoteId(db, targetNoteId);
    assert(targetPathId > 0);

    const std::string v1Content = "Referencing [[TargetNote]] and [[TargetNote|Custom Alias]].";
    const std::string v2Content = "Links removed in newer draft.";
    const int sourceNoteId = InsertSampleNote(db, "SourceNote", v1Content, {});
    const int sourcePathId = NoteLinkDb::LookupPathIdForNoteId(db, sourceNoteId);
    assert(sourcePathId > 0);
    SyncLinksForNoteInTx(db, sourceNoteId, v1Content);

    NoteRevision::RevisionConfig cfg;
    assert(SimulateSaveNoteInTx(db, sourceNoteId, v2Content, {}, true, cfg, "2026-12-30 14:00:00"));
    SyncLinksForNoteInTx(db, sourceNoteId, v2Content);
    assert(NoteLinkDb::QueryBacklinksForNote(db, targetPathId, "TargetNote").empty());

    auto revs = NoteRevision::ListRevisions(db, sourceNoteId);
    assert(revs.size() == 1);

    NoteRevision::NoteRevisionRecord restored;
    assert(NoteRevision::RestoreRevision(
        db, sourceNoteId, revs[0].id, v2Content, {}, cfg, restored, "2026-12-30 14:05:00"));
    assert(restored.content == v1Content);

    // Rename TargetNote -> RenamedTarget inside a transaction and run SyncLinksOnNoteRenameInTxn.
    ExecOrDie(db, "BEGIN TRANSACTION;");
    {
        sqlite3_stmt* stmt = nullptr;
        assert(sqlite3_prepare_v2(db, "UPDATE PATHS SET NAME = ? WHERE ID = ?;", -1, &stmt, nullptr) == SQLITE_OK);
        sqlite3_bind_text(stmt, 1, "RenamedTarget", -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 2, targetPathId);
        assert(sqlite3_step(stmt) == SQLITE_DONE);
        sqlite3_finalize(stmt);
    }
    std::vector<int> modifiedPathIds;
    assert(NoteLinkDb::SyncLinksOnNoteRenameInTxn(db, targetPathId, "TargetNote", "RenamedTarget", &modifiedPathIds));
    ExecOrDie(db, "COMMIT;");

    assert(modifiedPathIds.size() == 1);
    assert(modifiedPathIds[0] == sourcePathId);
    assert(QueryNoteContent(db, sourceNoteId) == "Referencing [[RenamedTarget]] and [[RenamedTarget|Custom Alias]].");
    auto backlinksAfterRename = NoteLinkDb::QueryBacklinksForNote(db, targetPathId, "RenamedTarget");
    assert(backlinksAfterRename.size() == 1);
    assert(backlinksAfterRename[0].sourcePathId == sourcePathId);

    sqlite3_close(db);
    std::cout << "[PASS] TestRestoreRevisionEnablesRenameLinkRewrite\n";
}

void TestRestoreRevisionRollsBackAtomicallyOnLinkSyncFailure() {
    sqlite3* db = CreateTestDatabase();
    ExecOrDie(db, SQLITE_CREATE_TABLE_NOTE_REVISIONS);
    ExecOrDie(db, SQLITE_CREATE_CORE_INDEXES);
    assert(NoteLinkDb::EnsureNoteLinksSchemaAndBackfill(db));

    const int targetANoteId = InsertSampleNote(db, "TargetA", "Body A", {});
    const int targetBNoteId = InsertSampleNote(db, "TargetB", "Body B", {});
    const int targetAPathId = NoteLinkDb::LookupPathIdForNoteId(db, targetANoteId);
    const int targetBPathId = NoteLinkDb::LookupPathIdForNoteId(db, targetBNoteId);
    assert(targetAPathId > 0 && targetBPathId > 0);

    const std::string v1Content = "Old alpha link [[TargetA]]";
    const std::string v2Content = "Current omega link [[TargetB]]";
    const int sourceNoteId = InsertSampleNote(db, "SourceNote", v1Content, {});
    const int sourcePathId = NoteLinkDb::LookupPathIdForNoteId(db, sourceNoteId);
    assert(sourcePathId > 0);
    SyncLinksForNoteInTx(db, sourceNoteId, v1Content);

    NoteRevision::RevisionConfig cfg;
    assert(SimulateSaveNoteInTx(db, sourceNoteId, v2Content, {}, true, cfg, "2026-12-30 15:00:00"));
    SyncLinksForNoteInTx(db, sourceNoteId, v2Content);

    auto revsBefore = NoteRevision::ListRevisions(db, sourceNoteId);
    assert(revsBefore.size() == 1);

    // Force SyncOutgoingLinksInTxn to fail on INSERT into NOTE_LINKS.
    ExecOrDie(db,
        "CREATE TRIGGER FAIL_NOTE_LINKS_INSERT "
        "BEFORE INSERT ON NOTE_LINKS "
        "BEGIN "
        "  SELECT RAISE(ABORT, 'simulated link sync failure'); "
        "END;");

    NoteRevision::NoteRevisionRecord restored;
    assert(!NoteRevision::RestoreRevision(
        db, sourceNoteId, revsBefore[0].id, v2Content, {}, cfg, restored, "2026-12-30 15:05:00"));

    // Verify full atomic rollback across NOTES, NOTES_FTS, NOTE_REVISIONS, and NOTE_LINKS.
    assert(QueryNoteContent(db, sourceNoteId) == v2Content);
    assert(CountFtsMatches(db, "omega") == 1);
    assert(CountFtsMatches(db, "alpha") == 0);
    assert(NoteRevision::ListRevisions(db, sourceNoteId).size() == 1);
    assert(NoteLinkDb::QueryBacklinksForNote(db, targetAPathId, "TargetA").empty());
    auto backlinksB = NoteLinkDb::QueryBacklinksForNote(db, targetBPathId, "TargetB");
    assert(backlinksB.size() == 1);
    assert(backlinksB[0].sourcePathId == sourcePathId);

    sqlite3_close(db);
    std::cout << "[PASS] TestRestoreRevisionRollsBackAtomicallyOnLinkSyncFailure\n";
}

void TestParseUtcTimestampToEpochSeconds() {
    int64_t sec = -1;

    // Valid canonical timestamps.
    assert(NoteRevision::ParseUtcTimestampToEpochSeconds("1970-01-01 00:00:00", sec));
    assert(sec == 0);

    int64_t leapEnd = 0;
    int64_t marchStart = 0;
    assert(NoteRevision::ParseUtcTimestampToEpochSeconds("2024-02-29 23:59:59", leapEnd));
    assert(NoteRevision::ParseUtcTimestampToEpochSeconds("2024-03-01 00:00:00", marchStart));
    assert(marchStart - leapEnd == 1);

    // Leap second (second == 60) and trailing suffix beyond 19 chars are accepted.
    int64_t baseSec = 0;
    int64_t suffixSec = 0;
    assert(NoteRevision::ParseUtcTimestampToEpochSeconds("2026-12-30 10:05:30", baseSec));
    assert(NoteRevision::ParseUtcTimestampToEpochSeconds("2026-12-30 10:05:30.123Z", suffixSec));
    assert(suffixSec == baseSec);
    assert(NoteRevision::ParseUtcTimestampToEpochSeconds("2016-12-31 23:59:60", sec));

    // Malformed inputs rejected by the fixed-width parser (including leading whitespace
    // and single-digit fields that std::sscanf would previously accept).
    const char* malformed[] = {
        "",
        "2026-12-30 10:05",
        " 2026-12-30 10:05:30",
        "\t2026-12-30 10:05:30",
        "2026-1-30 10:05:30",
        "2026-12-3 10:05:30",
        "2026-12-30 9:05:30",
        "2026-12-30 10:5:30",
        "2026-12-30 10:05:3",
        "2026/12/30 10:05:30",
        "2026-12-30T10:05:30",
        "2026-12-30 10-05-30",
        "202a-12-30 10:05:30",
        "2026-12-30 10:05:xx",
        "2026-00-30 10:05:30",
        "2026-13-30 10:05:30",
        "2026-12-00 10:05:30",
        "2026-12-32 10:05:30",
        "2026-12-30 24:05:30",
        "2026-12-30 10:60:30",
        "2026-12-30 10:05:61",
    };
    for (const char* input : malformed) {
        int64_t out = -12345;
        assert(!NoteRevision::ParseUtcTimestampToEpochSeconds(input, out));
    }

    // Throttle check fails open when either timestamp is malformed.
    assert(NoteRevision::HasThrottleIntervalElapsed(" 2026-12-30 10:00:00", "2026-12-30 10:00:01", 5));
    assert(NoteRevision::HasThrottleIntervalElapsed("2026-12-30 10:00:00", "2026-12-30 10:0:01", 5));

    std::cout << "[PASS] TestParseUtcTimestampToEpochSeconds\n";
}

} // namespace

int main() {
    TestConfigNormalization();
    TestParseUtcTimestampToEpochSeconds();
    TestIdempotentMigrationOnExistingDb();
    TestThrottlingDuplicateSuppressionAndForceCapture();
    TestThrottlePreCheckUsesCoveringIndexAndSkipsBlobReads();
    TestStylePreservationRestoreAndFtsSync();
    TestCascadeDeleteFromPaths();
    TestRetentionPruningByCountAndAge();
    TestRestoreRevisionSyncsNoteLinksAndBacklinks();
    TestRestoreRevisionEnablesRenameLinkRewrite();
    TestRestoreRevisionRollsBackAtomicallyOnLinkSyncFailure();
    std::cout << "All note revision tests passed!\n";
    return 0;
}
