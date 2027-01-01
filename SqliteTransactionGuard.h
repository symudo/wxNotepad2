#pragma once

#include <sqlite3.h>
#include <string>

class SqliteTransactionGuard {
public:
    explicit SqliteTransactionGuard(sqlite3* db) : m_db(db) {
        if (!m_db) {
            m_lastErrorCode = SQLITE_MISUSE;
            m_lastErrorMessage = "Null sqlite3 database handle";
            return;
        }

        char* errMsg = nullptr;
        const int rc = sqlite3_exec(m_db, "BEGIN TRANSACTION;", nullptr, nullptr, &errMsg);
        if (rc == SQLITE_OK) {
            m_active = true;
            m_lastErrorCode = SQLITE_OK;
        } else {
            m_lastErrorCode = rc;
            SetErrorMessage(errMsg);
        }
        if (errMsg) {
            sqlite3_free(errMsg);
        }
    }

    ~SqliteTransactionGuard() noexcept {
        if (m_active && m_db) {
            Rollback();
        }
    }

    SqliteTransactionGuard(const SqliteTransactionGuard&) = delete;
    SqliteTransactionGuard& operator=(const SqliteTransactionGuard&) = delete;
    SqliteTransactionGuard(SqliteTransactionGuard&&) = delete;
    SqliteTransactionGuard& operator=(SqliteTransactionGuard&&) = delete;

    [[nodiscard]] bool IsActive() const noexcept { return m_active; }
    [[nodiscard]] bool IsCommitted() const noexcept { return m_committed; }
    explicit operator bool() const noexcept { return m_active; }

    [[nodiscard]] int LastErrorCode() const noexcept { return m_lastErrorCode; }
    [[nodiscard]] const std::string& LastErrorMessage() const noexcept { return m_lastErrorMessage; }

    [[nodiscard]] bool Commit() {
        if (!m_active || !m_db) {
            return false;
        }

        char* errMsg = nullptr;
        const int rc = sqlite3_exec(m_db, "COMMIT;", nullptr, nullptr, &errMsg);
        if (rc == SQLITE_OK) {
            m_active = false;
            m_committed = true;
            m_lastErrorCode = SQLITE_OK;
            m_lastErrorMessage.clear();
            if (errMsg) {
                sqlite3_free(errMsg);
            }
            return true;
        }

        m_lastErrorCode = rc;
        SetErrorMessage(errMsg);
        if (errMsg) {
            sqlite3_free(errMsg);
        }

        // Immediately roll back if SQLite did not auto-abort the transaction
        Rollback();
        return false;
    }

    bool Rollback() noexcept {
        if (!m_active || !m_db) {
            return false;
        }

        m_active = false;

        // Only issue ROLLBACK if the connection is still inside an active transaction
        if (sqlite3_get_autocommit(m_db) != 0) {
            return true;
        }

        char* errMsg = nullptr;
        const int rc = sqlite3_exec(m_db, "ROLLBACK;", nullptr, nullptr, &errMsg);
        if (rc != SQLITE_OK && m_lastErrorCode == SQLITE_OK) {
            m_lastErrorCode = rc;
            SetErrorMessage(errMsg);
        }
        if (errMsg) {
            sqlite3_free(errMsg);
        }
        return rc == SQLITE_OK;
    }

private:
    void SetErrorMessage(const char* errMsg) noexcept {
        try {
            if (errMsg && errMsg[0] != '\0') {
                m_lastErrorMessage = errMsg;
            } else if (m_db) {
                const char* msg = sqlite3_errmsg(m_db);
                m_lastErrorMessage = msg ? msg : "";
            } else {
                m_lastErrorMessage.clear();
            }
        } catch (...) {
            // Preserve noexcept guarantee on rollback/destruction paths
        }
    }

    sqlite3* m_db = nullptr;
    bool m_active = false;
    bool m_committed = false;
    int m_lastErrorCode = SQLITE_OK;
    std::string m_lastErrorMessage;
};
