#include "SqliteTransactionGuard.h"

#include <sqlite3.h>
#include <cstdlib>
#include <iostream>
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

struct ScopedDb {
    sqlite3* db = nullptr;
    ScopedDb() {
        const int rc = sqlite3_open(":memory:", &db);
        EXPECT_EQ(rc, SQLITE_OK);
        EXPECT_TRUE(db != nullptr);
    }
    ~ScopedDb() {
        if (db) {
            sqlite3_close(db);
        }
    }
};

int QueryCount(sqlite3* db, const char* sql) {
    sqlite3_stmt* stmt = nullptr;
    const int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr);
    EXPECT_EQ(rc, SQLITE_OK);
    int count = -1;
    if (rc == SQLITE_OK && sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return count;
}

void TestNullDatabaseHandle() {
    SqliteTransactionGuard tx(nullptr);
    EXPECT_FALSE(tx.IsActive());
    EXPECT_FALSE(static_cast<bool>(tx));
    EXPECT_FALSE(tx.IsCommitted());
    EXPECT_EQ(tx.LastErrorCode(), SQLITE_MISUSE);
    EXPECT_FALSE(tx.LastErrorMessage().empty());
    EXPECT_FALSE(tx.Commit());
    EXPECT_FALSE(tx.Rollback());
}

void TestSuccessfulCommit() {
    ScopedDb sdb;
    EXPECT_EQ(sqlite3_exec(sdb.db, "CREATE TABLE items (id INTEGER PRIMARY KEY, name TEXT UNIQUE);", nullptr, nullptr, nullptr), SQLITE_OK);

    {
        SqliteTransactionGuard tx(sdb.db);
        EXPECT_TRUE(tx.IsActive());
        EXPECT_TRUE(static_cast<bool>(tx));
        EXPECT_FALSE(tx.IsCommitted());
        EXPECT_EQ(sqlite3_get_autocommit(sdb.db), 0);

        EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO items(name) VALUES('alpha');", nullptr, nullptr, nullptr), SQLITE_OK);
        EXPECT_TRUE(tx.Commit());
        EXPECT_TRUE(tx.IsCommitted());
        EXPECT_FALSE(tx.IsActive());
        EXPECT_TRUE(sqlite3_get_autocommit(sdb.db) != 0);

        // Second commit is a safe no-op returning false
        EXPECT_FALSE(tx.Commit());
    }

    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM items;"), 1);
}

void TestAutomaticRollbackOnScopeExit() {
    ScopedDb sdb;
    EXPECT_EQ(sqlite3_exec(sdb.db, "CREATE TABLE items (id INTEGER PRIMARY KEY, name TEXT UNIQUE);", nullptr, nullptr, nullptr), SQLITE_OK);

    {
        SqliteTransactionGuard tx(sdb.db);
        EXPECT_TRUE(tx.IsActive());
        EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO items(name) VALUES('temp');", nullptr, nullptr, nullptr), SQLITE_OK);
        // Leave scope without calling Commit()
    }

    EXPECT_TRUE(sqlite3_get_autocommit(sdb.db) != 0);
    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM items;"), 0);

    // Immediate follow-up transaction must succeed cleanly
    SqliteTransactionGuard followUp(sdb.db);
    EXPECT_TRUE(followUp.IsActive());
    EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO items(name) VALUES('persisted');", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_TRUE(followUp.Commit());
    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM items;"), 1);
}

void TestStatementFailureRollsBackAndRecovers() {
    ScopedDb sdb;
    EXPECT_EQ(sqlite3_exec(sdb.db, "CREATE TABLE tags (id INTEGER PRIMARY KEY, name TEXT UNIQUE);", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO tags(name) VALUES('existing');", nullptr, nullptr, nullptr), SQLITE_OK);

    {
        SqliteTransactionGuard tx(sdb.db);
        EXPECT_TRUE(tx.IsActive());
        EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO tags(name) VALUES('new_tag');", nullptr, nullptr, nullptr), SQLITE_OK);

        // Simulated statement error (duplicate UNIQUE key)
        const int rc = sqlite3_exec(sdb.db, "INSERT INTO tags(name) VALUES('existing');", nullptr, nullptr, nullptr);
        EXPECT_EQ(rc, SQLITE_CONSTRAINT);
        // Early exit without Commit() triggers automatic rollback
    }

    EXPECT_TRUE(sqlite3_get_autocommit(sdb.db) != 0);
    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM tags;"), 1);

    // Immediate follow-up BEGIN TRANSACTION succeeds on the same connection
    SqliteTransactionGuard recovery(sdb.db);
    EXPECT_TRUE(recovery.IsActive());
    EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO tags(name) VALUES('recovered');", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_TRUE(recovery.Commit());
    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM tags;"), 2);
}

void TestCommitFailureRollsBackAndRecovers() {
    ScopedDb sdb;
    EXPECT_EQ(sqlite3_exec(sdb.db, "PRAGMA foreign_keys = ON;", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_exec(sdb.db,
        "CREATE TABLE parents (id INTEGER PRIMARY KEY);"
        "CREATE TABLE children (id INTEGER PRIMARY KEY, parent_id INTEGER NOT NULL "
        "REFERENCES parents(id) DEFERRABLE INITIALLY DEFERRED);",
        nullptr, nullptr, nullptr), SQLITE_OK);

    {
        SqliteTransactionGuard tx(sdb.db);
        EXPECT_TRUE(tx.IsActive());
        // Valid insert followed by deferred FK violation (fails at COMMIT time)
        EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO parents(id) VALUES(1);", nullptr, nullptr, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO children(id, parent_id) VALUES(10, 999);", nullptr, nullptr, nullptr), SQLITE_OK);

        EXPECT_FALSE(tx.Commit());
        EXPECT_FALSE(tx.IsCommitted());
        EXPECT_FALSE(tx.IsActive());
        EXPECT_EQ(tx.LastErrorCode(), SQLITE_CONSTRAINT);
        EXPECT_FALSE(tx.LastErrorMessage().empty());
        // Connection must already be back in autocommit mode immediately after failed Commit()
        EXPECT_TRUE(sqlite3_get_autocommit(sdb.db) != 0);
    }

    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM parents;"), 0);
    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM children;"), 0);

    // Immediate follow-up BEGIN TRANSACTION must succeed cleanly
    SqliteTransactionGuard nextTx(sdb.db);
    EXPECT_TRUE(nextTx.IsActive());
    EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO parents(id) VALUES(2);", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO children(id, parent_id) VALUES(20, 2);", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_TRUE(nextTx.Commit());
    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM parents;"), 1);
    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM children;"), 1);
}

void TestAutoAbortSkipsRedundantRollback() {
    ScopedDb sdb;
    EXPECT_EQ(sqlite3_exec(sdb.db, "CREATE TABLE items (id INTEGER PRIMARY KEY, name TEXT UNIQUE);", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO items(name) VALUES('dup');", nullptr, nullptr, nullptr), SQLITE_OK);

    {
        SqliteTransactionGuard tx(sdb.db);
        EXPECT_TRUE(tx.IsActive());
        EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO items(name) VALUES('before_abort');", nullptr, nullptr, nullptr), SQLITE_OK);

        // ON CONFLICT ROLLBACK causes SQLite itself to abort the active transaction
        const int rc = sqlite3_exec(sdb.db, "INSERT OR ROLLBACK INTO items(name) VALUES('dup');", nullptr, nullptr, nullptr);
        EXPECT_EQ(rc, SQLITE_CONSTRAINT);
        // SQLite already returned the connection to autocommit mode
        EXPECT_TRUE(sqlite3_get_autocommit(sdb.db) != 0);

        // Guard Rollback() must observe autocommit mode and succeed without running a redundant ROLLBACK
        EXPECT_TRUE(tx.Rollback());
        EXPECT_FALSE(tx.IsActive());
    }

    EXPECT_TRUE(sqlite3_get_autocommit(sdb.db) != 0);
    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM items;"), 1);

    // Immediate follow-up transaction succeeds
    SqliteTransactionGuard followUp(sdb.db);
    EXPECT_TRUE(followUp.IsActive());
    EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO items(name) VALUES('after_abort');", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_TRUE(followUp.Commit());
    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM items;"), 2);
}

void TestNestedGuardFailsWithoutBreakingOuter() {
    ScopedDb sdb;
    EXPECT_EQ(sqlite3_exec(sdb.db, "CREATE TABLE items (id INTEGER PRIMARY KEY, name TEXT);", nullptr, nullptr, nullptr), SQLITE_OK);

    SqliteTransactionGuard outer(sdb.db);
    EXPECT_TRUE(outer.IsActive());
    EXPECT_EQ(sqlite3_exec(sdb.db, "INSERT INTO items(name) VALUES('outer');", nullptr, nullptr, nullptr), SQLITE_OK);

    {
        SqliteTransactionGuard inner(sdb.db);
        EXPECT_FALSE(inner.IsActive());
        EXPECT_TRUE(inner.LastErrorCode() != SQLITE_OK);
        EXPECT_FALSE(inner.LastErrorMessage().empty());
        EXPECT_FALSE(inner.Commit());
    }

    // Outer transaction must still be open and committable
    EXPECT_EQ(sqlite3_get_autocommit(sdb.db), 0);
    EXPECT_TRUE(outer.Commit());
    EXPECT_TRUE(sqlite3_get_autocommit(sdb.db) != 0);
    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM items;"), 1);
}

void TestTriggerMigrationRollbackAndRecovery() {
    ScopedDb sdb;
    EXPECT_EQ(sqlite3_exec(sdb.db,
        "CREATE TABLE notes (id INTEGER PRIMARY KEY, content TEXT);"
        "CREATE TABLE audit (note_id INTEGER);"
        "CREATE TRIGGER trg_notes_ad AFTER DELETE ON notes BEGIN INSERT INTO audit(note_id) VALUES(old.id); END;",
        nullptr, nullptr, nullptr), SQLITE_OK);

    // Simulate failed trigger migration (DROP succeeds, malformed CREATE fails)
    {
        SqliteTransactionGuard tx(sdb.db);
        EXPECT_TRUE(tx.IsActive());
        const int rc = sqlite3_exec(sdb.db,
            "DROP TRIGGER IF EXISTS trg_notes_ad; CREATE TRIGGER trg_notes_ad INVALID SQL;",
            nullptr, nullptr, nullptr);
        EXPECT_TRUE(rc != SQLITE_OK);
        // Do not commit -> automatic rollback restores trg_notes_ad
    }

    EXPECT_TRUE(sqlite3_get_autocommit(sdb.db) != 0);
    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM sqlite_master WHERE type='trigger' AND name='trg_notes_ad';"), 1);

    // Follow-up valid migration succeeds on the same connection
    {
        SqliteTransactionGuard tx(sdb.db);
        EXPECT_TRUE(tx.IsActive());
        const int rc = sqlite3_exec(sdb.db,
            "DROP TRIGGER IF EXISTS trg_notes_ad; "
            "CREATE TRIGGER trg_notes_ad AFTER DELETE ON notes BEGIN INSERT INTO audit(note_id) VALUES(old.id + 100); END;",
            nullptr, nullptr, nullptr);
        EXPECT_EQ(rc, SQLITE_OK);
        EXPECT_TRUE(tx.Commit());
    }

    EXPECT_TRUE(sqlite3_get_autocommit(sdb.db) != 0);
    EXPECT_EQ(QueryCount(sdb.db, "SELECT COUNT(*) FROM sqlite_master WHERE type='trigger' AND name='trg_notes_ad';"), 1);
}

} // namespace

int main() {
    TestNullDatabaseHandle();
    TestSuccessfulCommit();
    TestAutomaticRollbackOnScopeExit();
    TestStatementFailureRollsBackAndRecovers();
    TestCommitFailureRollsBackAndRecovers();
    TestAutoAbortSkipsRedundantRollback();
    TestNestedGuardFailsWithoutBreakingOuter();
    TestTriggerMigrationRollbackAndRecovery();

    if (g_failures != 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All sqlite_transaction_guard_tests passed.\n";
    return EXIT_SUCCESS;
}
