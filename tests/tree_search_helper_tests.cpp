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

void TestUnicodeCaseFoldingAndCustomLowercaser() {
    // Latin Extended-A: Ł/ł, Š/š, Č/č, Ő/ő, Ÿ/ÿ
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8("Łódź ŠČŐŸ", TreeSearchHelper::DecodeUtf8Lower("łódź ščőÿ")));
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8("łódź ščőÿ", TreeSearchHelper::DecodeUtf8Lower("ŁÓDŹ ŠČŐŸ")));

    // Latin Extended-B: Pinyin caron letters Ǎ/ǎ, Ǒ/ǒ, Ǖ/ǖ and Ș/ș
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8("ǍǑǕ Știu", TreeSearchHelper::DecodeUtf8Lower("ǎǒǖ ș")));

    // Capital Sharp S: U+1E9E 'ẞ' -> U+00DF 'ß'
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8("STRAẞE", TreeSearchHelper::DecodeUtf8Lower("straße")));
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8("straße", TreeSearchHelper::DecodeUtf8Lower("STRAẞE")));

    // Fullwidth Latin: 'Ａ'-'Ｚ' -> 'ａ'-'ｚ'
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8("ＮＯＴＥＳ", TreeSearchHelper::DecodeUtf8Lower("ｎｏｔｅｓ")));
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8("ｎｏｔｅｓ", TreeSearchHelper::DecodeUtf8Lower("ＮＯＴＥＳ")));

    // Greek accented & Cyrillic Ё
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8("ΆΛΦΑ ЁЖ", TreeSearchHelper::DecodeUtf8Lower("άλφα ёж")));

    // Verify RunGlobalSearchQuery supports caller-provided lowercasing callback
    ScopedDb holder;
    InitFtsSchema(holder);
    sqlite3* db = holder.db;

    std::unordered_map<int, TreeSearchHelper::ActiveNoteInfo> activeNotes;
    const auto note = InsertNote(db, "STRAẞE ＮＯＴＥ", "unrelated body");
    activeNotes.emplace(note.pathId, note);

    // 1. Default headless fallback matches broadened Unicode case folding
    const auto fallbackHits = TreeSearchHelper::RunGlobalSearchQuery(db, "straße ｎｏｔｅ", activeNotes);
    assert(fallbackHits.size() == 1);
    assert(fallbackHits[0].pathId == note.pathId);

    // 2. Caller-provided lowercaser callback overrides the fallback
    int lowerCalls = 0;
    auto customLower = [&](std::string_view input) -> std::string {
        ++lowerCalls;
        if (input == "CUSTOM_QUERY") {
            return "matched_token";
        }
        if (input == note.titleUtf8) {
            return "prefix matched_token suffix";
        }
        return std::string(input);
    };
    const auto callbackHits = TreeSearchHelper::RunGlobalSearchQuery(
        db, "CUSTOM_QUERY", activeNotes, {}, nullptr, customLower);
    assert(lowerCalls >= 2);
    assert(callbackHits.size() == 1);
    assert(callbackHits[0].pathId == note.pathId);
}

void TestMalformedUtf8Handling() {
    // 1. Invalid continuation byte after 2-byte lead (0xC3 followed by ASCII 'A'):
    //    must NOT consume 'A'; falls back byte-by-byte so "alpha" is still found.
    const std::string bad2Byte = std::string("\xC3", 1) + "Alpha";
    const std::u32string decoded2 = TreeSearchHelper::DecodeUtf8Lower(bad2Byte);
    assert(decoded2.size() == 6);
    assert(decoded2[0] == static_cast<char32_t>(0xC3));
    assert(decoded2[1] == U'a');
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8(bad2Byte, TreeSearchHelper::DecodeUtf8Lower("alpha")));
    // Raw invalid 0xC3 byte must not be case-folded into valid U+00E3 ('ã').
    assert(!TreeSearchHelper::ContainsCaseInsensitiveUtf8(bad2Byte, TreeSearchHelper::DecodeUtf8Lower("ã")));

    // 2. Invalid continuation byte inside 3-byte sequence (0xE2 0x82 followed by ASCII 'B'):
    //    must fall back byte-by-byte so "beta" is preserved intact.
    const std::string bad3Byte = std::string("\xE2\x82", 2) + "Beta";
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8(bad3Byte, TreeSearchHelper::DecodeUtf8Lower("beta")));

    // 3. Overlong 2-byte encoding of '/' (0xC0 0xAF) and 'A' (0xC1 0x81):
    //    must NOT decode to '/' or 'a'.
    const std::string overlong2 = std::string("\xC0\xAF\xC1\x81", 4) + "Ok";
    const std::u32string decodedOverlong2 = TreeSearchHelper::DecodeUtf8Lower(overlong2);
    assert(decodedOverlong2.size() == 6);
    assert(decodedOverlong2[0] == static_cast<char32_t>(0xC0));
    assert(decodedOverlong2[1] == static_cast<char32_t>(0xAF));
    assert(decodedOverlong2[2] == static_cast<char32_t>(0xC1));
    assert(decodedOverlong2[3] == static_cast<char32_t>(0x81));
    assert(decodedOverlong2[4] == U'o');
    assert(decodedOverlong2[5] == U'k');
    assert(!TreeSearchHelper::ContainsCaseInsensitiveUtf8(overlong2, TreeSearchHelper::DecodeUtf8Lower("/")));
    assert(!TreeSearchHelper::ContainsCaseInsensitiveUtf8(overlong2, TreeSearchHelper::DecodeUtf8Lower("a")));
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8(overlong2, TreeSearchHelper::DecodeUtf8Lower("ok")));

    // 4. Overlong 3-byte encoding (0xE0 0x80 0xAF) and UTF-16 surrogate (0xED 0xA0 0x80):
    const std::string overlong3AndSurrogate = std::string("\xE0\x80\xAF\xED\xA0\x80", 6) + "Gamma";
    const std::u32string decoded3 = TreeSearchHelper::DecodeUtf8Lower(overlong3AndSurrogate);
    assert(decoded3.size() == 11);
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8(overlong3AndSurrogate, TreeSearchHelper::DecodeUtf8Lower("gamma")));

    // 5. Overlong 4-byte encoding (0xF0 0x80 0x80 0xAF) and > U+10FFFF (0xF4 0x90 0x80 0x80):
    const std::string invalid4Byte = std::string("\xF0\x80\x80\xAF\xF4\x90\x80\x80", 8) + "Delta";
    const std::u32string decoded4 = TreeSearchHelper::DecodeUtf8Lower(invalid4Byte);
    assert(decoded4.size() == 13);
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8(invalid4Byte, TreeSearchHelper::DecodeUtf8Lower("delta")));

    // 6. Truncated multi-byte sequence at end of string
    const std::string truncated = std::string("End") + std::string("\xE4\xB8", 2);
    const std::u32string decodedTrunc = TreeSearchHelper::DecodeUtf8Lower(truncated);
    assert(decodedTrunc.size() == 5);
    assert(TreeSearchHelper::ContainsCaseInsensitiveUtf8(truncated, TreeSearchHelper::DecodeUtf8Lower("end")));
}

} // namespace

int main() {
    TestFts5RankingAndTitleMerge();
    TestCjkSearchAndLargeTitleBatch();
    TestEmptyAndNullEdgeCases();
    TestUnicodeCaseFoldingAndCustomLowercaser();
    TestMalformedUtf8Handling();
    std::cout << "All TreeSearchHelper tests passed.\n";
    return 0;
}
