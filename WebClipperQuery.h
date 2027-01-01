#pragma once

#include <sqlite3.h>
#include <string>

struct WebClipperNoteLookupResult {
    bool found = false;
    bool error = false;
    std::string title;
    std::string content;
    std::string message;
};

inline WebClipperNoteLookupResult QueryNoteByUrl(sqlite3* db, const std::string& url) {
    WebClipperNoteLookupResult result;
    if (!db) {
        result.error = true;
        result.message = "Database unavailable";
        return result;
    }

    const char* sql =
        "SELECT P.NAME, N.CONTENT "
        "FROM NOTES N "
        "INNER JOIN PATHS P ON N.PATH_ID = P.ID "
        "WHERE N.URL = ? AND P.TRASHED = 0 "
        "ORDER BY N.ID DESC LIMIT 1;";

    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        result.error = true;
        const char* err = sqlite3_errmsg(db);
        result.message = (err && err[0] != '\0') ? std::string("Database query failed: ") + err : "Database query failed";
        return result;
    }

    rc = sqlite3_bind_text(stmt, 1, url.c_str(), static_cast<int>(url.size()), SQLITE_TRANSIENT);
    if (rc != SQLITE_OK) {
        result.error = true;
        const char* err = sqlite3_errmsg(db);
        result.message = (err && err[0] != '\0') ? std::string("Database bind failed: ") + err : "Database bind failed";
        sqlite3_finalize(stmt);
        return result;
    }

    rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        const unsigned char* titleText = sqlite3_column_text(stmt, 0);
        const int titleBytes = sqlite3_column_bytes(stmt, 0);
        const unsigned char* contentText = sqlite3_column_text(stmt, 1);
        const int contentBytes = sqlite3_column_bytes(stmt, 1);
        result.found = true;
        result.title = (titleText && titleBytes > 0)
            ? std::string(reinterpret_cast<const char*>(titleText), static_cast<size_t>(titleBytes))
            : "";
        result.content = (contentText && contentBytes > 0)
            ? std::string(reinterpret_cast<const char*>(contentText), static_cast<size_t>(contentBytes))
            : "";
    } else if (rc == SQLITE_DONE) {
        result.found = false;
        result.message = "No note found for this URL";
    } else {
        result.error = true;
        const char* err = sqlite3_errmsg(db);
        result.message = (err && err[0] != '\0') ? std::string("Database query error: ") + err : "Database query error";
    }

    sqlite3_finalize(stmt);
    return result;
}
