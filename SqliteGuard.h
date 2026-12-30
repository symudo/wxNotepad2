#pragma once

#include <sqlite3.h>
#include <utility>

class SqliteStmt {
public:
    SqliteStmt() noexcept = default;

    SqliteStmt(sqlite3* db, const char* sql) noexcept {
        prepare(db, sql);
    }

    ~SqliteStmt() noexcept {
        finalize();
    }

    SqliteStmt(const SqliteStmt&) = delete;
    SqliteStmt& operator=(const SqliteStmt&) = delete;

    SqliteStmt(SqliteStmt&& other) noexcept
        : m_stmt(std::exchange(other.m_stmt, nullptr)),
          m_rc(std::exchange(other.m_rc, SQLITE_OK)) {}

    SqliteStmt& operator=(SqliteStmt&& other) noexcept {
        if (this != &other) {
            finalize();
            m_stmt = std::exchange(other.m_stmt, nullptr);
            m_rc = std::exchange(other.m_rc, SQLITE_OK);
        }
        return *this;
    }

    int prepare(sqlite3* db, const char* sql) noexcept {
        finalize();
        if (!db || !sql) {
            m_rc = SQLITE_MISUSE;
            return m_rc;
        }
        m_rc = sqlite3_prepare_v2(db, sql, -1, &m_stmt, nullptr);
        if (m_rc != SQLITE_OK) {
            m_stmt = nullptr;
        }
        return m_rc;
    }

    void finalize() noexcept {
        if (m_stmt) {
            sqlite3_finalize(m_stmt);
            m_stmt = nullptr;
        }
    }

    [[nodiscard]] sqlite3_stmt** put() noexcept {
        finalize();
        m_rc = SQLITE_OK;
        return &m_stmt;
    }

    [[nodiscard]] sqlite3_stmt* get() const noexcept { return m_stmt; }
    [[nodiscard]] int rc() const noexcept { return m_rc; }
    [[nodiscard]] bool ok() const noexcept { return m_rc == SQLITE_OK && m_stmt != nullptr; }
    [[nodiscard]] explicit operator bool() const noexcept { return ok(); }

    int step() const noexcept {
        return m_stmt ? sqlite3_step(m_stmt) : SQLITE_MISUSE;
    }

    int reset() const noexcept {
        return m_stmt ? sqlite3_reset(m_stmt) : SQLITE_MISUSE;
    }

    int clearBindings() const noexcept {
        return m_stmt ? sqlite3_clear_bindings(m_stmt) : SQLITE_MISUSE;
    }

    int bindInt(int index, int value) const noexcept {
        return m_stmt ? sqlite3_bind_int(m_stmt, index, value) : SQLITE_MISUSE;
    }

    int bindInt64(int index, sqlite3_int64 value) const noexcept {
        return m_stmt ? sqlite3_bind_int64(m_stmt, index, value) : SQLITE_MISUSE;
    }

    int bindText(int index, const char* text, int nBytes = -1,
                 void (*destructor)(void*) = SQLITE_TRANSIENT) const noexcept {
        return m_stmt ? sqlite3_bind_text(m_stmt, index, text, nBytes, destructor) : SQLITE_MISUSE;
    }

    int bindBlob(int index, const void* data, int nBytes,
                 void (*destructor)(void*) = SQLITE_TRANSIENT) const noexcept {
        return m_stmt ? sqlite3_bind_blob(m_stmt, index, data, nBytes, destructor) : SQLITE_MISUSE;
    }

    int bindNull(int index) const noexcept {
        return m_stmt ? sqlite3_bind_null(m_stmt, index) : SQLITE_MISUSE;
    }

private:
    sqlite3_stmt* m_stmt = nullptr;
    int m_rc = SQLITE_OK;
};

class SqliteTransaction {
public:
    explicit SqliteTransaction(sqlite3* db, const char* beginSql = "BEGIN TRANSACTION;") noexcept
        : m_db(db) {
        if (!m_db || !beginSql) {
            m_rc = SQLITE_MISUSE;
            return;
        }
        m_rc = sqlite3_exec(m_db, beginSql, nullptr, nullptr, nullptr);
        m_active = (m_rc == SQLITE_OK);
    }

    ~SqliteTransaction() noexcept {
        rollback();
    }

    SqliteTransaction(const SqliteTransaction&) = delete;
    SqliteTransaction& operator=(const SqliteTransaction&) = delete;
    SqliteTransaction(SqliteTransaction&&) = delete;
    SqliteTransaction& operator=(SqliteTransaction&&) = delete;

    [[nodiscard]] bool active() const noexcept { return m_active; }
    [[nodiscard]] bool ok() const noexcept { return m_active; }
    [[nodiscard]] explicit operator bool() const noexcept { return m_active; }
    [[nodiscard]] int rc() const noexcept { return m_rc; }

    [[nodiscard]] bool commit() noexcept {
        if (!m_active) {
            return false;
        }
        m_rc = sqlite3_exec(m_db, "COMMIT;", nullptr, nullptr, nullptr);
        if (m_rc == SQLITE_OK) {
            m_active = false;
            return true;
        }
        // Leave m_active true so sqlite3_errmsg(db) stays intact for caller logging
        // and the destructor (or an explicit rollback() call) issues ROLLBACK.
        return false;
    }

    void rollback() noexcept {
        if (m_active && m_db) {
            sqlite3_exec(m_db, "ROLLBACK;", nullptr, nullptr, nullptr);
            m_active = false;
        }
    }

private:
    sqlite3* m_db = nullptr;
    int m_rc = SQLITE_OK;
    bool m_active = false;
};
