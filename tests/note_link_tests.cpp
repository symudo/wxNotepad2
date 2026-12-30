#include "NoteLinkHelper.h"

#ifdef NOTE_LINK_TESTS_WITH_SQLITE
#include "NoteLinkDb.h"
#endif

#include <cstdlib>
#include <iostream>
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

    // 4. Cascade delete: deleting Gamma (ID=3) removes its NOTE_LINKS rows automatically
    EXPECT_EQ(sqlite3_exec(db, "DELETE FROM PATHS WHERE ID = 3;", nullptr, nullptr, nullptr), SQLITE_OK);
    auto backlinksAfterDelete = NoteLinkDb::QueryBacklinksForNote(db, 1, "AlphaRenamed");
    EXPECT_EQ(backlinksAfterDelete.size(), 1u);
    EXPECT_EQ(backlinksAfterDelete[0].sourcePathId, 2);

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
#endif

    if (g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All note link tests passed.\n";
    return EXIT_SUCCESS;
}
