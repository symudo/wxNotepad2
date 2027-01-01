#include "Fts5CharTokenizer.h"
#include "SQLdefs.h"
#include "TreeDbHelper.h"
#include "TreeSearchHelper.h"

#include <sqlite3.h>

#include <cassert>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

struct ScopedDb {
    sqlite3* db = nullptr;
    ~ScopedDb() {
        if (db) {
            sqlite3_close(db);
        }
    }
};

void ExecSql(sqlite3* db, const char* sql) {
    char* err = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::cerr << "SQLite error: " << (err ? err : sqlite3_errmsg(db)) << "\n";
        sqlite3_free(err);
        assert(false);
    }
    sqlite3_free(err);
}

void InitFtsSchema(ScopedDb& holder) {
    assert(sqlite3_open(":memory:", &holder.db) == SQLITE_OK);
    ExecSql(holder.db, "PRAGMA foreign_keys = ON;");

    char* tokErr = nullptr;
    const int rc = register_char_tokenizer(holder.db, &tokErr);
    if (rc != SQLITE_OK) {
        std::cerr << "Tokenizer registration failed: " << (tokErr ? tokErr : "") << "\n";
        sqlite3_free(tokErr);
        assert(false);
    }
    sqlite3_free(tokErr);

    ExecSql(holder.db, SQLITE_CREATE_TABLE_PATHS);
    ExecSql(holder.db, SQLITE_CREATE_TABLE_NOTES);
    ExecSql(holder.db, SQLITE_NOTES_ADD_URL);
    ExecSql(holder.db, SQLITE_CREATE_VIRTUAL_TABLE_NOTES_FTS);
    ExecSql(holder.db, SQLITE_CREATE_TRIGGER_NOTES_AI);
    ExecSql(holder.db, SQLITE_CREATE_TRIGGER_NOTES_AU);
    ExecSql(holder.db, SQLITE_CREATE_TRIGGER_NOTES_AD);
}

TreeSearchHelper::ActiveNoteInfo InsertNote(
    sqlite3* db,
    const std::string& title,
    const std::string& content,
    int trashed = 0) {
    const int parentId = trashed ? -3 : -2;
    const int pathId = static_cast<int>(TreeDbHelper::AppendNewRecordToPaths(
        db, title, parentId, 0, 0, 0, -1, trashed));
    assert(pathId > 0);
    const int noteId = static_cast<int>(TreeDbHelper::AppendNewRecordToNotes(
        db, content, pathId, ""));
    assert(noteId > 0);
    assert(TreeDbHelper::UpdatePathNoteId(db, pathId, noteId));
    return TreeSearchHelper::ActiveNoteInfo{ pathId, noteId, title };
}

void TestFts5RankingAndTitleMerge() {
    ScopedDb holder;
    InitFtsSchema(holder);
    sqlite3* db = holder.db;

    std::unordered_map<int, TreeSearchHelper::ActiveNoteInfo> activeNotes;
    auto addActive = [&](const TreeSearchHelper::ActiveNoteInfo& info) {
        activeNotes.emplace(info.pathId, info);
    };

    // 1. Body-only FTS match
    const auto nBody = InsertNote(db, "Architecture Overview", "We use SQLite FTS5 for full-text search across notes.");
    addActive(nBody);

    // 2. Exact title + FTS body match (should be Tier 0, fromFts = true, keeps highlight markers)
    const auto nExactBoth = InsertNote(db, "SQLite", "Deep dive into SQLite internals and WAL mode.");
    addActive(nExactBoth);

    // 3. Title-only substring match with empty body (should get fallback preview)
    const auto nTitleEmpty = InsertNote(db, "sqlite-cheatsheet", "");
    addActive(nTitleEmpty);

    // 4. Title-only substring match with non-empty body (no FTS match for query)
    const auto nTitleBody = InsertNote(db, "My SQLITE Guide", "General database tips and tricks.");
    addActive(nTitleBody);

    // 5. Trashed note (must not appear in FTS or title results)
    (void)InsertNote(db, "SQLite", "SQLite in recycle bin", 1);

    TreeSearchHelper::SearchDiagnostics diag;
    const auto results = TreeSearchHelper::RunGlobalSearchQuery(db, "  SQLite  ", activeNotes, {}, &diag);
    assert(diag.ftsError.empty());
    assert(diag.titlePreviewError.empty());

    // Expected order:
    //   0: nExactBoth (Tier 0: exact title + FTS)
    //   1: nBody (Tier 1: FTS body match)
    //   2 & 3: nTitleEmpty, nTitleBody (Tier 2: title-only ordered by pathId ASC)
    assert(results.size() == 4);

    assert(results[0].pathId == nExactBoth.pathId);
    assert(results[0].exactTitleMatch);
    assert(results[0].fromFts);
    assert(results[0].preview.find(CardViewHelpers::kFtsHighlightStart) != std::string::npos);
    assert(results[0].preview.find(CardViewHelpers::kFtsHighlightEnd) != std::string::npos);

    assert(results[1].pathId == nBody.pathId);
    assert(!results[1].exactTitleMatch);
    assert(results[1].fromFts);

    assert(results[2].pathId == nTitleEmpty.pathId);
    assert(!results[2].fromFts);
    assert(results[2].preview == TreeSearchHelper::kTitleMatchFallbackPreviewUtf8);

    assert(results[3].pathId == nTitleBody.pathId);
    assert(!results[3].fromFts);
    assert(results[3].preview == "General database tips and tricks.");
}

void TestCjkSearchAndLargeTitleBatch() {
    ScopedDb holder;
    InitFtsSchema(holder);
    sqlite3* db = holder.db;

    std::unordered_map<int, TreeSearchHelper::ActiveNoteInfo> activeNotes;

    // CJK FTS5 search using custom char tokenizer
    const auto cjkNote = InsertNote(db, "工作日志", "今天完成了树控件的重构与单元测试。");
    activeNotes.emplace(cjkNote.pathId, cjkNote);

    const auto cjkResults = TreeSearchHelper::RunGlobalSearchQuery(db, "重构", activeNotes);
    assert(cjkResults.size() == 1);
    assert(cjkResults[0].pathId == cjkNote.pathId);
    assert(cjkResults[0].fromFts);

    // Large title-only batch (> 500 notes to exercise kTitlePreviewBatchSize chunking)
    std::unordered_map<int, TreeSearchHelper::ActiveNoteInfo> batchNotes;
    ExecSql(db, "BEGIN TRANSACTION;");
    for (int i = 0; i < 520; ++i) {
        const auto info = InsertNote(db, "BatchTarget_" + std::to_string(i), "Unrelated body " + std::to_string(i));
        batchNotes.emplace(info.pathId, info);
    }
    ExecSql(db, "COMMIT;");

    TreeSearchHelper::SearchDiagnostics diag;
    const auto batchResults = TreeSearchHelper::RunGlobalSearchQuery(db, "batchtarget_", batchNotes, {}, &diag);
    assert(diag.ftsError.empty());
    assert(diag.titlePreviewError.empty());
    assert(batchResults.size() == 520);
    // Verify ascending pathId ordering in Tier 2
    for (size_t i = 1; i < batchResults.size(); ++i) {
        assert(batchResults[i - 1].pathId < batchResults[i].pathId);
    }
}

void TestEmptyAndNullEdgeCases() {
    std::unordered_map<int, TreeSearchHelper::ActiveNoteInfo> activeNotes;
    activeNotes.emplace(1, TreeSearchHelper::ActiveNoteInfo{ 1, 1, "Alpha" });

    assert(TreeSearchHelper::RunGlobalSearchQuery(nullptr, "Alpha", activeNotes).empty());
    assert(TreeSearchHelper::RunGlobalSearchQuery(nullptr, "   \t\n ", activeNotes).empty());
}

} // namespace

int main() {
    TestFts5RankingAndTitleMerge();
    TestCjkSearchAndLargeTitleBatch();
    TestEmptyAndNullEdgeCases();
    std::cout << "All TreeSearchHelper tests passed.\n";
    return 0;
}
