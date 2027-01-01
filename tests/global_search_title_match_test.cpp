#include "../SQLdefs.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <sqlite3.h>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

constexpr size_t kMaxPreviewFetchLen = 1024;
constexpr size_t kTitlePreviewBatchSize = 500;

struct TreeNodeData {
    int id = 0;
    std::string name;
    int noteId = -1;
    bool isFolder = false;
    bool isTrashed = false;
    bool hasValidTreeItem = true;
};

struct SearchCardResult {
    int pathId = 0;
    int noteId = -1;
    std::string name;
    std::string preview;
    std::string modifyTime;

    bool operator==(const SearchCardResult&) const = default;
};

char32_t LowerCodePoint(char32_t cp) {
    if (cp >= U'A' && cp <= U'Z') {
        return cp + (U'a' - U'A');
    }
    if ((cp >= 0x00C0 && cp <= 0x00D6) || (cp >= 0x00D8 && cp <= 0x00DE)) {
        return cp + 0x20;
    }
    if (cp >= 0x0391 && cp <= 0x03A9 && cp != 0x03A2) {
        return cp + 0x20;
    }
    if (cp >= 0x0410 && cp <= 0x042F) {
        return cp + 0x20;
    }
    return cp;
}

std::u32string DecodeUtf8Lower(std::string_view utf8) {
    std::u32string out;
    out.reserve(utf8.size());
    size_t i = 0;
    while (i < utf8.size()) {
        unsigned char c = static_cast<unsigned char>(utf8[i]);
        char32_t cp = 0;
        if (c < 0x80) {
            cp = c;
            ++i;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            cp = ((c & 0x1F) << 6) | (static_cast<unsigned char>(utf8[i + 1]) & 0x3F);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            cp = ((c & 0x0F) << 12)
                | ((static_cast<unsigned char>(utf8[i + 1]) & 0x3F) << 6)
                | (static_cast<unsigned char>(utf8[i + 2]) & 0x3F);
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < utf8.size()) {
            cp = ((c & 0x07) << 18)
                | ((static_cast<unsigned char>(utf8[i + 1]) & 0x3F) << 12)
                | ((static_cast<unsigned char>(utf8[i + 2]) & 0x3F) << 6)
                | (static_cast<unsigned char>(utf8[i + 3]) & 0x3F);
            i += 4;
        } else {
            cp = c;
            ++i;
        }
        out.push_back(LowerCodePoint(cp));
    }
    return out;
}

std::string TrimWhitespace(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return std::string(s.substr(start, end - start));
}

void ExecSql(sqlite3* db, const char* sql) {
    char* err = nullptr;
    int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::cerr << "SQL error: " << (err ? err : sqlite3_errmsg(db)) << "\nSQL: " << sql << "\n";
        sqlite3_free(err);
        assert(false);
    }
}

sqlite3* OpenSchemaDb() {
    sqlite3* db = nullptr;
    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);
    ExecSql(db, SQLITE_CREATE_TABLE_PATHS);
    ExecSql(db, SQLITE_CREATE_TABLE_NOTES);
    ExecSql(db, SQLITE_CREATE_TABLE_NOTE_REVISIONS);
    ExecSql(db, SQLITE_CREATE_TABLE_TAGS);
    ExecSql(db, SQLITE_CREATE_TABLE_PATHS_TAGS);
    ExecSql(db, SQLITE_CREATE_CORE_INDEXES);
    return db;
}

void InsertPathAndNote(
    sqlite3* db,
    std::unordered_map<int, TreeNodeData>& idToData,
    int pathId,
    int noteId,
    const std::string& name,
    bool isFolder,
    bool isTrashed,
    const std::string& content,
    const std::string& modifyTime = "2026-05-01 12:00:00",
    bool hasValidTreeItem = true)
{
    sqlite3_stmt* stmt = nullptr;
    const char* sqlPath =
        "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) "
        "VALUES (?, ?, -2, ?, 0, 0, ?, ?);";
    assert(sqlite3_prepare_v2(db, sqlPath, -1, &stmt, nullptr) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 1, pathId) == SQLITE_OK);
    assert(sqlite3_bind_text(stmt, 2, name.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 3, isFolder ? 1 : 0) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 4, noteId) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 5, isTrashed ? 1 : 0) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);

    if (!isFolder && noteId > 0) {
        const char* sqlNote =
            "INSERT INTO NOTES (ID, PATH_ID, CONTENT, MODIFY_TIME) VALUES (?, ?, ?, ?);";
        assert(sqlite3_prepare_v2(db, sqlNote, -1, &stmt, nullptr) == SQLITE_OK);
        assert(sqlite3_bind_int(stmt, 1, noteId) == SQLITE_OK);
        assert(sqlite3_bind_int(stmt, 2, pathId) == SQLITE_OK);
        assert(sqlite3_bind_text(stmt, 3, content.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK);
        assert(sqlite3_bind_text(stmt, 4, modifyTime.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK);
        assert(sqlite3_step(stmt) == SQLITE_DONE);
        sqlite3_finalize(stmt);
    }

    idToData[pathId] = TreeNodeData{ pathId, name, noteId, isFolder, isTrashed, hasValidTreeItem };
}

std::vector<SearchCardResult> RunBaselineSqlTitleSearch(
    sqlite3* db,
    const std::unordered_map<int, TreeNodeData>& idToData,
    const std::unordered_set<int>& ftsMatchedPathIds,
    const std::string& findText)
{
    std::vector<SearchCardResult> results;
    std::string trimmed = TrimWhitespace(findText);
    if (trimmed.empty()) {
        return results;
    }

    std::string escaped;
    for (char ch : trimmed) {
        if (ch == '\\' || ch == '%' || ch == '_') {
            escaped.push_back('\\');
        }
        escaped.push_back(ch);
    }
    std::string pattern = "%" + escaped + "%";

    const char* sqlTitle =
        "SELECT p.ID, substr(n.CONTENT, 1, 1024), n.MODIFY_TIME "
        "FROM PATHS p "
        "JOIN NOTES n ON n.PATH_ID = p.ID "
        "WHERE p.NOTE_ID != -1 AND p.TRASHED = 0 AND p.NAME LIKE ? ESCAPE '\\' "
        "ORDER BY p.ID;";
    sqlite3_stmt* stmt = nullptr;
    assert(sqlite3_prepare_v2(db, sqlTitle, -1, &stmt, nullptr) == SQLITE_OK);
    assert(sqlite3_bind_text(stmt, 1, pattern.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int pathId = sqlite3_column_int(stmt, 0);
        if (ftsMatchedPathIds.count(pathId) > 0) continue;
        auto it = idToData.find(pathId);
        if (it == idToData.end() || !it->second.hasValidTreeItem) continue;
        const unsigned char* contentCol = sqlite3_column_text(stmt, 1);
        std::string preview = contentCol ? reinterpret_cast<const char*>(contentCol) : "";
        if (preview.empty()) {
            preview = "（标题匹配）";
        }
        const unsigned char* timeCol = sqlite3_column_text(stmt, 2);
        std::string ts = timeCol ? reinterpret_cast<const char*>(timeCol) : "";
        results.push_back(SearchCardResult{ pathId, it->second.noteId, it->second.name, preview, ts });
    }
    sqlite3_finalize(stmt);
    return results;
}

std::vector<SearchCardResult> RunInMemoryTitleSearch(
    sqlite3* db,
    const std::unordered_map<int, TreeNodeData>& idToData,
    const std::unordered_set<int>& ftsMatchedPathIds,
    const std::string& findText,
    int* outQueryCount = nullptr,
    std::vector<size_t>* outBatchSizes = nullptr)
{
    std::vector<SearchCardResult> results;
    std::string trimmed = TrimWhitespace(findText);
    if (trimmed.empty()) {
        return results;
    }

    const std::u32string lowerFind = DecodeUtf8Lower(trimmed);
    struct TitleMatchCandidate {
        int pathId;
        int noteId;
        const TreeNodeData* data;
    };
    std::vector<TitleMatchCandidate> titleMatches;
    for (const auto& [pathId, data] : idToData) {
        if (pathId <= 0) continue;
        if (data.isFolder || data.isTrashed || data.noteId <= 0) continue;
        if (ftsMatchedPathIds.count(pathId) > 0) continue;
        if (!data.hasValidTreeItem) continue;
        if (DecodeUtf8Lower(data.name).find(lowerFind) == std::u32string::npos) continue;
        titleMatches.push_back(TitleMatchCandidate{ pathId, data.noteId, &data });
    }

    if (titleMatches.empty() || !db) {
        return results;
    }

    std::sort(titleMatches.begin(), titleMatches.end(),
        [](const TitleMatchCandidate& a, const TitleMatchCandidate& b) {
            return a.pathId < b.pathId;
        });

    struct PreviewRow {
        std::string preview;
        std::string modifyTime;
    };
    for (size_t batchStart = 0; batchStart < titleMatches.size(); batchStart += kTitlePreviewBatchSize) {
        const size_t batchEnd = std::min(batchStart + kTitlePreviewBatchSize, titleMatches.size());
        if (outBatchSizes) {
            outBatchSizes->push_back(batchEnd - batchStart);
        }
        if (outQueryCount) {
            ++(*outQueryCount);
        }

        std::string sqlTitle =
            "SELECT n.PATH_ID, substr(n.CONTENT, 1, " + std::to_string(kMaxPreviewFetchLen) + "), n.MODIFY_TIME "
            "FROM NOTES n WHERE n.ID IN (";
        for (size_t i = batchStart; i < batchEnd; ++i) {
            if (i > batchStart) sqlTitle += ',';
            sqlTitle += '?';
        }
        sqlTitle += ");";

        sqlite3_stmt* stmt = nullptr;
        assert(sqlite3_prepare_v2(db, sqlTitle.c_str(), -1, &stmt, nullptr) == SQLITE_OK);
        for (size_t i = batchStart; i < batchEnd; ++i) {
            assert(sqlite3_bind_int(stmt, static_cast<int>(i - batchStart + 1), titleMatches[i].noteId) == SQLITE_OK);
        }

        std::unordered_map<int, PreviewRow> batchPreviews;
        batchPreviews.reserve(batchEnd - batchStart);
        int rc = SQLITE_OK;
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            int pathId = sqlite3_column_int(stmt, 0);
            const unsigned char* contentCol = sqlite3_column_text(stmt, 1);
            std::string preview = contentCol ? reinterpret_cast<const char*>(contentCol) : "";
            if (preview.empty()) {
                preview = "（标题匹配）";
            }
            const unsigned char* timeCol = sqlite3_column_text(stmt, 2);
            std::string ts = timeCol ? reinterpret_cast<const char*>(timeCol) : "";
            batchPreviews.emplace(pathId, PreviewRow{ std::move(preview), std::move(ts) });
        }
        assert(rc == SQLITE_DONE);
        sqlite3_finalize(stmt);

        for (size_t i = batchStart; i < batchEnd; ++i) {
            const auto& candidate = titleMatches[i];
            auto previewIt = batchPreviews.find(candidate.pathId);
            if (previewIt == batchPreviews.end()) continue;
            results.push_back(SearchCardResult{
                candidate.pathId,
                candidate.noteId,
                candidate.data->name,
                std::move(previewIt->second.preview),
                std::move(previewIt->second.modifyTime)
            });
        }
    }
    return results;
}

void TestExplainQueryPlanUsesPrimaryKeyOnly() {
    sqlite3* db = OpenSchemaDb();
    std::string explainSql =
        "EXPLAIN QUERY PLAN "
        "SELECT n.PATH_ID, substr(n.CONTENT, 1, 1024), n.MODIFY_TIME "
        "FROM NOTES n WHERE n.ID IN (?, ?, ?);";
    sqlite3_stmt* stmt = nullptr;
    assert(sqlite3_prepare_v2(db, explainSql.c_str(), -1, &stmt, nullptr) == SQLITE_OK);
    bool sawIntegerPkSearch = false;
    bool sawScanPaths = false;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* detailCol = sqlite3_column_text(stmt, 3);
        std::string detail = detailCol ? reinterpret_cast<const char*>(detailCol) : "";
        if (detail.find("SEARCH n USING INTEGER PRIMARY KEY (rowid=?)") != std::string::npos) {
            sawIntegerPkSearch = true;
        }
        if (detail.find("SCAN p") != std::string::npos || detail.find("SCAN PATHS") != std::string::npos) {
            sawScanPaths = true;
        }
    }
    sqlite3_finalize(stmt);
    sqlite3_close(db);

    assert(sawIntegerPkSearch);
    assert(!sawScanPaths);
}

void TestFunctionalParityAndEdgeCases() {
    sqlite3* db = OpenSchemaDb();
    std::unordered_map<int, TreeNodeData> idToData;

    // Special negative root entries (must be ignored)
    idToData[-2] = TreeNodeData{ -2, "Design Root Folder", -1, true, false, true };
    idToData[-10] = TreeNodeData{ -10, "搜索结果: Design", -1, true, false, true };

    // Deliberately make noteId order differ from pathId order to verify pathId ascending sort
    InsertPathAndNote(db, idToData, 50, 10, "Design Spec", false, false, "First spec body");
    InsertPathAndNote(db, idToData, 10, 50, "alpha design doc", false, false, "");
    InsertPathAndNote(db, idToData, 20, 20, "DESIGN Folder", true, false, "");
    InsertPathAndNote(db, idToData, 30, 30, "Trashed Design", false, true, "Trashed body");
    InsertPathAndNote(db, idToData, 40, 40, "Already FTS Matched Design", false, false, "Matched in FTS");
    InsertPathAndNote(db, idToData, 60, 60, "Missing Tree Item Design", false, false, "Body", "2026-05-01 12:00:00", false);

    // Wildcards and CJK / Unicode
    InsertPathAndNote(db, idToData, 70, 70, "Discount 100% Off", false, false, "Promo");
    InsertPathAndNote(db, idToData, 71, 71, "Discount 1000 Off", false, false, "Not wildcard");
    InsertPathAndNote(db, idToData, 72, 72, "foo_bar_baz", false, false, "Underscore");
    InsertPathAndNote(db, idToData, 73, 73, "fooXbarXbaz", false, false, "Not underscore");
    InsertPathAndNote(db, idToData, 74, 74, "path\\to\\note", false, false, "Backslash");
    InsertPathAndNote(db, idToData, 75, 75, "2026项目计划", false, false, "CJK body");
    InsertPathAndNote(db, idToData, 76, 76, "Café Menu", false, false, "Unicode body");

    std::unordered_set<int> ftsMatched = { 40 };

    // 1. ASCII mixed-case + empty content fallback + trashed/folder/FTS/invalid-item exclusion + pathId ordering
    auto baselineDesign = RunBaselineSqlTitleSearch(db, idToData, ftsMatched, "  design  ");
    auto inMemDesign = RunInMemoryTitleSearch(db, idToData, ftsMatched, "  design  ");
    assert(inMemDesign == baselineDesign);
    assert(inMemDesign.size() == 2);
    assert(inMemDesign[0].pathId == 10);
    assert(inMemDesign[0].preview == "（标题匹配）");
    assert(inMemDesign[1].pathId == 50);
    assert(inMemDesign[1].preview == "First spec body");

    // 2. Wildcard % literal match
    auto baselinePct = RunBaselineSqlTitleSearch(db, idToData, ftsMatched, "100%");
    auto inMemPct = RunInMemoryTitleSearch(db, idToData, ftsMatched, "100%");
    assert(inMemPct == baselinePct);
    assert(inMemPct.size() == 1 && inMemPct[0].pathId == 70);

    // 3. Wildcard _ literal match
    auto baselineUnder = RunBaselineSqlTitleSearch(db, idToData, ftsMatched, "foo_bar");
    auto inMemUnder = RunInMemoryTitleSearch(db, idToData, ftsMatched, "foo_bar");
    assert(inMemUnder == baselineUnder);
    assert(inMemUnder.size() == 1 && inMemUnder[0].pathId == 72);

    // 4. Backslash literal match
    auto baselineSlash = RunBaselineSqlTitleSearch(db, idToData, ftsMatched, "path\\to");
    auto inMemSlash = RunInMemoryTitleSearch(db, idToData, ftsMatched, "path\\to");
    assert(inMemSlash == baselineSlash);
    assert(inMemSlash.size() == 1 && inMemSlash[0].pathId == 74);

    // 5. CJK substring match
    auto baselineCjk = RunBaselineSqlTitleSearch(db, idToData, ftsMatched, "项目计划");
    auto inMemCjk = RunInMemoryTitleSearch(db, idToData, ftsMatched, "项目计划");
    assert(inMemCjk == baselineCjk);
    assert(inMemCjk.size() == 1 && inMemCjk[0].pathId == 75);

    // 6. Unicode case-insensitive match (beyond SQLite's ASCII-only LIKE)
    auto inMemUnicode = RunInMemoryTitleSearch(db, idToData, ftsMatched, "CAFÉ");
    assert(inMemUnicode.size() == 1 && inMemUnicode[0].pathId == 76);

    // 7. Zero unmatched title hits skips NOTES preview query completely
    int queryCount = 0;
    auto zeroHits = RunInMemoryTitleSearch(db, idToData, ftsMatched, "nonexistent_term_xyz", &queryCount);
    assert(zeroHits.empty());
    assert(queryCount == 0);

    sqlite3_close(db);
}

void TestBatchedLookupOver1000TitleHits() {
    sqlite3* db = OpenSchemaDb();
    std::unordered_map<int, TreeNodeData> idToData;

    constexpr int kHitCount = 1250;
    ExecSql(db, "BEGIN TRANSACTION;");
    for (int i = 1; i <= kHitCount; ++i) {
        // Assign reverse noteIds so we also verify pathId ascending ordering across batch boundaries
        int pathId = i;
        int noteId = (kHitCount + 1) - i;
        InsertPathAndNote(
            db,
            idToData,
            pathId,
            noteId,
            "BatchTitleTarget_" + std::to_string(i),
            false,
            false,
            (i % 10 == 0) ? "" : ("Content for note " + std::to_string(i)));
    }
    ExecSql(db, "COMMIT;");

    std::unordered_set<int> ftsMatched;
    int queryCount = 0;
    std::vector<size_t> batchSizes;
    auto results = RunInMemoryTitleSearch(db, idToData, ftsMatched, "batchtitletarget", &queryCount, &batchSizes);

    assert(results.size() == static_cast<size_t>(kHitCount));
    assert(queryCount == 3);
    assert((batchSizes == std::vector<size_t>{ 500, 500, 250 }));
    for (int i = 0; i < kHitCount; ++i) {
        assert(results[static_cast<size_t>(i)].pathId == i + 1);
        if ((i + 1) % 10 == 0) {
            assert(results[static_cast<size_t>(i)].preview == "（标题匹配）");
        } else {
            assert(results[static_cast<size_t>(i)].preview == "Content for note " + std::to_string(i + 1));
        }
    }

    sqlite3_close(db);
}

} // namespace

int main() {
    TestExplainQueryPlanUsesPrimaryKeyOnly();
    TestFunctionalParityAndEdgeCases();
    TestBatchedLookupOver1000TitleHits();
    std::cout << "All global_search_title_match_test checks passed.\n";
    return 0;
}
