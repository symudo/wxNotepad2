#include "SQLdefs.h"
#include "WebClipperQuery.h"

#include <iostream>
#include <sqlite3.h>
#include <string>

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

sqlite3* CreateTestDatabase() {
    sqlite3* db = nullptr;
    if (sqlite3_open(":memory:", &db) != SQLITE_OK) {
        return nullptr;
    }
    const char* setupSql =
        SQLITE_CREATE_TABLE_PATHS
        SQLITE_CREATE_TABLE_NOTES
        SQLITE_NOTES_ADD_URL;
    char* errMsg = nullptr;
    int rc = sqlite3_exec(db, setupSql, nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        std::cerr << "Failed to initialize test DB: " << (errMsg ? errMsg : "unknown") << "\n";
        sqlite3_free(errMsg);
        sqlite3_close(db);
        return nullptr;
    }
    return db;
}

void InsertNote(sqlite3* db, int pathId, const char* title, int trashed, const char* content, const char* url) {
    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(
        db,
        "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) "
        "VALUES (?, ?, -2, 0, 0, 0, -1, ?);",
        -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, pathId);
    sqlite3_bind_text(stmt, 2, title, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, trashed);
    EXPECT_EQ(sqlite3_step(stmt), SQLITE_DONE);
    sqlite3_finalize(stmt);

    sqlite3_prepare_v2(
        db,
        "INSERT INTO NOTES (PATH_ID, CONTENT, URL) VALUES (?, ?, ?);",
        -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, pathId);
    if (content) {
        sqlite3_bind_text(stmt, 2, content, -1, SQLITE_TRANSIENT);
    } else {
        sqlite3_bind_null(stmt, 2);
    }
    sqlite3_bind_text(stmt, 3, url, -1, SQLITE_TRANSIENT);
    EXPECT_EQ(sqlite3_step(stmt), SQLITE_DONE);
    sqlite3_finalize(stmt);
}

void TestHitAndLatestOrdering() {
    sqlite3* db = CreateTestDatabase();
    EXPECT_TRUE(db != nullptr);
    if (!db) return;

    InsertNote(db, 1, "Older Title", 0, "Older Content", "https://example.com/article");
    InsertNote(db, 2, "Latest Title", 0, "Latest Content", "https://example.com/article");

    const auto res = QueryNoteByUrl(db, "https://example.com/article");
    EXPECT_TRUE(res.found);
    EXPECT_FALSE(res.error);
    EXPECT_EQ(res.title, std::string("Latest Title"));
    EXPECT_EQ(res.content, std::string("Latest Content"));

    sqlite3_close(db);
}

void TestFiltersTrashedNotes() {
    sqlite3* db = CreateTestDatabase();
    EXPECT_TRUE(db != nullptr);
    if (!db) return;

    InsertNote(db, 1, "Active Note", 0, "Visible Content", "https://example.com/trashed-test");
    InsertNote(db, 2, "Trashed Newer Note", 1, "Hidden Content", "https://example.com/trashed-test");
    InsertNote(db, 3, "Only Trashed", 1, "Deleted", "https://example.com/only-trashed");

    const auto activeRes = QueryNoteByUrl(db, "https://example.com/trashed-test");
    EXPECT_TRUE(activeRes.found);
    EXPECT_EQ(activeRes.title, std::string("Active Note"));
    EXPECT_EQ(activeRes.content, std::string("Visible Content"));

    const auto onlyTrashedRes = QueryNoteByUrl(db, "https://example.com/only-trashed");
    EXPECT_FALSE(onlyTrashedRes.found);
    EXPECT_FALSE(onlyTrashedRes.error);
    EXPECT_FALSE(onlyTrashedRes.message.empty());

    sqlite3_close(db);
}

void TestMissAndNullContentAndErrors() {
    const auto nullDbRes = QueryNoteByUrl(nullptr, "https://example.com");
    EXPECT_FALSE(nullDbRes.found);
    EXPECT_TRUE(nullDbRes.error);
    EXPECT_FALSE(nullDbRes.message.empty());

    sqlite3* emptyDb = nullptr;
    EXPECT_EQ(sqlite3_open(":memory:", &emptyDb), SQLITE_OK);
    const auto badSchemaRes = QueryNoteByUrl(emptyDb, "https://example.com");
    EXPECT_FALSE(badSchemaRes.found);
    EXPECT_TRUE(badSchemaRes.error);
    EXPECT_FALSE(badSchemaRes.message.empty());
    sqlite3_close(emptyDb);

    sqlite3* db = CreateTestDatabase();
    EXPECT_TRUE(db != nullptr);
    if (!db) return;

    const auto missRes = QueryNoteByUrl(db, "https://example.com/unknown");
    EXPECT_FALSE(missRes.found);
    EXPECT_FALSE(missRes.error);
    EXPECT_EQ(missRes.message, std::string("No note found for this URL"));

    InsertNote(db, 10, "Empty Content Note", 0, nullptr, "https://example.com/null-content");
    const auto nullContentRes = QueryNoteByUrl(db, "https://example.com/null-content");
    EXPECT_TRUE(nullContentRes.found);
    EXPECT_FALSE(nullContentRes.error);
    EXPECT_EQ(nullContentRes.title, std::string("Empty Content Note"));
    EXPECT_EQ(nullContentRes.content, std::string(""));

    // Verify sqlite3_column_bytes preserves exact byte lengths including embedded NUL bytes
    {
        const std::string binaryTitle("标题\0后半", 13);
        const std::string binaryContent("line1\0line2", 11);
        sqlite3_stmt* stmt = nullptr;
        sqlite3_prepare_v2(
            db,
            "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) "
            "VALUES (11, ?, -2, 0, 0, 0, -1, 0);",
            -1, &stmt, nullptr);
        sqlite3_bind_text(stmt, 1, binaryTitle.data(), static_cast<int>(binaryTitle.size()), SQLITE_TRANSIENT);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_DONE);
        sqlite3_finalize(stmt);

        sqlite3_prepare_v2(
            db,
            "INSERT INTO NOTES (PATH_ID, CONTENT, URL) VALUES (11, ?, 'https://example.com/embedded-nul');",
            -1, &stmt, nullptr);
        sqlite3_bind_text(stmt, 1, binaryContent.data(), static_cast<int>(binaryContent.size()), SQLITE_TRANSIENT);
        EXPECT_EQ(sqlite3_step(stmt), SQLITE_DONE);
        sqlite3_finalize(stmt);

        const auto binRes = QueryNoteByUrl(db, "https://example.com/embedded-nul");
        EXPECT_TRUE(binRes.found);
        EXPECT_FALSE(binRes.error);
        EXPECT_EQ(binRes.title, binaryTitle);
        EXPECT_EQ(binRes.content, binaryContent);
    }

    sqlite3_close(db);
}

} // namespace

int main() {
    TestHitAndLatestOrdering();
    TestFiltersTrashedNotes();
    TestMissAndNullContentAndErrors();

    if (g_failures > 0) {
        std::cerr << g_failures << " test failure(s).\n";
        return 1;
    }
    std::cout << "All web_clipper_query_tests passed!\n";
    return 0;
}
