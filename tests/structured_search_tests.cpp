#include "Fts5CharTokenizer.h"
#include "SQLdefs.h"
#include "SearchAndVersionHelper.h"
#include "StructuredSearch.h"

#include <cassert>
#include <iostream>
#include <sqlite3.h>
#include <string>
#include <vector>

namespace {

void ExecSql(sqlite3* db, const char* sql) {
    char* err = nullptr;
    int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::cerr << "SQL error: " << (err ? err : sqlite3_errmsg(db)) << "\nSQL: " << sql << "\n";
        sqlite3_free(err);
        assert(false);
    }
}

sqlite3* OpenFullTestDb() {
    sqlite3* db = nullptr;
    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);
    char* err = nullptr;
    assert(register_char_tokenizer(db, &err) == SQLITE_OK);
    assert(err == nullptr);

    ExecSql(db, SQLITE_CREATE_TABLE_PATHS);
    ExecSql(db, SQLITE_CREATE_TABLE_NOTES);
    ExecSql(db, SQLITE_CREATE_TABLE_NOTE_REVISIONS);
    ExecSql(db, SQLITE_CREATE_TABLE_TAGS);
    ExecSql(db, SQLITE_CREATE_TABLE_PATHS_TAGS);
    ExecSql(db, SQLITE_CREATE_CORE_INDEXES);
    ExecSql(db, SQLITE_CREATE_VIRTUAL_TABLE_NOTES_FTS);
    ExecSql(db, SQLITE_CREATE_TRIGGER_NOTES_AI);
    ExecSql(db, SQLITE_CREATE_TRIGGER_NOTES_AU);
    ExecSql(db, SQLITE_CREATE_TRIGGER_NOTES_AD);
    return db;
}

void InsertFolder(sqlite3* db, int id, int parentId, const std::string& name, bool trashed = false) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) "
        "VALUES (?, ?, ?, 1, 0, 0, -1, ?);";
    assert(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 1, id) == SQLITE_OK);
    assert(sqlite3_bind_text(stmt, 2, name.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 3, parentId) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 4, trashed ? 1 : 0) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
}

void InsertNote(
    sqlite3* db,
    int pathId,
    int parentId,
    int noteId,
    const std::string& title,
    const std::optional<std::string>& content,
    const std::string& createTime = "2026-12-01 10:00:00",
    const std::string& modifyTime = "2026-12-01 12:00:00",
    bool trashed = false
) {
    sqlite3_stmt* stmt = nullptr;
    const char* sqlPath =
        "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) "
        "VALUES (?, ?, ?, 0, 0, 0, ?, ?);";
    assert(sqlite3_prepare_v2(db, sqlPath, -1, &stmt, nullptr) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 1, pathId) == SQLITE_OK);
    assert(sqlite3_bind_text(stmt, 2, title.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 3, parentId) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 4, noteId) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 5, trashed ? 1 : 0) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);

    const char* sqlNote =
        "INSERT INTO NOTES (ID, PATH_ID, CONTENT, CREATE_TIME, MODIFY_TIME) VALUES (?, ?, ?, ?, ?);";
    assert(sqlite3_prepare_v2(db, sqlNote, -1, &stmt, nullptr) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 1, noteId) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 2, pathId) == SQLITE_OK);
    if (content.has_value()) {
        assert(sqlite3_bind_text(stmt, 3, content->c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK);
    } else {
        assert(sqlite3_bind_null(stmt, 3) == SQLITE_OK);
    }
    assert(sqlite3_bind_text(stmt, 4, createTime.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK);
    assert(sqlite3_bind_text(stmt, 5, modifyTime.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
}

void InsertTag(sqlite3* db, int tagId, const std::string& tagName) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT INTO TAGS (ID, TAG_NAME) VALUES (?, ?);";
    assert(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 1, tagId) == SQLITE_OK);
    assert(sqlite3_bind_text(stmt, 2, tagName.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
}

void AttachTag(sqlite3* db, int pathId, int tagId) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT INTO PATHS_TAGS (PATH_ID, TAG_ID) VALUES (?, ?);";
    assert(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 1, pathId) == SQLITE_OK);
    assert(sqlite3_bind_int(stmt, 2, tagId) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
}

std::vector<int> ExtractPathIds(const std::vector<CardViewHelpers::SearchResultEntry>& entries) {
    std::vector<int> ids;
    ids.reserve(entries.size());
    for (const auto& e : entries) {
        ids.push_back(e.pathId);
    }
    return ids;
}

void TestParserOperatorsAndQuotes() {
    using namespace StructuredSearch;

    // 1. All operators combined with quoted values (UTC+8 = +480)
    {
        auto q = ParseStructuredSearchQuery(
            "release tag:work tag:\"project alpha\" -tag:\"on hold\" "
            "folder:\"Work/Projects\" title:\"Q4 Plan\" "
            "created:2026-12-01..2026-12-31 updated:>=2026-12-15 "
            "-draft -\"work in progress\" \"exact phrase\"",
            480
        );
        assert(q.hasOperators);
        assert(q.hasQuotedFreeTerms);
        assert(q.HasFreeTerms());
        assert(q.HasAnyFilter());
        assert(!q.IsFilterOnly());

        assert((q.freeTerms == std::vector<std::string>{ "release", "exact phrase" }));
        assert((q.includeTags == std::vector<std::string>{ "work", "project alpha" }));
        assert((q.excludeTags == std::vector<std::string>{ "on hold" }));
        assert((q.folders == std::vector<std::string>{ "Work/Projects" }));
        assert((q.titleTerms == std::vector<std::string>{ "Q4 Plan" }));
        assert((q.excludeTerms == std::vector<std::string>{ "draft", "work in progress" }));

        assert(q.createdFilters.size() == 1);
        assert(q.createdFilters[0].op == DateFilterOp::Range);
        assert(q.createdFilters[0].utcMinInclusive == "2026-11-30 16:00:00");
        assert(q.createdFilters[0].utcMaxExclusive == "2026-12-31 16:00:00");

        assert(q.updatedFilters.size() == 1);
        assert(q.updatedFilters[0].op == DateFilterOp::GreaterOrEqual);
        assert(q.updatedFilters[0].utcMinInclusive == "2026-12-14 16:00:00");
        assert(!q.updatedFilters[0].utcMaxExclusive.has_value());

        assert(q.BuildFts5QueryUtf8() == "\"release\" \"exact phrase\"");
    }

    // 2. Case-insensitive operator keys and all date comparison prefixes (UTC-8 = -480)
    {
        auto q = ParseStructuredSearchQuery(
            "TAG:Meeting -TAG:Archive FOLDER:Notes TITLE:Spec "
            "CREATED:2024-02-29 UPDATED:>2026-01-01 UPDATED:<=2026-01-31 CREATED:<2026-02-01",
            -480
        );
        assert(q.IsFilterOnly());
        assert((q.includeTags == std::vector<std::string>{ "Meeting" }));
        assert((q.excludeTags == std::vector<std::string>{ "Archive" }));
        assert((q.folders == std::vector<std::string>{ "Notes" }));
        assert((q.titleTerms == std::vector<std::string>{ "Spec" }));

        assert(q.createdFilters.size() == 2);
        // Leap day 2024-02-29 in UTC-8 -> [2024-02-29 08:00:00, 2024-03-01 08:00:00)
        assert(q.createdFilters[0].op == DateFilterOp::ExactDay);
        assert(q.createdFilters[0].utcMinInclusive == "2024-02-29 08:00:00");
        assert(q.createdFilters[0].utcMaxExclusive == "2024-03-01 08:00:00");
        // <2026-02-01 in UTC-8 -> < 2026-02-01 08:00:00
        assert(q.createdFilters[1].op == DateFilterOp::LessThan);
        assert(!q.createdFilters[1].utcMinInclusive.has_value());
        assert(q.createdFilters[1].utcMaxExclusive == "2026-02-01 08:00:00");

        assert(q.updatedFilters.size() == 2);
        // >2026-01-01 in UTC-8 -> >= 2026-01-02 08:00:00
        assert(q.updatedFilters[0].op == DateFilterOp::GreaterThan);
        assert(q.updatedFilters[0].utcMinInclusive == "2026-01-02 08:00:00");
        // <=2026-01-31 in UTC-8 -> < 2026-02-01 08:00:00
        assert(q.updatedFilters[1].op == DateFilterOp::LessOrEqual);
        assert(q.updatedFilters[1].utcMaxExclusive == "2026-02-01 08:00:00");
    }

    // 3. Fallback literal tokens for unrecognized operators and invalid syntax
    {
        auto q = ParseStructuredSearchQuery(
            "http://example.com foo:bar 12:30 tag: -tag: folder: title: - "
            "created:2026-02-29 updated:not-a-date created:2026-12-31..2026-12-01",
            0
        );
        assert(!q.hasOperators);
        assert(!q.HasAnyFilter());
        assert(q.freeTerms.size() == 11);
        assert(q.freeTerms[0] == "http://example.com");
        assert(q.freeTerms[1] == "foo:bar");
        assert(q.freeTerms[2] == "12:30");
        assert(q.freeTerms[3] == "tag:");
        assert(q.freeTerms[4] == "-tag:");
        assert(q.freeTerms[5] == "folder:");
        assert(q.freeTerms[6] == "title:");
        assert(q.freeTerms[7] == "-");
        assert(q.freeTerms[8] == "created:2026-02-29");
        assert(q.freeTerms[9] == "updated:not-a-date");
        assert(q.freeTerms[10] == "created:2026-12-31..2026-12-01");
    }

    // 4. Plain-text FTS5 parity with BuildFts5QueryUtf8
    {
        const std::string plain = "  wxWidgets   FTS5 中文测试  ";
        auto q = ParseStructuredSearchQuery(plain);
        assert(!q.hasOperators);
        assert(!q.hasQuotedFreeTerms);
        assert(q.BuildFts5QueryUtf8() == BuildFts5QueryUtf8(plain));
    }
}

void TestTagIntersectionAndExclusion() {
    sqlite3* db = OpenFullTestDb();

    InsertTag(db, 1, "work");
    InsertTag(db, 2, "meeting");
    InsertTag(db, 3, "q4");
    InsertTag(db, 4, "project alpha");

    InsertNote(db, 10, -2, 10, "Release Notes", "Final release checklist for Q4.", "2026-12-01 09:00:00", "2026-12-10 10:00:00");
    InsertNote(db, 11, -2, 11, "Release Draft", "Draft release notes for review.", "2026-12-01 09:00:00", "2026-12-11 10:00:00");
    InsertNote(db, 12, -2, 12, "Weekly Sync", "Discussed Q4 milestones.", "2026-12-01 09:00:00", "2026-12-15 10:00:00");
    InsertNote(db, 13, -2, 13, "Q4 Planning", "Older meeting notes.", "2026-11-15 09:00:00", "2026-11-20 10:00:00");
    InsertNote(db, 14, -2, 14, "Trashed Release", "Final release in trash.", "2026-12-01 09:00:00", "2026-12-20 10:00:00", true);
    InsertNote(db, 15, -2, 15, "Alpha Kickoff", "Project kickoff summary.", "2026-12-02 09:00:00", "2026-12-18 10:00:00");

    AttachTag(db, 10, 1); // work
    AttachTag(db, 11, 1); // work
    AttachTag(db, 12, 2); // meeting
    AttachTag(db, 12, 3); // q4
    AttachTag(db, 13, 2); // meeting
    AttachTag(db, 13, 3); // q4
    AttachTag(db, 14, 1); // work (trashed)
    AttachTag(db, 15, 2); // meeting
    AttachTag(db, 15, 3); // q4
    AttachTag(db, 15, 4); // project alpha

    // Scenario 1: release tag:work -draft -> only note 10 (11 excluded by -draft, 14 trashed)
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("release tag:work -draft", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert((ExtractPathIds(res) == std::vector<int>{ 10 }));
    }

    // Scenario 2: tag:meeting tag:q4 updated:>=2026-12-01 -> notes 15 then 12 (ordered by MODIFY_TIME DESC)
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("tag:meeting tag:q4 updated:>=2026-12-01", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert((ExtractPathIds(res) == std::vector<int>{ 15, 12 }));
    }

    // Quoted tag + -tag exclusion
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("tag:meeting -tag:\"project alpha\"", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert((ExtractPathIds(res) == std::vector<int>{ 12, 13 }));
    }

    // Case-insensitive tag match
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("tag:WORK", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert((ExtractPathIds(res) == std::vector<int>{ 11, 10 }));
    }

    sqlite3_close(db);
}

void TestFolderSubtreeScoping() {
    sqlite3* db = OpenFullTestDb();

    // Folder hierarchy:
    //   1: Work
    //      2: Projects
    //         3: Subproject
    //   4: Personal
    //      5: Projects
    //   6: Work Notes (with space)
    //   7: TrashedFolder (trashed)
    InsertFolder(db, 1, -2, "Work");
    InsertFolder(db, 2, 1, "Projects");
    InsertFolder(db, 3, 2, "Subproject");
    InsertFolder(db, 4, -2, "Personal");
    InsertFolder(db, 5, 4, "Projects");
    InsertFolder(db, 6, -2, "Work Notes");
    InsertFolder(db, 7, -2, "Projects", true);

    InsertNote(db, 101, 1, 101, "Work Overview", "General budget overview.");
    InsertNote(db, 102, 2, 102, "Project Plan", "Main budget allocation.");
    InsertNote(db, 103, 3, 103, "Nested Spec", "Subproject budget details.");
    InsertNote(db, 104, 5, 104, "Home Remodel", "Personal project budget.");
    InsertNote(db, 105, 6, 105, "Meeting", "Quarterly budget notes.");
    InsertNote(db, 106, 7, 106, "Old Budget", "Trashed folder budget.");
    InsertNote(db, 107, 3, 107, "Budget Title Only", "No keyword in body.");

    // folder:Projects budget -> 102 (Work/Projects), 103 (Work/Projects/Subproject), 104 (Personal/Projects), 107 (title match in Subproject)
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("folder:Projects budget", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        auto ids = ExtractPathIds(res);
        assert(ids.size() == 4);
        assert(std::find(ids.begin(), ids.end(), 102) != ids.end());
        assert(std::find(ids.begin(), ids.end(), 103) != ids.end());
        assert(std::find(ids.begin(), ids.end(), 104) != ids.end());
        assert(std::find(ids.begin(), ids.end(), 107) != ids.end());
        assert(std::find(ids.begin(), ids.end(), 101) == ids.end());
        assert(std::find(ids.begin(), ids.end(), 105) == ids.end());
        assert(std::find(ids.begin(), ids.end(), 106) == ids.end());
    }

    // folder:"Work/Projects" budget -> only 102, 103, 107 (excludes 104 in Personal/Projects)
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("folder:\"Work/Projects\" budget", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        auto ids = ExtractPathIds(res);
        assert(ids.size() == 3);
        assert(std::find(ids.begin(), ids.end(), 102) != ids.end());
        assert(std::find(ids.begin(), ids.end(), 103) != ids.end());
        assert(std::find(ids.begin(), ids.end(), 107) != ids.end());
        assert(std::find(ids.begin(), ids.end(), 104) == ids.end());
    }

    // Quoted folder name with space
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("folder:\"Work Notes\"", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert((ExtractPathIds(res) == std::vector<int>{ 105 }));
    }

    // Nonexistent folder returns empty immediately
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("folder:DoesNotExist budget", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert(res.empty());
    }

    sqlite3_close(db);
}

void TestDateFiltersAcrossLocalUtcBoundaries() {
    sqlite3* db = OpenFullTestDb();

    // Test with UTC+8 (+480):
    // Local 2026-12-01 is [2026-11-30 16:00:00 UTC, 2026-12-01 16:00:00 UTC)
    InsertNote(db, 1, -2, 1, "Before Midnight Local", "Body", "2026-11-30 15:59:59", "2026-11-30 15:59:59");
    InsertNote(db, 2, -2, 2, "Exact Midnight Local", "Body", "2026-11-30 16:00:00", "2026-11-30 16:00:00");
    InsertNote(db, 3, -2, 3, "End of Day Local", "Body", "2026-12-01 15:59:59", "2026-12-01 15:59:59");
    InsertNote(db, 4, -2, 4, "Next Day Midnight Local", "Body", "2026-12-01 16:00:00", "2026-12-01 16:00:00");

    // Exact day created:2026-12-01 in UTC+8 -> notes 3, 2 (MODIFY_TIME DESC)
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("created:2026-12-01", 480);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert((ExtractPathIds(res) == std::vector<int>{ 3, 2 }));
    }

    // updated:>2026-12-01 in UTC+8 -> only note 4
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("updated:>2026-12-01", 480);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert((ExtractPathIds(res) == std::vector<int>{ 4 }));
    }

    // created:<2026-12-01 in UTC+8 -> only note 1
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("created:<2026-12-01", 480);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert((ExtractPathIds(res) == std::vector<int>{ 1 }));
    }

    // Range created:2026-11-30..2026-12-01 in UTC+8 -> notes 3, 2, 1
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("created:2026-11-30..2026-12-01", 480);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert((ExtractPathIds(res) == std::vector<int>{ 3, 2, 1 }));
    }

    sqlite3_close(db);
}

void TestTitleFilterAndExclusionInBodyAndTitle() {
    sqlite3* db = OpenFullTestDb();

    InsertNote(db, 1, -2, 1, "Release Plan", "Contains release details.", "2026-12-01 00:00:00", "2026-12-01 10:00:00");
    InsertNote(db, 2, -2, 2, "Release Draft", "Contains release details without excluded body word.", "2026-12-01 00:00:00", "2026-12-02 10:00:00");
    InsertNote(db, 3, -2, 3, "Release Final", "Body mentions DRAFT in uppercase.", "2026-12-01 00:00:00", "2026-12-03 10:00:00");
    InsertNote(db, 4, -2, 4, "Release Empty Body", std::nullopt, "2026-12-01 00:00:00", "2026-12-04 10:00:00");
    InsertNote(db, 5, -2, 5, "Café Release", "Unicode title test.", "2026-12-01 00:00:00", "2026-12-05 10:00:00");
    InsertNote(db, 6, -2, 6, "Discount 100% Release", "Special 100% promo.", "2026-12-01 00:00:00", "2026-12-06 10:00:00");
    InsertNote(db, 7, -2, 7, "Discount 1000 Release", "Special 1000 promo.", "2026-12-01 00:00:00", "2026-12-07 10:00:00");

    // -draft excludes both note 2 (title) and note 3 (body, case-insensitive), while keeping NULL content note 4
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("release -draft", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        auto ids = ExtractPathIds(res);
        assert(std::find(ids.begin(), ids.end(), 1) != ids.end());
        assert(std::find(ids.begin(), ids.end(), 4) != ids.end());
        assert(std::find(ids.begin(), ids.end(), 2) == ids.end());
        assert(std::find(ids.begin(), ids.end(), 3) == ids.end());
    }

    // Unicode title exclusion: -CAFÉ excludes "Café Release" (5)
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("release -CAFÉ", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        auto ids = ExtractPathIds(res);
        assert(std::find(ids.begin(), ids.end(), 5) == ids.end());
        assert(std::find(ids.begin(), ids.end(), 1) != ids.end());
    }

    // LIKE wildcard escaping in exclusion: -100% excludes 6 but NOT 7
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("release -100%", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        auto ids = ExtractPathIds(res);
        assert(std::find(ids.begin(), ids.end(), 6) == ids.end());
        assert(std::find(ids.begin(), ids.end(), 7) != ids.end());
    }

    // title: filter-only ordered by MODIFY_TIME DESC
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("title:discount", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert((ExtractPathIds(res) == std::vector<int>{ 7, 6 }));
    }

    // title: combined with free-text keyword
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("title:plan details", 0);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert((ExtractPathIds(res) == std::vector<int>{ 1 }));
    }

    sqlite3_close(db);
}

void TestPlainTextRankingParityAndSqlInjectionSafety() {
    sqlite3* db = OpenFullTestDb();

    // Path 1: long note mentioning "算法" once
    InsertNote(
        db, 1, -2, 1, "杂记",
        "这是一篇很长的日常记录，里面写了很多无关的文字内容，最后顺便提了一下算法，然后又继续写了很多其他的琐碎事项用来拉长整篇笔记的长度。",
        "2026-12-01 00:00:00", "2026-12-01 00:00:00"
    );
    // Path 2: concise note focused on "算法" (better bm25 than Path 1)
    InsertNote(
        db, 2, -2, 2, "复习提纲",
        "动态规划算法、排序算法和图论算法是核心算法。",
        "2026-12-01 00:00:00", "2026-12-02 00:00:00"
    );
    // Path 3: exact title match "算法" without body match -> Tier 0
    InsertNote(
        db, 3, -2, 3, "算法",
        "",
        "2026-12-01 00:00:00", "2026-12-03 00:00:00"
    );
    // Path 4: partial title-only match -> Tier 2
    InsertNote(
        db, 4, -2, 4, "常见算法笔记",
        "空内容",
        "2026-12-01 00:00:00", "2026-12-04 00:00:00"
    );

    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery("算法", 0);
        assert(!parsed.hasOperators);
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        // Expected ranking:
        //   Tier 0: exact title match (3)
        //   Tier 1: FTS5 bm25 ASC (2 before 1)
        //   Tier 2: partial title-only match (4)
        assert((ExtractPathIds(res) == std::vector<int>{ 3, 2, 1, 4 }));
        assert(res[0].preview == "（标题匹配）");
        assert(res[1].fromFts && res[1].preview.find(CardViewHelpers::kFtsHighlightStart) != std::string::npos);
        assert(res[2].fromFts);
        assert(!res[3].fromFts);
    }

    // SQL injection resilience
    {
        auto parsed = StructuredSearch::ParseStructuredSearchQuery(
            "tag:\"a' OR 1=1; DROP TABLE NOTES;--\" folder:\"' OR 1=1\" -\"'; DELETE FROM PATHS;--\"",
            0
        );
        auto res = StructuredSearch::ExecuteStructuredGlobalSearch(db, parsed);
        assert(res.empty());

        // Verify tables are completely intact
        auto checkParsed = StructuredSearch::ParseStructuredSearchQuery("算法", 0);
        auto checkRes = StructuredSearch::ExecuteStructuredGlobalSearch(db, checkParsed);
        assert(checkRes.size() == 4);
    }

    sqlite3_close(db);
}

} // namespace

int main() {
    TestParserOperatorsAndQuotes();
    TestTagIntersectionAndExclusion();
    TestFolderSubtreeScoping();
    TestDateFiltersAcrossLocalUtcBoundaries();
    TestTitleFilterAndExclusionInBodyAndTitle();
    TestPlainTextRankingParityAndSqlInjectionSafety();
    std::cout << "All structured_search_tests passed.\n";
    return 0;
}
