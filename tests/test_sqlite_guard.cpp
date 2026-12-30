#include "SqliteGuard.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <type_traits>
#include <utility>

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

static_assert(!std::is_copy_constructible_v<SqliteStmt>);
static_assert(!std::is_copy_assignable_v<SqliteStmt>);
static_assert(std::is_move_constructible_v<SqliteStmt>);
static_assert(std::is_move_assignable_v<SqliteStmt>);

static_assert(!std::is_copy_constructible_v<SqliteTransaction>);
static_assert(!std::is_copy_assignable_v<SqliteTransaction>);
static_assert(!std::is_move_constructible_v<SqliteTransaction>);
static_assert(!std::is_move_assignable_v<SqliteTransaction>);

sqlite3* OpenMemoryDb() {
    sqlite3* db = nullptr;
    int rc = sqlite3_open(":memory:", &db);
    EXPECT_EQ(rc, SQLITE_OK);
    EXPECT_TRUE(db != nullptr);
    return db;
}

int CountRows(sqlite3* db, const char* table) {
    std::string sql = std::string("SELECT COUNT(*) FROM ") + table + ";";
    SqliteStmt stmt(db, sql.c_str());
    EXPECT_TRUE(stmt.ok());
    if (!stmt.ok()) return -1;
    EXPECT_EQ(stmt.step(), SQLITE_ROW);
    return sqlite3_column_int(stmt.get(), 0);
}

void TestStmtFinalizationAndMove() {
    sqlite3* db = OpenMemoryDb();
    EXPECT_EQ(sqlite3_exec(db, "CREATE TABLE items (id INTEGER PRIMARY KEY, name TEXT);", nullptr, nullptr, nullptr), SQLITE_OK);

    {
        SqliteStmt insertStmt(db, "INSERT INTO items (name) VALUES (?);");
        EXPECT_TRUE(insertStmt.ok());
        EXPECT_EQ(insertStmt.rc(), SQLITE_OK);
        EXPECT_TRUE(insertStmt.get() != nullptr);

        // Move construction transfers ownership and nulls source
        SqliteStmt movedStmt(std::move(insertStmt));
        EXPECT_FALSE(insertStmt.ok());
        EXPECT_TRUE(insertStmt.get() == nullptr);
        EXPECT_TRUE(movedStmt.ok());

        EXPECT_EQ(movedStmt.bindText(1, "alpha"), SQLITE_OK);
        EXPECT_EQ(movedStmt.step(), SQLITE_DONE);
        EXPECT_EQ(movedStmt.reset(), SQLITE_OK);

        // Move assignment finalizes previous target and transfers ownership
        SqliteStmt targetStmt(db, "SELECT 1;");
        EXPECT_TRUE(targetStmt.ok());
        targetStmt = std::move(movedStmt);
        EXPECT_FALSE(movedStmt.ok());
        EXPECT_TRUE(targetStmt.ok());

        EXPECT_EQ(targetStmt.bindText(1, "beta"), SQLITE_OK);
        EXPECT_EQ(targetStmt.step(), SQLITE_DONE);
    }

    // Invalid SQL fails cleanly without leaking a statement handle
    {
        SqliteStmt badStmt(db, "SELECT * FROM nonexistent_table;");
        EXPECT_FALSE(badStmt.ok());
        EXPECT_TRUE(badStmt.get() == nullptr);
        EXPECT_TRUE(badStmt.rc() != SQLITE_OK);
    }

    EXPECT_EQ(CountRows(db, "items"), 2);
    // sqlite3_close returns SQLITE_BUSY if any prepared statement was leaked
    EXPECT_EQ(sqlite3_close(db), SQLITE_OK);
}

void TestStmtPutAndReuse() {
    sqlite3* db = OpenMemoryDb();
    EXPECT_EQ(sqlite3_exec(db, "CREATE TABLE entries (id INTEGER PRIMARY KEY, val INTEGER);", nullptr, nullptr, nullptr), SQLITE_OK);

    {
        SqliteStmt stmt;
        EXPECT_FALSE(stmt.ok());
        EXPECT_TRUE(stmt.get() == nullptr);

        // Initial prepare via put()
        int rc = sqlite3_prepare_v2(db, "INSERT INTO entries (val) VALUES (?);", -1, stmt.put(), nullptr);
        EXPECT_EQ(rc, SQLITE_OK);
        EXPECT_TRUE(stmt.ok());
        EXPECT_TRUE(stmt.get() != nullptr);
        EXPECT_EQ(stmt.bindInt(1, 10), SQLITE_OK);
        EXPECT_EQ(stmt.step(), SQLITE_DONE);

        // Reuse the same SqliteStmt via put() — must finalize previous handle before returning &m_stmt
        rc = sqlite3_prepare_v2(db, "UPDATE entries SET val = ? WHERE val = ?;", -1, stmt.put(), nullptr);
        EXPECT_EQ(rc, SQLITE_OK);
        EXPECT_TRUE(stmt.ok());
        EXPECT_EQ(stmt.bindInt(1, 42), SQLITE_OK);
        EXPECT_EQ(stmt.bindInt(2, 10), SQLITE_OK);
        EXPECT_EQ(stmt.step(), SQLITE_DONE);

        // Failed prepare() followed by successful put() resets m_rc so ok() reflects the new handle
        EXPECT_TRUE(stmt.prepare(db, "SELECT * FROM nonexistent_table;") != SQLITE_OK);
        EXPECT_FALSE(stmt.ok());
        rc = sqlite3_prepare_v2(db, "SELECT val FROM entries;", -1, stmt.put(), nullptr);
        EXPECT_EQ(rc, SQLITE_OK);
        EXPECT_TRUE(stmt.ok());
        EXPECT_EQ(stmt.step(), SQLITE_ROW);
        EXPECT_EQ(sqlite3_column_int(stmt.get(), 0), 42);

        // Failed sqlite3_prepare_v2 via put() finalizes previous handle and leaves stmt empty
        rc = sqlite3_prepare_v2(db, "SELECT * FROM nonexistent_table;", -1, stmt.put(), nullptr);
        EXPECT_TRUE(rc != SQLITE_OK);
        EXPECT_FALSE(stmt.ok());
        EXPECT_TRUE(stmt.get() == nullptr);
    }

    EXPECT_EQ(CountRows(db, "entries"), 1);
    // sqlite3_close returns SQLITE_BUSY if any prepared statement from put() was leaked
    EXPECT_EQ(sqlite3_close(db), SQLITE_OK);
}

void TestTransactionCommitAndAutoRollback() {
    sqlite3* db = OpenMemoryDb();
    EXPECT_EQ(sqlite3_exec(db, "CREATE TABLE notes (id INTEGER PRIMARY KEY, body TEXT);", nullptr, nullptr, nullptr), SQLITE_OK);

    // Explicit commit persists rows
    {
        SqliteTransaction tx(db);
        EXPECT_TRUE(tx.ok());
        EXPECT_TRUE(tx.active());
        {
            SqliteStmt stmt(db, "INSERT INTO notes (body) VALUES (?);");
            EXPECT_TRUE(stmt.ok());
            EXPECT_EQ(stmt.bindText(1, "committed"), SQLITE_OK);
            EXPECT_EQ(stmt.step(), SQLITE_DONE);
        }
        EXPECT_TRUE(tx.commit());
        EXPECT_FALSE(tx.active());
    }
    EXPECT_EQ(CountRows(db, "notes"), 1);

    // Early scope exit without commit rolls back automatically
    {
        SqliteTransaction tx(db);
        EXPECT_TRUE(tx.ok());
        {
            SqliteStmt stmt(db, "INSERT INTO notes (body) VALUES (?);");
            EXPECT_TRUE(stmt.ok());
            EXPECT_EQ(stmt.bindText(1, "rolled_back"), SQLITE_OK);
            EXPECT_EQ(stmt.step(), SQLITE_DONE);
        }
        // Leave scope without calling tx.commit()
    }
    EXPECT_EQ(CountRows(db, "notes"), 1);
    EXPECT_TRUE(sqlite3_get_autocommit(db) != 0);

    EXPECT_EQ(sqlite3_close(db), SQLITE_OK);
}

void TestTransactionFailedCommitRollback() {
    sqlite3* db = OpenMemoryDb();
    EXPECT_EQ(sqlite3_exec(db,
        "PRAGMA foreign_keys = ON;"
        "CREATE TABLE parents (id INTEGER PRIMARY KEY);"
        "CREATE TABLE children (id INTEGER PRIMARY KEY, parent_id INTEGER NOT NULL "
        "REFERENCES parents(id) DEFERRABLE INITIALLY DEFERRED);",
        nullptr, nullptr, nullptr), SQLITE_OK);

    {
        SqliteTransaction tx(db);
        EXPECT_TRUE(tx.ok());
        {
            SqliteStmt stmt(db, "INSERT INTO children (parent_id) VALUES (?);");
            EXPECT_TRUE(stmt.ok());
            EXPECT_EQ(stmt.bindInt(1, 999), SQLITE_OK);
            EXPECT_EQ(stmt.step(), SQLITE_DONE);
        }

        // Deferred FK violation causes COMMIT to fail
        EXPECT_FALSE(tx.commit());
        EXPECT_TRUE(tx.rc() != SQLITE_OK);
        // Transaction remains marked active so destructor issues ROLLBACK
        EXPECT_TRUE(tx.active());
    }

    // Connection must be back in autocommit mode with zero persisted rows
    EXPECT_TRUE(sqlite3_get_autocommit(db) != 0);
    EXPECT_EQ(CountRows(db, "children"), 0);
    EXPECT_EQ(sqlite3_close(db), SQLITE_OK);
}

} // namespace

int main() {
    TestStmtFinalizationAndMove();
    TestStmtPutAndReuse();
    TestTransactionCommitAndAutoRollback();
    TestTransactionFailedCommitRollback();

    if (g_failures > 0) {
        std::cerr << g_failures << " test(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All SqliteGuard tests passed.\n";
    return EXIT_SUCCESS;
}
