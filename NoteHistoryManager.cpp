#include "NoteHistoryManager.h"

#include <sqlite3.h>
#include <cstdio>
#include <cstring>

namespace {

bool ToUtcTm(std::time_t epoch, std::tm& outTm) {
#if defined(_WIN32)
    return gmtime_s(&outTm, &epoch) == 0;
#else
    return gmtime_r(&epoch, &outTm) != nullptr;
#endif
}

struct StoredNoteState {
    bool found = false;
    std::string content;
    std::vector<unsigned char> styleData;
};

StoredNoteState LoadCurrentNoteState(sqlite3* db, int noteId) {
    StoredNoteState state;
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT CONTENT, STYLEDATA FROM NOTES WHERE ID = ?;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return state;
    }
    sqlite3_bind_int(stmt, 1, noteId);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        state.found = true;
        const unsigned char* text = sqlite3_column_text(stmt, 0);
        int textBytes = sqlite3_column_bytes(stmt, 0);
        if (text && textBytes > 0) {
            state.content.assign(reinterpret_cast<const char*>(text), static_cast<size_t>(textBytes));
        }
        const void* blob = sqlite3_column_blob(stmt, 1);
        int blobBytes = sqlite3_column_bytes(stmt, 1);
        if (blob && blobBytes > 0) {
            const unsigned char* bytes = static_cast<const unsigned char*>(blob);
            state.styleData.assign(bytes, bytes + blobBytes);
        }
    }
    sqlite3_finalize(stmt);
    return state;
}

struct LatestRevisionMeta {
    bool found = false;
    int64_t epochSeconds = 0;
    std::string content;
    std::vector<unsigned char> styleData;
};

LatestRevisionMeta LoadLatestRevisionMeta(sqlite3* db, int noteId) {
    LatestRevisionMeta meta;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT CONTENT, STYLEDATA, CAST(strftime('%s', CREATED_AT) AS INTEGER) "
        "FROM NOTE_REVISIONS WHERE NOTE_ID = ? ORDER BY CREATED_AT DESC, ID DESC LIMIT 1;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return meta;
    }
    sqlite3_bind_int(stmt, 1, noteId);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        meta.found = true;
        const unsigned char* text = sqlite3_column_text(stmt, 0);
        int textBytes = sqlite3_column_bytes(stmt, 0);
        if (text && textBytes > 0) {
            meta.content.assign(reinterpret_cast<const char*>(text), static_cast<size_t>(textBytes));
        }
        const void* blob = sqlite3_column_blob(stmt, 1);
        int blobBytes = sqlite3_column_bytes(stmt, 1);
        if (blob && blobBytes > 0) {
            const unsigned char* bytes = static_cast<const unsigned char*>(blob);
            meta.styleData.assign(bytes, bytes + blobBytes);
        }
        meta.epochSeconds = sqlite3_column_int64(stmt, 2);
    }
    sqlite3_finalize(stmt);
    return meta;
}

bool InsertRevisionRow(
    sqlite3* db,
    int noteId,
    const std::string& content,
    const std::vector<unsigned char>& styleData,
    const std::string& createdAtUtc) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO NOTE_REVISIONS (NOTE_ID, CONTENT, STYLEDATA, CREATED_AT) VALUES (?, ?, ?, ?);";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_int(stmt, 1, noteId);
    sqlite3_bind_text(stmt, 2, content.c_str(), static_cast<int>(content.size()), SQLITE_TRANSIENT);
    if (styleData.empty()) {
        sqlite3_bind_null(stmt, 3);
    } else {
        sqlite3_bind_blob(stmt, 3, styleData.data(), static_cast<int>(styleData.size()), SQLITE_TRANSIENT);
    }
    sqlite3_bind_text(stmt, 4, createdAtUtc.c_str(), static_cast<int>(createdAtUtc.size()), SQLITE_TRANSIENT);
    bool ok = (sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
    return ok;
}

} // namespace

int NormalizeSnapshotIntervalMinutes(long value) {
    if (value <= 0) return 0;
    if (value > 1440) return 1440;
    return static_cast<int>(value);
}

int NormalizeRevisionRetentionDays(long value) {
    if (value <= 0) return 0;
    if (value > 3650) return 3650;
    return static_cast<int>(value);
}

int NormalizeMaxRevisionsPerNote(long value) {
    if (value < 1) return 1;
    if (value > 500) return 500;
    return static_cast<int>(value);
}

std::string FormatUtcTimestamp(std::time_t epochSeconds) {
    std::tm utcTm{};
    if (!ToUtcTm(epochSeconds, utcTm)) {
        return "1970-01-01 00:00:00";
    }
    char buf[32] = { 0 };
    if (std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &utcTm) == 0) {
        return "1970-01-01 00:00:00";
    }
    return std::string(buf);
}

bool CaptureNoteRevisionIfNeeded(
    sqlite3* db,
    int noteId,
    const std::string& newContent,
    const NoteRevisionSettings& settings,
    bool force,
    std::time_t nowEpoch) {
    if (!db || noteId <= 0) {
        return false;
    }
    if (!force && settings.snapshotIntervalMinutes <= 0) {
        return false;
    }

    const std::time_t effectiveNow = (nowEpoch > 0) ? nowEpoch : std::time(nullptr);
    StoredNoteState current = LoadCurrentNoteState(db, noteId);
    if (!current.found) {
        return false;
    }

    if (!force) {
        // Skip unchanged content and skip capturing an empty initial note state
        if (current.content.empty() || current.content == newContent) {
            return false;
        }
    }

    LatestRevisionMeta latest = LoadLatestRevisionMeta(db, noteId);
    if (latest.found) {
        if (latest.content == current.content && latest.styleData == current.styleData) {
            return false;
        }
        if (!force) {
            const int64_t intervalSeconds = static_cast<int64_t>(settings.snapshotIntervalMinutes) * 60;
            const int64_t elapsed = static_cast<int64_t>(effectiveNow) - latest.epochSeconds;
            if (elapsed >= 0 && elapsed < intervalSeconds) {
                return false;
            }
        }
    }

    const std::string createdAtUtc = FormatUtcTimestamp(effectiveNow);
    if (!InsertRevisionRow(db, noteId, current.content, current.styleData, createdAtUtc)) {
        return false;
    }

    PruneNoteRevisions(db, noteId, settings, effectiveNow);
    return true;
}

bool PruneNoteRevisions(
    sqlite3* db,
    int noteId,
    const NoteRevisionSettings& settings,
    std::time_t nowEpoch) {
    if (!db || noteId <= 0) {
        return false;
    }
    const std::time_t effectiveNow = (nowEpoch > 0) ? nowEpoch : std::time(nullptr);
    bool ok = true;

    if (settings.retentionDays > 0) {
        const std::time_t cutoffEpoch = effectiveNow - static_cast<std::time_t>(settings.retentionDays) * 86400;
        const std::string cutoffUtc = FormatUtcTimestamp(cutoffEpoch);
        sqlite3_stmt* stmt = nullptr;
        const char* sql = "DELETE FROM NOTE_REVISIONS WHERE NOTE_ID = ? AND CREATED_AT < ?;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int(stmt, 1, noteId);
            sqlite3_bind_text(stmt, 2, cutoffUtc.c_str(), static_cast<int>(cutoffUtc.size()), SQLITE_TRANSIENT);
            if (sqlite3_step(stmt) != SQLITE_DONE) {
                ok = false;
            }
            sqlite3_finalize(stmt);
        } else {
            ok = false;
        }
    }

    if (settings.maxRevisionsPerNote > 0) {
        sqlite3_stmt* stmt = nullptr;
        const char* sql =
            "DELETE FROM NOTE_REVISIONS WHERE NOTE_ID = ? AND ID NOT IN ("
            "  SELECT ID FROM NOTE_REVISIONS WHERE NOTE_ID = ? ORDER BY CREATED_AT DESC, ID DESC LIMIT ?"
            ");";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int(stmt, 1, noteId);
            sqlite3_bind_int(stmt, 2, noteId);
            sqlite3_bind_int(stmt, 3, settings.maxRevisionsPerNote);
            if (sqlite3_step(stmt) != SQLITE_DONE) {
                ok = false;
            }
            sqlite3_finalize(stmt);
        } else {
            ok = false;
        }
    }

    return ok;
}

std::vector<NoteRevision> ListNoteRevisions(sqlite3* db, int noteId) {
    std::vector<NoteRevision> revisions;
    if (!db || noteId <= 0) {
        return revisions;
    }

    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT ID, NOTE_ID, CONTENT, STYLEDATA, CREATED_AT "
        "FROM NOTE_REVISIONS WHERE NOTE_ID = ? ORDER BY CREATED_AT DESC, ID DESC;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return revisions;
    }

    sqlite3_bind_int(stmt, 1, noteId);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        NoteRevision rev;
        rev.id = sqlite3_column_int64(stmt, 0);
        rev.noteId = sqlite3_column_int(stmt, 1);
        const unsigned char* text = sqlite3_column_text(stmt, 2);
        int textBytes = sqlite3_column_bytes(stmt, 2);
        if (text && textBytes > 0) {
            rev.content.assign(reinterpret_cast<const char*>(text), static_cast<size_t>(textBytes));
        }
        const void* blob = sqlite3_column_blob(stmt, 3);
        int blobBytes = sqlite3_column_bytes(stmt, 3);
        if (blob && blobBytes > 0) {
            const unsigned char* bytes = static_cast<const unsigned char*>(blob);
            rev.styleData.assign(bytes, bytes + blobBytes);
        }
        const unsigned char* created = sqlite3_column_text(stmt, 4);
        if (created) {
            rev.createdAt.assign(reinterpret_cast<const char*>(created));
        }
        revisions.push_back(std::move(rev));
    }
    sqlite3_finalize(stmt);
    return revisions;
}

bool RestoreNoteRevision(
    sqlite3* db,
    int noteId,
    int64_t revisionId,
    const NoteRevisionSettings& settings,
    std::string* errorOut,
    std::time_t nowEpoch) {
    if (!db || noteId <= 0 || revisionId <= 0) {
        if (errorOut) *errorOut = "Invalid database handle or revision ID.";
        return false;
    }

    if (sqlite3_exec(db, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        if (errorOut) *errorOut = sqlite3_errmsg(db);
        return false;
    }

    // 1. Load target revision
    std::string targetContent;
    std::vector<unsigned char> targetStyle;
    bool targetFound = false;
    {
        sqlite3_stmt* stmt = nullptr;
        const char* sql = "SELECT CONTENT, STYLEDATA FROM NOTE_REVISIONS WHERE ID = ? AND NOTE_ID = ?;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(stmt, 1, revisionId);
            sqlite3_bind_int(stmt, 2, noteId);
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                targetFound = true;
                const unsigned char* text = sqlite3_column_text(stmt, 0);
                int textBytes = sqlite3_column_bytes(stmt, 0);
                if (text && textBytes > 0) {
                    targetContent.assign(reinterpret_cast<const char*>(text), static_cast<size_t>(textBytes));
                }
                const void* blob = sqlite3_column_blob(stmt, 1);
                int blobBytes = sqlite3_column_bytes(stmt, 1);
                if (blob && blobBytes > 0) {
                    const unsigned char* bytes = static_cast<const unsigned char*>(blob);
                    targetStyle.assign(bytes, bytes + blobBytes);
                }
            }
            sqlite3_finalize(stmt);
        }
    }

    if (!targetFound) {
        if (errorOut) *errorOut = "Requested revision not found.";
        sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
        return false;
    }

    // 2. Save current note content as a safety snapshot before overwriting
    const std::time_t effectiveNow = (nowEpoch > 0) ? nowEpoch : std::time(nullptr);
    StoredNoteState current = LoadCurrentNoteState(db, noteId);
    if (!current.found) {
        if (errorOut) *errorOut = "Target note not found.";
        sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
        return false;
    }

    if (current.content != targetContent || current.styleData != targetStyle) {
        LatestRevisionMeta latest = LoadLatestRevisionMeta(db, noteId);
        const bool sameAsLatest =
            latest.found && latest.content == current.content && latest.styleData == current.styleData;
        if (!sameAsLatest) {
            const std::string createdAtUtc = FormatUtcTimestamp(effectiveNow);
            if (!InsertRevisionRow(db, noteId, current.content, current.styleData, createdAtUtc)) {
                if (errorOut) *errorOut = sqlite3_errmsg(db);
                sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
                return false;
            }
        }
    }

    // 3. Restore revision into NOTES (updating CONTENT triggers TRIGGER_NOTES_AU for NOTES_FTS)
    bool updateOk = false;
    {
        sqlite3_stmt* stmt = nullptr;
        const char* sql =
            "UPDATE NOTES SET CONTENT = ?, STYLEDATA = ?, "
            "MODIFY_TIME = CURRENT_TIMESTAMP, ACCESS_TIME = CURRENT_TIMESTAMP "
            "WHERE ID = ?;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, targetContent.c_str(), static_cast<int>(targetContent.size()), SQLITE_TRANSIENT);
            if (targetStyle.empty()) {
                sqlite3_bind_null(stmt, 2);
            } else {
                sqlite3_bind_blob(stmt, 2, targetStyle.data(), static_cast<int>(targetStyle.size()), SQLITE_TRANSIENT);
            }
            sqlite3_bind_int(stmt, 3, noteId);
            updateOk = (sqlite3_step(stmt) == SQLITE_DONE);
            sqlite3_finalize(stmt);
        }
    }

    if (!updateOk) {
        if (errorOut) *errorOut = sqlite3_errmsg(db);
        sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
        return false;
    }

    PruneNoteRevisions(db, noteId, settings, effectiveNow);

    if (sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        if (errorOut) *errorOut = sqlite3_errmsg(db);
        sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
        return false;
    }
    return true;
}
