#include "NoteLinkHelper.h"

#ifdef NOTE_LINK_TESTS_WITH_SQLITE
#include "NoteLinkDb.h"
#endif

#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <tuple>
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

void TestParseWikiLinksAndAliases() {
    const std::string text =
        "See [[Project Plan]] and [[Design Doc|Architecture]] plus [[  Spaced Title | My Alias  ]].\n"
        "CJK: [[工作计划]] and [[会议记录|周会]].\n"
        "Nested: [[[InnerNote]]].\n"
        "Invalid: [[]] [[   ]] [[multi\nline]] [[unclosed [bad]].";

    auto links = NoteLinkHelper::ParseNoteLinks(text);
    EXPECT_EQ(links.size(), 6u);

    EXPECT_EQ(links[0].kind, NoteLinkHelper::NoteLinkKind::WikiLink);
    EXPECT_EQ(links[0].targetTitle, "Project Plan");
    EXPECT_EQ(links[0].alias, "");
    EXPECT_EQ(links[0].rawText, "[[Project Plan]]");
    EXPECT_EQ(text.substr(links[0].byteStart, links[0].byteLength), "[[Project Plan]]");

    EXPECT_EQ(links[1].kind, NoteLinkHelper::NoteLinkKind::WikiLink);
    EXPECT_EQ(links[1].targetTitle, "Design Doc");
    EXPECT_EQ(links[1].alias, "Architecture");
    EXPECT_EQ(links[1].rawText, "[[Design Doc|Architecture]]");

    EXPECT_EQ(links[2].targetTitle, "Spaced Title");
    EXPECT_EQ(links[2].alias, "My Alias");

    EXPECT_EQ(links[3].targetTitle, "工作计划");
    EXPECT_EQ(links[3].alias, "");

    EXPECT_EQ(links[4].targetTitle, "会议记录");
    EXPECT_EQ(links[4].alias, "周会");

    EXPECT_EQ(links[5].targetTitle, "InnerNote");
    EXPECT_EQ(links[5].rawText, "[[InnerNote]]");
}

void TestParseNoteUris() {
    const std::string text =
        "Direct note://42 and uppercase NOTE://108, in parens (note://7).\n"
        "Invalid: note://0 note://abc note://12abc xnote://9 http://note://5 note://";

    auto links = NoteLinkHelper::ParseNoteLinks(text);
    EXPECT_EQ(links.size(), 3u);

    EXPECT_EQ(links[0].kind, NoteLinkHelper::NoteLinkKind::NoteUri);
    EXPECT_EQ(links[0].targetPathId, 42);
    EXPECT_EQ(links[0].rawText, "note://42");

    EXPECT_EQ(links[1].kind, NoteLinkHelper::NoteLinkKind::NoteUri);
    EXPECT_EQ(links[1].targetPathId, 108);
    EXPECT_EQ(links[1].rawText, "NOTE://108");

    EXPECT_EQ(links[2].kind, NoteLinkHelper::NoteLinkKind::NoteUri);
    EXPECT_EQ(links[2].targetPathId, 7);
    EXPECT_EQ(links[2].rawText, "note://7");

    auto single = NoteLinkHelper::ParseSingleNoteLink("note://99");
    EXPECT_TRUE(single.has_value());
    EXPECT_EQ(single->targetPathId, 99);

    auto badSingle = NoteLinkHelper::ParseSingleNoteLink("note://99 extra");
    EXPECT_FALSE(badSingle.has_value());
}

void TestWikiLinkAutocompleteTrigger() {
    // Immediate "[[" trigger
    auto t1 = NoteLinkHelper::FindWikiLinkAutocompleteQuery("Hello [[", 8);
    EXPECT_TRUE(t1.has_value());
    EXPECT_EQ(t1->openBracketOffset, 6u);
    EXPECT_EQ(t1->query, "");

    // Typing filter query (including UTF-8 CJK)
    const std::string line2 = "Ref [[工作";
    auto t2 = NoteLinkHelper::FindWikiLinkAutocompleteQuery(line2, line2.size());
    EXPECT_TRUE(t2.has_value());
    EXPECT_EQ(t2->openBracketOffset, 4u);
    EXPECT_EQ(t2->query, "工作");

    // Closed wikilink should not trigger
    auto t3 = NoteLinkHelper::FindWikiLinkAutocompleteQuery("Ref [[Done]] ", 13);
    EXPECT_FALSE(t3.has_value());

    // After pipe alias separator should not trigger
    auto t4 = NoteLinkHelper::FindWikiLinkAutocompleteQuery("Ref [[Target|Al", 15);
    EXPECT_FALSE(t4.has_value());

    // Single '[' should not trigger
    auto t5 = NoteLinkHelper::FindWikiLinkAutocompleteQuery("Array[0", 7);
    EXPECT_FALSE(t5.has_value());
}

void TestRenameReplacement() {
    const std::string original =
        "Intro [[Old Note]] middle [[Old Note|Custom Alias]] and [[Other Note]] plus [[Old Note]].";

    auto res = NoteLinkHelper::RewriteWikiLinksForRename(original, "Old Note", "Brand New Longer Title");
    EXPECT_EQ(res.replacementCount, 3u);
    EXPECT_EQ(res.edits.size(), 3u);
    EXPECT_EQ(
        res.content,
        "Intro [[Brand New Longer Title]] middle [[Brand New Longer Title|Custom Alias]] and [[Other Note]] plus [[Brand New Longer Title]].");

    // CJK rename shrinking UTF-8 byte length
    const std::string cjkOrig = "参见[[旧标题名称]]和[[旧标题名称|别名]]";
    auto cjkRes = NoteLinkHelper::RewriteWikiLinksForRename(cjkOrig, "旧标题名称", "新");
    EXPECT_EQ(cjkRes.replacementCount, 2u);
    EXPECT_EQ(cjkRes.content, "参见[[新]]和[[新|别名]]");

    // No match leaves content unchanged
    auto noMatch = NoteLinkHelper::RewriteWikiLinksForRename(original, "Missing", "Renamed");
    EXPECT_EQ(noMatch.replacementCount, 0u);
    EXPECT_EQ(noMatch.content, original);
    EXPECT_TRUE(noMatch.edits.empty());

    // Unsafe target titles containing |, [, ] are rejected
    EXPECT_TRUE(NoteLinkHelper::IsSafeWikiLinkTitle("My Project"));
    EXPECT_TRUE(NoteLinkHelper::IsSafeWikiLinkTitle("工作计划 2026"));
    EXPECT_FALSE(NoteLinkHelper::IsSafeWikiLinkTitle(""));
    EXPECT_FALSE(NoteLinkHelper::IsSafeWikiLinkTitle("   "));
    EXPECT_FALSE(NoteLinkHelper::IsSafeWikiLinkTitle("Bad|Title"));
    EXPECT_FALSE(NoteLinkHelper::IsSafeWikiLinkTitle("Bad]Title"));
    EXPECT_FALSE(NoteLinkHelper::IsSafeWikiLinkTitle("Bad[Title"));
    auto unsafeRes = NoteLinkHelper::RewriteWikiLinksForRename(original, "Old Note", "Bad|Title");
    EXPECT_EQ(unsafeRes.replacementCount, 0u);
    EXPECT_EQ(unsafeRes.content, original);
}

void TestStyleDataOffsetAdjustment() {
    // Document: "HEAD [[Old]] TAIL"
    // Bytes:     01234567890123456 (len=17)
    // "HEAD " = [0, 5) style 0
    // "[[Old]]" = [5, 12) style 40 (STYLE_BOLD)
    // " " = [12, 13) style 0
    // "TAIL" = [13, 17) style 42 (STYLE_RED)
    const std::string doc = "HEAD [[Old]] TAIL";
    std::vector<uint32_t> oldStyles = {
        NoteLinkHelper::PackStyleEntry(40, 5),
        NoteLinkHelper::PackStyleEntry(0, 12),
        NoteLinkHelper::PackStyleEntry(42, 13)
    };

    // Grow "Old" -> "MuchLongerTitle" (+12 bytes)
    auto grown = NoteLinkHelper::RewriteWikiLinksForRename(doc, "Old", "MuchLongerTitle");
    EXPECT_EQ(grown.content, "HEAD [[MuchLongerTitle]] TAIL");
    auto grownStyles = NoteLinkHelper::AdjustStyleRunsForEdits(
        oldStyles, doc.size(), grown.content.size(), grown.edits);

    EXPECT_EQ(grownStyles.size(), 3u);
    auto [s0, p0] = NoteLinkHelper::UnpackStyleEntry(grownStyles[0]);
    auto [s1, p1] = NoteLinkHelper::UnpackStyleEntry(grownStyles[1]);
    auto [s2, p2] = NoteLinkHelper::UnpackStyleEntry(grownStyles[2]);
    EXPECT_EQ(s0, 40);
    EXPECT_EQ(p0, 5);
    EXPECT_EQ(s1, 0);
    EXPECT_EQ(p1, 24); // 12 + 12
    EXPECT_EQ(s2, 42);
    EXPECT_EQ(p2, 25); // 13 + 12
    EXPECT_EQ(grown.content.substr(static_cast<size_t>(p2), 4), "TAIL");

    // Shrink "MuchLongerTitle" -> "A" (-14 bytes)
    auto shrunk = NoteLinkHelper::RewriteWikiLinksForRename(grown.content, "MuchLongerTitle", "A");
    EXPECT_EQ(shrunk.content, "HEAD [[A]] TAIL");
    auto shrunkStyles = NoteLinkHelper::AdjustStyleRunsForEdits(
        grownStyles, grown.content.size(), shrunk.content.size(), shrunk.edits);

    EXPECT_EQ(shrunkStyles.size(), 3u);
    auto [ss0, sp0] = NoteLinkHelper::UnpackStyleEntry(shrunkStyles[0]);
    auto [ss1, sp1] = NoteLinkHelper::UnpackStyleEntry(shrunkStyles[1]);
    auto [ss2, sp2] = NoteLinkHelper::UnpackStyleEntry(shrunkStyles[2]);
    EXPECT_EQ(ss0, 40);
    EXPECT_EQ(sp0, 5);
    EXPECT_EQ(ss1, 0);
    EXPECT_EQ(sp1, 10);
    EXPECT_EQ(ss2, 42);
    EXPECT_EQ(sp2, 11);
    EXPECT_EQ(shrunk.content.substr(static_cast<size_t>(sp2), 4), "TAIL");

    // Blob V2 round-trip
    auto blobV2 = NoteLinkHelper::EncodeStyleBlobV2(shrunkStyles);
    std::vector<uint32_t> decodedV2;
    EXPECT_TRUE(NoteLinkHelper::DecodeStyleBlob(blobV2.data(), blobV2.size(), decodedV2));
    EXPECT_EQ(decodedV2, shrunkStyles);

    // Legacy V1 blob decoding
    int32_t v1Count = 1;
    uint16_t v1Entry = static_cast<uint16_t>(((40 - 39) << 12) | 5);
    std::vector<unsigned char> blobV1(sizeof(int32_t) + sizeof(uint16_t));
    std::memcpy(blobV1.data(), &v1Count, sizeof(int32_t));
    std::memcpy(blobV1.data() + sizeof(int32_t), &v1Entry, sizeof(uint16_t));
    std::vector<uint32_t> decodedV1;
    EXPECT_TRUE(NoteLinkHelper::DecodeStyleBlob(blobV1.data(), blobV1.size(), decodedV1));
    EXPECT_EQ(decodedV1.size(), 1u);
    auto [v1s, v1p] = NoteLinkHelper::UnpackStyleEntry(decodedV1[0]);
    EXPECT_EQ(v1s, 40);
    EXPECT_EQ(v1p, 5);

    // Corrupt/unsorted style entries safely reset to empty
    std::vector<uint32_t> corrupt = {
        NoteLinkHelper::PackStyleEntry(40, 10),
        NoteLinkHelper::PackStyleEntry(42, 4) // decreasing offset!
    };
    auto resetStyles = NoteLinkHelper::AdjustStyleRunsForEdits(
        corrupt, doc.size(), grown.content.size(), grown.edits);
    EXPECT_TRUE(resetStyles.empty());
}

void TestSnippetExtraction() {
    const std::string content = "Line 1\n  Here is a reference to [[Target Note]] in context.\t\nLine 3";
    auto snippet = NoteLinkHelper::ExtractLinkSnippet(content, "[[Target Note]]", 100);
    EXPECT_EQ(snippet, "Here is a reference to [[Target Note]] in context.");

    // Long CJK line truncation must not split UTF-8 characters
    std::string longCjk;
    for (int i = 0; i < 40; ++i) {
        longCjk += "测试";
    }
    longCjk += "[[目标]]";
    for (int i = 0; i < 40; ++i) {
        longCjk += "内容";
    }
    auto cjkSnippet = NoteLinkHelper::ExtractLinkSnippet(longCjk, "[[目标]]", 20);
    EXPECT_TRUE(cjkSnippet.find("[[目标]]") != std::string::npos);
    EXPECT_TRUE(cjkSnippet.starts_with("..."));
    EXPECT_TRUE(cjkSnippet.ends_with("..."));
}

#ifdef NOTE_LINK_TESTS_WITH_SQLITE
void TestSqliteLinkGraphBackfillBacklinksAndRename() {
    sqlite3* db = nullptr;
    EXPECT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
    EXPECT_TRUE(db != nullptr);

    const char* initSql =
        "PRAGMA foreign_keys = ON;"
        SQLITE_CREATE_TABLE_PATHS
        SQLITE_CREATE_TABLE_NOTES
        SQLITE_CREATE_TABLE_TAGS
        SQLITE_CREATE_TABLE_PATHS_TAGS;
    EXPECT_EQ(sqlite3_exec(db, initSql, nullptr, nullptr, nullptr), SQLITE_OK);

    // Seed pre-upgrade notes (Folder 10, Notes 1, 2, 3, Trashed Note 4)
    const char* seedSql =
        "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES "
        "(10, 'Work', -2, 1, 0, 0, -1, 0),"
        "(1, 'Alpha', 10, 0, 0, 1, 101, 0),"
        "(2, 'Beta', 10, 0, 1, 1, 102, 0),"
        "(3, 'Gamma', -2, 0, 0, 1, 103, 0),"
        "(4, 'TrashedSrc', -3, 0, 0, 1, 104, 1);"
        "INSERT INTO NOTES (ID, PATH_ID, CONTENT) VALUES "
        "(101, 1, 'Alpha body'),"
        "(102, 2, 'Beta links to [[Alpha]] and [[Alpha|A-alias]]'),"
        "(103, 3, 'Gamma links via note://1 and [[FutureNote]]'),"
        "(104, 4, 'Trashed links to [[Alpha]]');";
    EXPECT_EQ(sqlite3_exec(db, seedSql, nullptr, nullptr, nullptr), SQLITE_OK);

    // Attach V2 STYLEDATA to Note 102 ("Beta links to [[Alpha]] and [[Alpha|A-alias]]")
    // Bold on "and" at byte offset 24..27
    {
        std::vector<uint32_t> styles = {
            NoteLinkHelper::PackStyleEntry(40, 24),
            NoteLinkHelper::PackStyleEntry(0, 27)
        };
        auto blob = NoteLinkHelper::EncodeStyleBlobV2(styles);
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(db, "UPDATE NOTES SET STYLEDATA = ? WHERE ID = 102;", -1, &stmt, nullptr), SQLITE_OK);
        sqlite3_bind_blob(stmt, 1, blob.data(), static_cast<int>(blob.size()), SQLITE_TRANSIENT);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_DONE);
        sqlite3_finalize(stmt);
    }

    // 1. Upgrade + one-time backfill
    EXPECT_TRUE(NoteLinkDb::EnsureNoteLinksSchemaAndBackfill(db));
    EXPECT_TRUE(NoteLinkDb::TableExists(db, "NOTE_LINKS"));

    // 2. Backlinks for Alpha (ID=1): should include Beta (2) and Gamma (3), excluding TrashedSrc (4)
    auto backlinks = NoteLinkDb::QueryBacklinksForNote(db, 1, "Alpha");
    EXPECT_EQ(backlinks.size(), 2u);
    bool foundBeta = false;
    bool foundGamma = false;
    for (const auto& bl : backlinks) {
        if (bl.sourcePathId == 2) {
            foundBeta = true;
            EXPECT_EQ(bl.sourceTitle, "Beta");
            EXPECT_EQ(bl.breadcrumb, "Work");
            EXPECT_TRUE(bl.snippet.find("[[Alpha]]") != std::string::npos);
        } else if (bl.sourcePathId == 3) {
            foundGamma = true;
            EXPECT_EQ(bl.sourceTitle, "Gamma");
            EXPECT_EQ(bl.breadcrumb, "");
            EXPECT_TRUE(bl.snippet.find("note://1") != std::string::npos);
        }
    }
    EXPECT_TRUE(foundBeta);
    EXPECT_TRUE(foundGamma);

    // 3. Rename Alpha (ID=1) -> AlphaRenamed inside transaction
    EXPECT_EQ(sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_exec(db, "UPDATE PATHS SET NAME = 'AlphaRenamed' WHERE ID = 1;", nullptr, nullptr, nullptr), SQLITE_OK);
    std::vector<int> modifiedPaths;
    EXPECT_TRUE(NoteLinkDb::SyncLinksOnNoteRenameInTxn(db, 1, "Alpha", "AlphaRenamed", &modifiedPaths));
    EXPECT_EQ(sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);

    // Verify Beta (102) content and STYLEDATA updated accurately
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(db, "SELECT CONTENT, STYLEDATA FROM NOTES WHERE ID = 102;", -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        std::string updatedContent(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
        EXPECT_EQ(updatedContent, "Beta links to [[AlphaRenamed]] and [[AlphaRenamed|A-alias]]");

        const auto* blobPtr = static_cast<const unsigned char*>(sqlite3_column_blob(stmt, 1));
        int blobLen = sqlite3_column_bytes(stmt, 1);
        std::vector<uint32_t> updatedStyles;
        EXPECT_TRUE(NoteLinkHelper::DecodeStyleBlob(blobPtr, static_cast<size_t>(blobLen), updatedStyles));
        EXPECT_EQ(updatedStyles.size(), 2u);
        auto [st0, pos0] = NoteLinkHelper::UnpackStyleEntry(updatedStyles[0]);
        auto [st1, pos1] = NoteLinkHelper::UnpackStyleEntry(updatedStyles[1]);
        EXPECT_EQ(st0, 40);
        EXPECT_EQ(st1, 0);
        // "Alpha" -> "AlphaRenamed" added +7 bytes before "and"
        EXPECT_EQ(pos0, 24 + 7);
        EXPECT_EQ(pos1, 27 + 7);
        EXPECT_EQ(updatedContent.substr(static_cast<size_t>(pos0), 3), "and");
        sqlite3_finalize(stmt);
    }

    // Backlinks for AlphaRenamed still show Beta and Gamma
    auto backlinksAfterRename = NoteLinkDb::QueryBacklinksForNote(db, 1, "AlphaRenamed");
    EXPECT_EQ(backlinksAfterRename.size(), 2u);

    // 4. Cascade delete: deleting source note Gamma (ID=3) removes its NOTE_LINKS rows automatically
    EXPECT_EQ(sqlite3_exec(db, "DELETE FROM PATHS WHERE ID = 3;", nullptr, nullptr, nullptr), SQLITE_OK);
    auto backlinksAfterDelete = NoteLinkDb::QueryBacklinksForNote(db, 1, "AlphaRenamed");
    EXPECT_EQ(backlinksAfterDelete.size(), 1u);
    EXPECT_EQ(backlinksAfterDelete[0].sourcePathId, 2);

    sqlite3_close(db);
}

void TestDeleteRecreateTargetAndRenameSafety() {
    sqlite3* db = nullptr;
    EXPECT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
    EXPECT_TRUE(db != nullptr);

    const char* initSql =
        "PRAGMA foreign_keys = ON;"
        SQLITE_CREATE_TABLE_PATHS
        SQLITE_CREATE_TABLE_NOTES
        SQLITE_CREATE_TABLE_TAGS
        SQLITE_CREATE_TABLE_PATHS_TAGS;
    EXPECT_EQ(sqlite3_exec(db, initSql, nullptr, nullptr, nullptr), SQLITE_OK);

    // Seed:
    // - ID=1: 'My Project' (spaced title target)
    // - ID=2: 'ActiveSrc' linking to [[My Project]] and [[Future Target]] with old MODIFY_TIME
    // - ID=3: 'TrashedSrc' (TRASHED=1) linking to [[My Project]]
    // - ID=4: 'LockedSrc' (STATEICON = 0x80 | 11 = 139) linking to [[My Project]]
    // - ID=5: 'UndecodableStyleSrc' linking to [[My Project]] with unrecognized STYLEDATA blob
    // - ID=6: 'OtherNote' (plain note with no links)
    const char* seedSql =
        "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES "
        "(1, 'My Project', -2, 0, 0, 0, 201, 0),"
        "(2, 'ActiveSrc', -2, 0, 1, 0, 202, 0),"
        "(3, 'TrashedSrc', -3, 0, 0, 0, 203, 1),"
        "(4, 'LockedSrc', -2, 0, 2, 139, 204, 0),"
        "(5, 'UndecodableStyleSrc', -2, 0, 3, 0, 205, 0),"
        "(6, 'OtherNote', -2, 0, 4, 0, 206, 0);"
        "INSERT INTO NOTES (ID, PATH_ID, CONTENT, MODIFY_TIME) VALUES "
        "(201, 1, 'Project body', '2020-01-01 00:00:00'),"
        "(202, 2, 'See [[My Project]] and [[Future Target]]', '2020-01-01 00:00:00'),"
        "(203, 3, 'Trashed ref [[My Project]]', '2020-01-01 00:00:00'),"
        "(204, 4, 'Locked ref [[My Project]]', '2020-01-01 00:00:00'),"
        "(205, 5, 'Styled ref [[My Project]]', '2020-01-01 00:00:00'),"
        "(206, 6, 'No links here', '2020-01-01 00:00:00');";
    EXPECT_EQ(sqlite3_exec(db, seedSql, nullptr, nullptr, nullptr), SQLITE_OK);

    // Attach an unrecognized/undecodable STYLEDATA blob to note 205 (e.g. magic -99)
    const std::vector<unsigned char> unknownBlob = { 0x9D, 0xFF, 0xFF, 0xFF, 0x01, 0x02, 0x03, 0x04 };
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(db, "UPDATE NOTES SET STYLEDATA = ? WHERE ID = 205;", -1, &stmt, nullptr), SQLITE_OK);
        sqlite3_bind_blob(stmt, 1, unknownBlob.data(), static_cast<int>(unknownBlob.size()), SQLITE_TRANSIENT);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_DONE);
        sqlite3_finalize(stmt);
    }

    // Backfill using streaming filtered query
    EXPECT_TRUE(NoteLinkDb::EnsureNoteLinksSchemaAndBackfill(db));

    // 1. Delete target 'My Project' (ID=1): ON DELETE SET NULL must preserve ActiveSrc's NOTE_LINKS row
    EXPECT_EQ(sqlite3_exec(db, "DELETE FROM PATHS WHERE ID = 1;", nullptr, nullptr, nullptr), SQLITE_OK);
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(
            db,
            "SELECT TARGET_PATH_ID, TARGET_TITLE FROM NOTE_LINKS WHERE SOURCE_PATH_ID = 2 AND TARGET_TITLE = 'My Project';",
            -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(sqlite3_column_type(stmt, 0), SQLITE_NULL);
        EXPECT_EQ(std::string(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1))), "My Project");
        sqlite3_finalize(stmt);
    }

    // 2. Recreate target 'My Project' with a new ID (ID=10) without re-saving ActiveSrc
    const char* recreateSql =
        "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES "
        "(10, 'My Project', -2, 0, 5, 0, 210, 0);"
        "INSERT INTO NOTES (ID, PATH_ID, CONTENT) VALUES (210, 10, 'Recreated body');";
    EXPECT_EQ(sqlite3_exec(db, recreateSql, nullptr, nullptr, nullptr), SQLITE_OK);

    // Backlinks must be restored immediately even before RefreshTargetPathIdsForTitleInTxn
    auto restoredBacklinks = NoteLinkDb::QueryBacklinksForNote(db, 10, "My Project");
    EXPECT_EQ(restoredBacklinks.size(), 3u); // ActiveSrc(2), LockedSrc(4), UndecodableStyleSrc(5); TrashedSrc(3) excluded

    // RefreshTargetPathIdsForTitleInTxn re-binds NULL TARGET_PATH_ID to 10
    EXPECT_EQ(sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_TRUE(NoteLinkDb::RefreshTargetPathIdsForTitleInTxn(db, "My Project"));
    EXPECT_EQ(sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(
            db,
            "SELECT TARGET_PATH_ID FROM NOTE_LINKS WHERE SOURCE_PATH_ID = 2 AND TARGET_TITLE = 'My Project';",
            -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(sqlite3_column_int(stmt, 0), 10);
        sqlite3_finalize(stmt);
    }

    // 3. Rename 'My Project' (ID=10) -> 'Future Target' (which ActiveSrc also had a NULL link to!)
    //    Wait: first rename 'OtherNote' (ID=6) -> 'Future Target' to test refreshing previously NULL TARGET_PATH_ID
    EXPECT_EQ(sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_exec(db, "UPDATE PATHS SET NAME = 'Future Target' WHERE ID = 6;", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_TRUE(NoteLinkDb::SyncLinksOnNoteRenameInTxn(db, 6, "OtherNote", "Future Target"));
    EXPECT_EQ(sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(
            db,
            "SELECT TARGET_PATH_ID FROM NOTE_LINKS WHERE SOURCE_PATH_ID = 2 AND TARGET_TITLE = 'Future Target';",
            -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(sqlite3_column_int(stmt, 0), 6);
        sqlite3_finalize(stmt);
    }

    // 4. Rename 'My Project' (ID=10) -> 'My Spaced Project'
    EXPECT_EQ(sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_exec(db, "UPDATE PATHS SET NAME = 'My Spaced Project' WHERE ID = 10;", nullptr, nullptr, nullptr), SQLITE_OK);
    std::vector<int> modifiedPaths;
    EXPECT_TRUE(NoteLinkDb::SyncLinksOnNoteRenameInTxn(db, 10, "My Project", "My Spaced Project", &modifiedPaths));
    EXPECT_EQ(sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);

    // ActiveSrc (2) and UndecodableStyleSrc (5) were rewritten; TrashedSrc (3) and LockedSrc (4) were skipped
    EXPECT_EQ(modifiedPaths.size(), 2u);

    // Verify ActiveSrc content AND MODIFY_TIME updated
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(db, "SELECT CONTENT, MODIFY_TIME FROM NOTES WHERE ID = 202;", -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(std::string(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0))),
                  "See [[My Spaced Project]] and [[Future Target]]");
        std::string modTime(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
        EXPECT_TRUE(modTime != "2020-01-01 00:00:00");
        sqlite3_finalize(stmt);
    }

    // Verify TrashedSrc (203) was NOT rewritten
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(db, "SELECT CONTENT, MODIFY_TIME FROM NOTES WHERE ID = 203;", -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(std::string(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0))),
                  "Trashed ref [[My Project]]");
        EXPECT_EQ(std::string(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1))),
                  "2020-01-01 00:00:00");
        sqlite3_finalize(stmt);
    }

    // Verify LockedSrc (204) was NOT rewritten
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(db, "SELECT CONTENT, MODIFY_TIME FROM NOTES WHERE ID = 204;", -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(std::string(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0))),
                  "Locked ref [[My Project]]");
        EXPECT_EQ(std::string(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1))),
                  "2020-01-01 00:00:00");
        sqlite3_finalize(stmt);
    }

    // Verify UndecodableStyleSrc (205) content was rewritten AND its unrecognized STYLEDATA was preserved (not wiped to NULL)
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(db, "SELECT CONTENT, STYLEDATA FROM NOTES WHERE ID = 205;", -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(std::string(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0))),
                  "Styled ref [[My Spaced Project]]");
        const auto* blobPtr = static_cast<const unsigned char*>(sqlite3_column_blob(stmt, 1));
        int blobLen = sqlite3_column_bytes(stmt, 1);
        EXPECT_TRUE(blobPtr != nullptr);
        EXPECT_EQ(static_cast<size_t>(blobLen), unknownBlob.size());
        std::vector<unsigned char> actualBlob(blobPtr, blobPtr + blobLen);
        EXPECT_EQ(actualBlob, unknownBlob);
        sqlite3_finalize(stmt);
    }

    sqlite3_close(db);
}

std::string ExplainQueryPlanDetail(sqlite3* db, const char* querySql) {
    std::string plan;
    std::string explainSql = std::string("EXPLAIN QUERY PLAN ") + querySql;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, explainSql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        return plan;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* detail = sqlite3_column_text(stmt, 3);
        if (detail) {
            if (!plan.empty()) {
                plan.push_back('\n');
            }
            plan.append(reinterpret_cast<const char*>(detail));
        }
    }
    sqlite3_finalize(stmt);
    return plan;
}

void TestPathsCoveringIndexQueryPlan() {
    const char* resolveSql =
        "SELECT ID FROM PATHS "
        "WHERE NAME = ? AND NOTE_ID != -1 AND TRASHED = 0 "
        "LIMIT 2;";
    const char* renameDupSql =
        "SELECT 1 FROM PATHS "
        "WHERE NAME = ? AND ID != ? AND NOTE_ID != -1 AND TRASHED = 0 "
        "LIMIT 1;";
    const std::string expectedCovering = "USING COVERING INDEX IDX_PATHS_NAME_TRASHED_NOTE";

    // 1. Verify SQLITE_CREATE_CORE_INDEXES creates IDX_PATHS_NAME_TRASHED_NOTE
    {
        sqlite3* db = nullptr;
        EXPECT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
        EXPECT_TRUE(db != nullptr);

        const char* initSql =
            "PRAGMA foreign_keys = ON;"
            SQLITE_CREATE_TABLE_PATHS
            SQLITE_CREATE_TABLE_NOTES
            SQLITE_CREATE_TABLE_NOTE_REVISIONS
            SQLITE_CREATE_TABLE_TAGS
            SQLITE_CREATE_TABLE_PATHS_TAGS
            SQLITE_CREATE_CORE_INDEXES;
        EXPECT_EQ(sqlite3_exec(db, initSql, nullptr, nullptr, nullptr), SQLITE_OK);

        const std::string resolvePlan = ExplainQueryPlanDetail(db, resolveSql);
        const std::string renamePlan = ExplainQueryPlanDetail(db, renameDupSql);
        EXPECT_TRUE(resolvePlan.find(expectedCovering) != std::string::npos);
        EXPECT_TRUE(renamePlan.find(expectedCovering) != std::string::npos);

        // Regression check: dropping IDX_PATHS_NAME_TRASHED_NOTE removes covering index usage
        EXPECT_EQ(sqlite3_exec(db, "DROP INDEX IDX_PATHS_NAME_TRASHED_NOTE;", nullptr, nullptr, nullptr), SQLITE_OK);
        const std::string resolvePlanDropped = ExplainQueryPlanDetail(db, resolveSql);
        const std::string renamePlanDropped = ExplainQueryPlanDetail(db, renameDupSql);
        EXPECT_TRUE(resolvePlanDropped.find(expectedCovering) == std::string::npos);
        EXPECT_TRUE(renamePlanDropped.find(expectedCovering) == std::string::npos);

        sqlite3_close(db);
    }

    // 2. Verify EnsureNoteLinksSchemaAndBackfill creates IDX_PATHS_NAME_TRASHED_NOTE idempotently
    //    even on an existing database that already had NOTE_LINKS without the new index.
    {
        sqlite3* db = nullptr;
        EXPECT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
        EXPECT_TRUE(db != nullptr);

        const char* preUpgradeSql =
            "PRAGMA foreign_keys = ON;"
            SQLITE_CREATE_TABLE_PATHS
            SQLITE_CREATE_TABLE_NOTES
            SQLITE_CREATE_TABLE_NOTE_LINKS;
        EXPECT_EQ(sqlite3_exec(db, preUpgradeSql, nullptr, nullptr, nullptr), SQLITE_OK);

        // Before EnsureNoteLinksSchemaAndBackfill, index does not exist
        EXPECT_TRUE(ExplainQueryPlanDetail(db, resolveSql).find(expectedCovering) == std::string::npos);

        EXPECT_TRUE(NoteLinkDb::EnsureNoteLinksSchemaAndBackfill(db));
        EXPECT_TRUE(ExplainQueryPlanDetail(db, resolveSql).find(expectedCovering) != std::string::npos);
        EXPECT_TRUE(ExplainQueryPlanDetail(db, renameDupSql).find(expectedCovering) != std::string::npos);

        // Calling again is idempotent
        EXPECT_TRUE(NoteLinkDb::EnsureNoteLinksSchemaAndBackfill(db));
        EXPECT_TRUE(ExplainQueryPlanDetail(db, resolveSql).find(expectedCovering) != std::string::npos);

        sqlite3_close(db);
    }
}

using NoteLinkRow = std::tuple<int, std::optional<int>, std::string, std::string>;

std::vector<NoteLinkRow> DumpAllNoteLinks(sqlite3* db) {
    std::vector<NoteLinkRow> rows;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT SOURCE_PATH_ID, TARGET_PATH_ID, TARGET_TITLE, RAW_TEXT "
        "FROM NOTE_LINKS "
        "ORDER BY SOURCE_PATH_ID ASC, TARGET_PATH_ID ASC, TARGET_TITLE ASC, RAW_TEXT ASC;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return rows;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int sourceId = sqlite3_column_int(stmt, 0);
        std::optional<int> targetId;
        if (sqlite3_column_type(stmt, 1) != SQLITE_NULL) {
            targetId = sqlite3_column_int(stmt, 1);
        }
        std::string targetTitle;
        if (const unsigned char* t = sqlite3_column_text(stmt, 2)) {
            targetTitle.assign(reinterpret_cast<const char*>(t), static_cast<size_t>(sqlite3_column_bytes(stmt, 2)));
        }
        std::string rawText;
        if (const unsigned char* r = sqlite3_column_text(stmt, 3)) {
            rawText.assign(reinterpret_cast<const char*>(r), static_cast<size_t>(sqlite3_column_bytes(stmt, 3)));
        }
        rows.emplace_back(sourceId, targetId, std::move(targetTitle), std::move(rawText));
    }
    sqlite3_finalize(stmt);
    return rows;
}

void SeedEquivalenceDb(sqlite3* db) {
    const char* initSql =
        "PRAGMA foreign_keys = ON;"
        SQLITE_CREATE_TABLE_PATHS
        SQLITE_CREATE_TABLE_NOTES
        SQLITE_CREATE_TABLE_TAGS
        SQLITE_CREATE_TABLE_PATHS_TAGS;
    EXPECT_EQ(sqlite3_exec(db, initSql, nullptr, nullptr, nullptr), SQLITE_OK);

    const char* seedSql =
        "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES "
        "(1, 'FolderOnly', -2, 1, 0, 0, -1, 0),"
        "(2, 'UniqueTarget', -2, 0, 1, 0, 102, 0),"
        "(3, 'DupTitle', -2, 0, 2, 0, 103, 0),"
        "(4, 'DupTitle', -2, 0, 3, 0, 104, 0),"
        "(5, 'TrashedTarget', -3, 0, 0, 0, 105, 1),"
        "(6, 'SharedTarget', -2, 0, 4, 0, 106, 0),"
        "(7, 'SrcA', -2, 0, 5, 0, 107, 0),"
        "(8, 'SrcB', -2, 0, 6, 0, 108, 0),"
        "(9, 'SrcC', -2, 0, 7, 0, 109, 0);"
        "INSERT INTO NOTES (ID, PATH_ID, CONTENT) VALUES "
        "(102, 2, 'Unique body'),"
        "(103, 3, 'Dup 1'),"
        "(104, 4, 'Dup 2'),"
        "(105, 5, 'Trashed body'),"
        "(106, 6, 'Shared body'),"
        "(107, 7, 'Links: [[UniqueTarget]], [[DupTitle]], [[TrashedTarget]], [[Missing]], [[SharedTarget]], note://2, note://1, note://999'),"
        "(108, 8, 'Links: [[SharedTarget|Alias]], [[UniqueTarget]], [[DupTitle]], note://2, note://6'),"
        "(109, 9, 'Links: [[SharedTarget]], [[TrashedTarget]], note://5, note://6');";
    EXPECT_EQ(sqlite3_exec(db, seedSql, nullptr, nullptr, nullptr), SQLITE_OK);
}

void TestBatchCacheFunctionalEquivalence() {
    // Compare indexed + shared-cache execution against unindexed + uncached (cache = nullptr) execution
    sqlite3* dbCached = nullptr;
    sqlite3* dbUncached = nullptr;
    EXPECT_EQ(sqlite3_open(":memory:", &dbCached), SQLITE_OK);
    EXPECT_EQ(sqlite3_open(":memory:", &dbUncached), SQLITE_OK);
    SeedEquivalenceDb(dbCached);
    SeedEquivalenceDb(dbUncached);

    // 1. Backfill on dbCached (uses IDX_PATHS_NAME_TRASHED_NOTE + shared LinkResolveCache)
    EXPECT_TRUE(NoteLinkDb::EnsureNoteLinksSchemaAndBackfill(dbCached));

    // Manual unindexed + uncached backfill on dbUncached
    EXPECT_EQ(sqlite3_exec(dbUncached, SQLITE_CREATE_TABLE_NOTE_LINKS, nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_exec(dbUncached, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr), SQLITE_OK);
    {
        sqlite3_stmt* sel = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(dbUncached, "SELECT PATH_ID, CONTENT FROM NOTES;", -1, &sel, nullptr), SQLITE_OK);
        while (sqlite3_step(sel) == SQLITE_ROW) {
            int pathId = sqlite3_column_int(sel, 0);
            const unsigned char* txt = sqlite3_column_text(sel, 1);
            int len = sqlite3_column_bytes(sel, 1);
            if (txt && len > 0) {
                std::string_view sv(reinterpret_cast<const char*>(txt), static_cast<size_t>(len));
                EXPECT_TRUE(NoteLinkDb::SyncOutgoingLinksInTxn(dbUncached, pathId, sv, nullptr));
            }
        }
        sqlite3_finalize(sel);
    }
    EXPECT_EQ(sqlite3_exec(dbUncached, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);

    EXPECT_EQ(DumpAllNoteLinks(dbCached), DumpAllNoteLinks(dbUncached));

    // 2. Single-note save with shared cache vs nullptr cache
    const std::string editedContent =
        "Edited [[UniqueTarget]] [[UniqueTarget|Again]] [[DupTitle]] [[TrashedTarget]] [[SharedTarget]] note://2 note://1 note://999";
    EXPECT_EQ(sqlite3_exec(dbCached, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_exec(dbUncached, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr), SQLITE_OK);
    NoteLinkDb::LinkResolveCache sharedCache;
    EXPECT_TRUE(NoteLinkDb::SyncOutgoingLinksInTxn(dbCached, 7, editedContent, &sharedCache));
    EXPECT_TRUE(NoteLinkDb::SyncOutgoingLinksInTxn(dbCached, 8, editedContent, &sharedCache));
    EXPECT_TRUE(NoteLinkDb::SyncOutgoingLinksInTxn(dbUncached, 7, editedContent, nullptr));
    EXPECT_TRUE(NoteLinkDb::SyncOutgoingLinksInTxn(dbUncached, 8, editedContent, nullptr));
    EXPECT_EQ(sqlite3_exec(dbCached, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_exec(dbUncached, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);

    EXPECT_EQ(DumpAllNoteLinks(dbCached), DumpAllNoteLinks(dbUncached));
    EXPECT_FALSE(sharedCache.titleResolveCache.empty());
    EXPECT_FALSE(sharedCache.idExistsCache.empty());

    // 3. Rename SharedTarget (ID=6) -> SharedRenamed on both DBs (dbUncached has no covering index)
    for (sqlite3* db : { dbCached, dbUncached }) {
        EXPECT_EQ(sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_exec(db, "UPDATE PATHS SET NAME = 'SharedRenamed' WHERE ID = 6;", nullptr, nullptr, nullptr), SQLITE_OK);
        EXPECT_TRUE(NoteLinkDb::SyncLinksOnNoteRenameInTxn(db, 6, "SharedTarget", "SharedRenamed"));
        EXPECT_EQ(sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);
    }
    EXPECT_EQ(DumpAllNoteLinks(dbCached), DumpAllNoteLinks(dbUncached));

    sqlite3_close(dbCached);
    sqlite3_close(dbUncached);
}

void TestBatchImportAndWebClipLinkSyncInTxn() {
    sqlite3* db = nullptr;
    EXPECT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
    EXPECT_TRUE(db != nullptr);

    const char* initSql =
        "PRAGMA foreign_keys = ON;"
        SQLITE_CREATE_TABLE_PATHS
        SQLITE_CREATE_TABLE_NOTES
        SQLITE_CREATE_TABLE_TAGS
        SQLITE_CREATE_TABLE_PATHS_TAGS;
    EXPECT_EQ(sqlite3_exec(db, initSql, nullptr, nullptr, nullptr), SQLITE_OK);

    // Seed an existing note linking to a not-yet-created web collection note [[WebClipTarget]]
    const char* seedSql =
        "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES "
        "(1, 'ExistingNote', -2, 0, 0, 0, 101, 0);"
        "INSERT INTO NOTES (ID, PATH_ID, CONTENT) VALUES "
        "(101, 1, 'Waiting for [[WebClipTarget]]');";
    EXPECT_EQ(sqlite3_exec(db, seedSql, nullptr, nullptr, nullptr), SQLITE_OK);

    // Create NOTE_LINKS table & initial backfill so subsequent inserts run after table already exists
    EXPECT_TRUE(NoteLinkDb::EnsureNoteLinksSchemaAndBackfill(db));

    // Verify [[WebClipTarget]] starts with NULL TARGET_PATH_ID
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(
            db,
            "SELECT TARGET_PATH_ID FROM NOTE_LINKS WHERE SOURCE_PATH_ID = 1 AND TARGET_TITLE = 'WebClipTarget';",
            -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(sqlite3_column_type(stmt, 0), SQLITE_NULL);
        sqlite3_finalize(stmt);
    }

    // 1. Batch-insert two mutually linked notes (ImportA <-> ImportB) inside a single transaction
    //    matching MyTreeCtrl::ImportSingleNote + RecursiveImportFolder
    EXPECT_EQ(sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr), SQLITE_OK);
    {
        const char* insertASql =
            "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES "
            "(10, 'ImportA', -2, 0, 1, 0, -1, 0);"
            "INSERT INTO NOTES (ID, PATH_ID, CONTENT) VALUES "
            "(110, 10, 'See [[ImportB]] and [[DuplicateTitle]]');"
            "UPDATE PATHS SET NOTE_ID = 110 WHERE ID = 10;";
        EXPECT_EQ(sqlite3_exec(db, insertASql, nullptr, nullptr, nullptr), SQLITE_OK);
        EXPECT_TRUE(NoteLinkDb::SyncOutgoingLinksInTxn(db, 10, "See [[ImportB]] and [[DuplicateTitle]]"));
        EXPECT_TRUE(NoteLinkDb::RefreshTargetPathIdsForTitleInTxn(db, "ImportA"));

        // Before ImportB is inserted, ImportA -> ImportB has TARGET_PATH_ID = NULL
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(
            db,
            "SELECT TARGET_PATH_ID FROM NOTE_LINKS WHERE SOURCE_PATH_ID = 10 AND TARGET_TITLE = 'ImportB';",
            -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(sqlite3_column_type(stmt, 0), SQLITE_NULL);
        sqlite3_finalize(stmt);
    }
    {
        const char* insertBSql =
            "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES "
            "(11, 'ImportB', -2, 0, 2, 0, -1, 0);"
            "INSERT INTO NOTES (ID, PATH_ID, CONTENT) VALUES "
            "(111, 11, 'Back to [[ImportA]]');"
            "UPDATE PATHS SET NOTE_ID = 111 WHERE ID = 11;";
        EXPECT_EQ(sqlite3_exec(db, insertBSql, nullptr, nullptr, nullptr), SQLITE_OK);
        EXPECT_TRUE(NoteLinkDb::SyncOutgoingLinksInTxn(db, 11, "Back to [[ImportA]]"));
        EXPECT_TRUE(NoteLinkDb::RefreshTargetPathIdsForTitleInTxn(db, "ImportB"));
    }
    EXPECT_EQ(sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);

    // Both directions must now have resolved TARGET_PATH_IDs
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(
            db,
            "SELECT TARGET_PATH_ID FROM NOTE_LINKS WHERE SOURCE_PATH_ID = 10 AND TARGET_TITLE = 'ImportB';",
            -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(sqlite3_column_int(stmt, 0), 11);
        sqlite3_finalize(stmt);
    }
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(
            db,
            "SELECT TARGET_PATH_ID FROM NOTE_LINKS WHERE SOURCE_PATH_ID = 11 AND TARGET_TITLE = 'ImportA';",
            -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(sqlite3_column_int(stmt, 0), 10);
        sqlite3_finalize(stmt);
    }

    // Backlinks must be immediately visible in both directions
    auto backlinksToB = NoteLinkDb::QueryBacklinksForNote(db, 11, "ImportB");
    EXPECT_EQ(backlinksToB.size(), 1u);
    if (!backlinksToB.empty()) {
        EXPECT_EQ(backlinksToB[0].sourcePathId, 10);
    }
    auto backlinksToA = NoteLinkDb::QueryBacklinksForNote(db, 10, "ImportA");
    EXPECT_EQ(backlinksToA.size(), 1u);
    if (!backlinksToA.empty()) {
        EXPECT_EQ(backlinksToA[0].sourcePathId, 11);
    }

    // 2. Rename ImportB -> ImportBRenamed and verify ImportA is rewritten inside the rename transaction
    EXPECT_EQ(sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_exec(db, "UPDATE PATHS SET NAME = 'ImportBRenamed' WHERE ID = 11;", nullptr, nullptr, nullptr), SQLITE_OK);
    std::vector<int> modifiedPaths;
    EXPECT_TRUE(NoteLinkDb::SyncLinksOnNoteRenameInTxn(db, 11, "ImportB", "ImportBRenamed", &modifiedPaths));
    EXPECT_EQ(sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);

    EXPECT_EQ(modifiedPaths.size(), 1u);
    if (!modifiedPaths.empty()) {
        EXPECT_EQ(modifiedPaths[0], 10);
    }
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(db, "SELECT CONTENT FROM NOTES WHERE ID = 110;", -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(std::string(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0))),
                  "See [[ImportBRenamed]] and [[DuplicateTitle]]");
        sqlite3_finalize(stmt);
    }
    auto backlinksAfterRename = NoteLinkDb::QueryBacklinksForNote(db, 11, "ImportBRenamed");
    EXPECT_EQ(backlinksAfterRename.size(), 1u);
    if (!backlinksAfterRename.empty()) {
        EXPECT_EQ(backlinksAfterRename[0].sourcePathId, 10);
    }

    // 3. Duplicate titles keep TARGET_PATH_ID as NULL after RefreshTargetPathIdsForTitleInTxn
    EXPECT_EQ(sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr), SQLITE_OK);
    {
        const char* insertDup1Sql =
            "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES "
            "(12, 'DuplicateTitle', -2, 0, 3, 0, 112, 0);"
            "INSERT INTO NOTES (ID, PATH_ID, CONTENT) VALUES (112, 12, 'First duplicate');";
        EXPECT_EQ(sqlite3_exec(db, insertDup1Sql, nullptr, nullptr, nullptr), SQLITE_OK);
        EXPECT_TRUE(NoteLinkDb::RefreshTargetPathIdsForTitleInTxn(db, "DuplicateTitle"));

        const char* insertDup2Sql =
            "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES "
            "(13, 'DuplicateTitle', -2, 0, 4, 0, 113, 0);"
            "INSERT INTO NOTES (ID, PATH_ID, CONTENT) VALUES (113, 13, 'Second duplicate');";
        EXPECT_EQ(sqlite3_exec(db, insertDup2Sql, nullptr, nullptr, nullptr), SQLITE_OK);
        EXPECT_TRUE(NoteLinkDb::RefreshTargetPathIdsForTitleInTxn(db, "DuplicateTitle"));
    }
    EXPECT_EQ(sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(
            db,
            "SELECT TARGET_PATH_ID FROM NOTE_LINKS WHERE SOURCE_PATH_ID = 10 AND TARGET_TITLE = 'DuplicateTitle';",
            -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(sqlite3_column_type(stmt, 0), SQLITE_NULL);
        sqlite3_finalize(stmt);
    }

    // 4. Empty web collection note creation (FindOrCreateWebCollectionNote pattern) resolves existing NULL link
    EXPECT_EQ(sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr), SQLITE_OK);
    {
        const char* insertWebSql =
            "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) VALUES "
            "(20, 'WebClipTarget', -2, 0, 5, 0, -1, 0);"
            "INSERT INTO NOTES (ID, PATH_ID, CONTENT) VALUES (120, 20, '');"
            "UPDATE PATHS SET NOTE_ID = 120 WHERE ID = 20;";
        EXPECT_EQ(sqlite3_exec(db, insertWebSql, nullptr, nullptr, nullptr), SQLITE_OK);
        EXPECT_TRUE(NoteLinkDb::RefreshTargetPathIdsForTitleInTxn(db, "WebClipTarget"));
    }
    EXPECT_EQ(sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr), SQLITE_OK);
    {
        sqlite3_stmt* stmt = nullptr;
        EXPECT_EQ(sqlite3_prepare_v2(
            db,
            "SELECT TARGET_PATH_ID FROM NOTE_LINKS WHERE SOURCE_PATH_ID = 1 AND TARGET_TITLE = 'WebClipTarget';",
            -1, &stmt, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        EXPECT_EQ(sqlite3_column_int(stmt, 0), 20);
        sqlite3_finalize(stmt);
    }

    sqlite3_close(db);
}
#endif

} // namespace

int main() {
    TestParseWikiLinksAndAliases();
    TestParseNoteUris();
    TestWikiLinkAutocompleteTrigger();
    TestRenameReplacement();
    TestStyleDataOffsetAdjustment();
    TestSnippetExtraction();
#ifdef NOTE_LINK_TESTS_WITH_SQLITE
    TestSqliteLinkGraphBackfillBacklinksAndRename();
    TestDeleteRecreateTargetAndRenameSafety();
    TestPathsCoveringIndexQueryPlan();
    TestBatchCacheFunctionalEquivalence();
    TestBatchImportAndWebClipLinkSyncInTxn();
#endif

    if (g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All note link tests passed.\n";
    return EXIT_SUCCESS;
}
