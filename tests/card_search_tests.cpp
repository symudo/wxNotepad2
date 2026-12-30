#include "CardViewHelpers.h"
#include "SQLdefs.h"

#include <cassert>
#include <cstring>
#include <iostream>
#include <sqlite3.h>
#include <string>
#include <vector>

namespace {

int TestIsDelimiter(const char* p, int nBytes) {
    if (nBytes < 1) return 0;
    unsigned char c = static_cast<unsigned char>(p[0]);
    return (c == ' ' || c == '\r' || c == '\t' || c == '\n');
}

int TestIsUtf8StartByte(unsigned char c) {
    return (c & 0xC0) != 0x80;
}

int TestUtf8CharLen(const char* p, int nBytes) {
    if (nBytes == 0) return 0;
    unsigned char c = static_cast<unsigned char>(p[0]);
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0 && nBytes >= 2) return 2;
    if ((c & 0xF0) == 0xE0 && nBytes >= 3) return 3;
    if ((c & 0xF8) == 0xF0 && nBytes >= 4) return 4;
    return 1;
}

fts5_api* GetFts5Api(sqlite3* db) {
    fts5_api* pRet = nullptr;
    sqlite3_stmt* pStmt = nullptr;
    if (SQLITE_OK == sqlite3_prepare_v2(db, "SELECT fts5(?1)", -1, &pStmt, nullptr)) {
        sqlite3_bind_pointer(pStmt, 1, static_cast<void*>(&pRet), "fts5_api_ptr", nullptr);
        sqlite3_step(pStmt);
        sqlite3_finalize(pStmt);
    }
    return pRet;
}

int CharCreate(void*, const char**, int, Fts5Tokenizer** ppOut) {
    *ppOut = static_cast<Fts5Tokenizer*>(sqlite3_malloc(sizeof(void*)));
    return *ppOut ? SQLITE_OK : SQLITE_NOMEM;
}

void CharDelete(Fts5Tokenizer* pTokenizer) {
    sqlite3_free(pTokenizer);
}

int CharTokenize(
    Fts5Tokenizer*,
    void* pCtx,
    int,
    const char* pText,
    int nText,
    int (*xToken)(void*, int, const char*, int, int, int)
) {
    int i = 0;
    while (i < nText) {
        while (i < nText && !TestIsUtf8StartByte(static_cast<unsigned char>(pText[i]))) {
            ++i;
        }
        if (i >= nText) break;
        int nCharBytes = TestUtf8CharLen(pText + i, nText - i);
        if (nCharBytes == 0) break;
        if (!TestIsDelimiter(pText + i, nCharBytes)) {
            int rc = xToken(pCtx, 0, pText + i, nCharBytes, i, i + nCharBytes);
            if (rc != SQLITE_OK) return rc;
        }
        i += nCharBytes;
    }
    return SQLITE_OK;
}

bool RegisterCharTokenizer(sqlite3* db) {
    fts5_api* api = GetFts5Api(db);
    if (!api) return false;
    static fts5_tokenizer mod = { CharCreate, CharDelete, CharTokenize };
    return api->xCreateTokenizer(api, "char", nullptr, &mod, nullptr) == SQLITE_OK;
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

void TestParseHighlightedSnippet() {
    using namespace CardViewHelpers;

    // 1. Empty string
    assert(ParseHighlightedSnippet("").empty());

    // 2. Plain text without markers
    {
        auto segs = ParseHighlightedSnippet("hello <b>world</b>");
        assert(segs.size() == 1);
        assert(segs[0].text == "hello <b>world</b>");
        assert(!segs[0].highlighted);
    }

    // 3. Single and multiple highlighted segments (including UTF-8 Chinese)
    {
        std::string s = "前缀 ";
        s.push_back(kFtsHighlightStart);
        s += "关键";
        s.push_back(kFtsHighlightEnd);
        s += " 中间 ";
        s.push_back(kFtsHighlightStart);
        s += "FTS5";
        s.push_back(kFtsHighlightEnd);
        s += " 后缀";

        auto segs = ParseHighlightedSnippet(s);
        assert(segs.size() == 5);
        assert(segs[0].text == "前缀 " && !segs[0].highlighted);
        assert(segs[1].text == "关键" && segs[1].highlighted);
        assert(segs[2].text == " 中间 " && !segs[2].highlighted);
        assert(segs[3].text == "FTS5" && segs[3].highlighted);
        assert(segs[4].text == " 后缀" && !segs[4].highlighted);
        assert(StripHighlightMarkers(s) == "前缀 关键 中间 FTS5 后缀");
    }

    // 4. Adjacent highlighted segments coalesce cleanly
    {
        std::string s;
        s.push_back(kFtsHighlightStart);
        s += "你";
        s.push_back(kFtsHighlightEnd);
        s.push_back(kFtsHighlightStart);
        s += "好";
        s.push_back(kFtsHighlightEnd);

        auto segs = ParseHighlightedSnippet(s);
        assert(segs.size() == 1);
        assert(segs[0].text == "你好");
        assert(segs[0].highlighted);
    }

    // 5. Unclosed start marker and stray end marker
    {
        std::string s = "a";
        s.push_back(kFtsHighlightEnd);
        s += "b";
        s.push_back(kFtsHighlightStart);
        s += "cd";

        auto segs = ParseHighlightedSnippet(s);
        assert(segs.size() == 2);
        assert(segs[0].text == "ab" && !segs[0].highlighted);
        assert(segs[1].text == "cd" && segs[1].highlighted);
    }
}

void TestMergeAndRankSearchResults() {
    using namespace CardViewHelpers;

    std::vector<SearchResultEntry> ftsHits = {
        // Less relevant FTS hit with smaller ID
        SearchResultEntry{ 10, 100, "Weekly Notes", "...\x1Esqlite\x1F...", "2026-01-01 00:00:00", true, false, -0.45 },
        // More relevant FTS hit with larger ID (more negative bm25 = better)
        SearchResultEntry{ 25, 250, "Database Guide", "...\x1Esqlite\x1F \x1Esqlite\x1F...", "2026-01-02 00:00:00", true, false, -2.80 },
        // Exact title match that also matched FTS
        SearchResultEntry{ 30, 300, "SQLite", "...\x1Esqlite\x1F overview...", "2026-01-03 00:00:00", true, false, -0.90 }
    };

    std::vector<SearchResultEntry> titleHits = {
        // Duplicate of pathId 30 (must be deduplicated, keeping FTS snippet)
        SearchResultEntry{ 30, 300, "SQLite", "plain content", "2026-01-03 00:00:00", false, false, 0.0 },
        // Exact title match without FTS body match
        SearchResultEntry{ 5, 50, "sqlite", "（标题匹配）", "2026-01-04 00:00:00", false, false, 0.0 },
        // Partial title-only match
        SearchResultEntry{ 12, 120, "My SQLite Cheatsheet", "empty body", "2026-01-05 00:00:00", false, false, 0.0 }
    };

    auto merged = MergeAndRankSearchResults(ftsHits, titleHits, "sqlite");
    assert(merged.size() == 5);

    // Tier 0: Exact title matches first (FTS-matched one first with preserved snippet, then title-only exact match)
    assert(merged[0].pathId == 30);
    assert(merged[0].fromFts);
    assert(merged[0].exactTitleMatch);
    assert(merged[0].preview.find(kFtsHighlightStart) != std::string::npos);

    assert(merged[1].pathId == 5);
    assert(!merged[1].fromFts);
    assert(merged[1].exactTitleMatch);

    // Tier 1: Remaining FTS hits ordered by bm25 ASC (-2.80 before -0.45, even though 25 > 10)
    assert(merged[2].pathId == 25);
    assert(merged[2].fromFts);
    assert(merged[3].pathId == 10);
    assert(merged[3].fromFts);

    // Tier 2: Partial title-only match last
    assert(merged[4].pathId == 12);
    assert(!merged[4].fromFts);
}

void TestSqliteFts5Bm25AndSnippet() {
    sqlite3* db = nullptr;
    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);
    assert(RegisterCharTokenizer(db));

    ExecSql(db, SQLITE_CREATE_TABLE_PATHS);
    ExecSql(db, SQLITE_CREATE_TABLE_NOTES);
    ExecSql(db, SQLITE_CREATE_VIRTUAL_TABLE_NOTES_FTS);
    ExecSql(db, SQLITE_CREATE_TRIGGER_NOTES_AI);
    ExecSql(db, SQLITE_CREATE_TRIGGER_NOTES_AU);
    ExecSql(db, SQLITE_CREATE_TRIGGER_NOTES_AD);

    // Path 1: long note mentioning "算法" only once
    ExecSql(db, "INSERT INTO PATHS(ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES (1, '杂记', -2, 0, 0, 0, 1, 0);");
    ExecSql(db, "INSERT INTO NOTES(ID, PATH_ID, CONTENT) VALUES (1, 1, '这是一篇很长的日常记录，里面写了很多无关的文字内容，最后顺便提了一下算法，然后又继续写了很多其他的琐碎事项用来拉长整篇笔记的长度。');");

    // Path 2: concise note focused heavily on "算法" (should rank ABOVE Path 1 by bm25 despite higher ID)
    ExecSql(db, "INSERT INTO PATHS(ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES (2, '复习提纲', -2, 0, 1, 0, 2, 0);");
    ExecSql(db, "INSERT INTO NOTES(ID, PATH_ID, CONTENT) VALUES (2, 2, '动态规划算法、排序算法和图论算法是核心算法。');");

    // Path 3: trashed note mentioning "算法" (must be excluded)
    ExecSql(db, "INSERT INTO PATHS(ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES (3, '已删除', -3, 0, 2, 0, 3, 1);");
    ExecSql(db, "INSERT INTO NOTES(ID, PATH_ID, CONTENT) VALUES (3, 3, '算法算法算法');");

    const char* sql =
        "SELECT p.ID, snippet(NOTES_FTS, 0, char(30), char(31), '...', 24) AS preview, bm25(NOTES_FTS) AS rank "
        "FROM NOTES_FTS "
        "JOIN NOTES n ON NOTES_FTS.rowid = n.ID "
        "JOIN PATHS p ON n.PATH_ID = p.ID "
        "WHERE p.TRASHED = 0 AND NOTES_FTS MATCH '\"算法\"' "
        "ORDER BY bm25(NOTES_FTS) ASC, p.ID ASC;";

    sqlite3_stmt* stmt = nullptr;
    assert(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK);

    std::vector<int> ids;
    std::vector<std::string> previews;
    std::vector<double> scores;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ids.push_back(sqlite3_column_int(stmt, 0));
        const unsigned char* prev = sqlite3_column_text(stmt, 1);
        previews.emplace_back(prev ? reinterpret_cast<const char*>(prev) : "");
        scores.push_back(sqlite3_column_double(stmt, 2));
    }
    sqlite3_finalize(stmt);
    sqlite3_close(db);

    assert(ids.size() == 2);
    // Path 2 must rank ahead of Path 1 due to bm25 relevance
    assert(ids[0] == 2);
    assert(ids[1] == 1);
    assert(scores[0] < scores[1]);

    // Verify highlight markers are present and parse cleanly
    for (const auto& preview : previews) {
        auto segs = CardViewHelpers::ParseHighlightedSnippet(preview);
        bool sawHighlight = false;
        for (const auto& seg : segs) {
            if (seg.highlighted && seg.text.find("算法") != std::string::npos) {
                sawHighlight = true;
            }
        }
        assert(sawHighlight);
    }
}

void TestNavigationResizeAndTokens() {
    using namespace CardViewHelpers;

    // Navigation on empty list
    assert(ComputeNextCardSelection(-1, 0, CardNavAction::Next) == -1);
    assert(ComputeNextCardSelection(0, 0, CardNavAction::Previous) == -1);

    // Navigation on 3-card list
    assert(ComputeNextCardSelection(-1, 3, CardNavAction::Next) == 0);
    assert(ComputeNextCardSelection(-1, 3, CardNavAction::Previous) == 0);
    assert(ComputeNextCardSelection(0, 3, CardNavAction::Next) == 1);
    assert(ComputeNextCardSelection(2, 3, CardNavAction::Next) == 2);
    assert(ComputeNextCardSelection(0, 3, CardNavAction::Previous) == 0);
    assert(ComputeNextCardSelection(2, 3, CardNavAction::Previous) == 1);
    assert(ComputeNextCardSelection(1, 3, CardNavAction::First) == 0);
    assert(ComputeNextCardSelection(0, 3, CardNavAction::Last) == 2);

    // Resize width skip
    assert(!ShouldRelayoutForWidth(0, 400));
    assert(!ShouldRelayoutForWidth(-10, 400));
    assert(!ShouldRelayoutForWidth(400, 400));
    assert(ShouldRelayoutForWidth(420, 400));
    assert(ShouldRelayoutForWidth(400, -1));

    // Jump token extraction
    auto toks = ExtractSearchJumpTokens("  wxWidgets \t FTS5\n排名 ");
    assert(toks.size() == 3);
    assert(toks[0] == "wxWidgets");
    assert(toks[1] == "FTS5");
    assert(toks[2] == "排名");
}

} // namespace

int main() {
    TestParseHighlightedSnippet();
    TestMergeAndRankSearchResults();
    TestSqliteFts5Bm25AndSnippet();
    TestNavigationResizeAndTokens();
    std::cout << "All card_search_tests passed!\n";
    return 0;
}
