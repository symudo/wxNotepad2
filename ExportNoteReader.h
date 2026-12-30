#pragma once
#ifndef _EXPORTNOTEREADER_H_
#define _EXPORTNOTEREADER_H_

#include <sqlite3.h>
#include <string>

// Plain-text export helper that reuses a single prepared SELECT CONTENT statement
// inside a single read transaction, omitting unused STYLEDATA BLOBs.
class PlainTextExportSession {
public:
    explicit PlainTextExportSession(sqlite3* db)
        : m_db(db) {
        if (!m_db) {
            return;
        }
        if (sqlite3_get_autocommit(m_db) != 0) {
            if (sqlite3_exec(m_db, "BEGIN DEFERRED;", nullptr, nullptr, nullptr) == SQLITE_OK) {
                m_startedTransaction = true;
            }
        }
        const char* sql = "SELECT CONTENT FROM NOTES WHERE ID = ?;";
        if (sqlite3_prepare_v2(m_db, sql, -1, &m_stmt, nullptr) != SQLITE_OK) {
            m_stmt = nullptr;
        }
    }

    ~PlainTextExportSession() {
        if (m_stmt) {
            sqlite3_finalize(m_stmt);
            m_stmt = nullptr;
        }
        if (m_db && m_startedTransaction) {
            sqlite3_exec(m_db, "COMMIT;", nullptr, nullptr, nullptr);
            m_startedTransaction = false;
        }
    }

    PlainTextExportSession(const PlainTextExportSession&) = delete;
    PlainTextExportSession& operator=(const PlainTextExportSession&) = delete;
    PlainTextExportSession(PlainTextExportSession&&) = delete;
    PlainTextExportSession& operator=(PlainTextExportSession&&) = delete;

    bool IsValid() const { return m_stmt != nullptr; }
    bool StartedTransaction() const { return m_startedTransaction; }

    // Reads the UTF-8 CONTENT column for noteId into outUtf8.
    // Returns true if a row was found, false otherwise (outUtf8 is cleared).
    bool ReadNoteContentUtf8(int noteId, std::string& outUtf8) {
        outUtf8.clear();
        if (!m_stmt || noteId == -1) {
            return false;
        }
        sqlite3_reset(m_stmt);
        sqlite3_clear_bindings(m_stmt);
        if (sqlite3_bind_int(m_stmt, 1, noteId) != SQLITE_OK) {
            return false;
        }
        int rc = sqlite3_step(m_stmt);
        bool found = false;
        if (rc == SQLITE_ROW) {
            found = true;
            const unsigned char* text = sqlite3_column_text(m_stmt, 0);
            int bytes = sqlite3_column_bytes(m_stmt, 0);
            if (text && bytes > 0) {
                outUtf8.assign(reinterpret_cast<const char*>(text), static_cast<size_t>(bytes));
            }
        }
        sqlite3_reset(m_stmt);
        return found;
    }

private:
    sqlite3* m_db = nullptr;
    sqlite3_stmt* m_stmt = nullptr;
    bool m_startedTransaction = false;
};

#endif // _EXPORTNOTEREADER_H_
