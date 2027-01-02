#pragma once

#include "NoteLinkDb.h"

#include <sqlite3.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace NoteRevision {

inline constexpr int kDefaultSnapshotIntervalMinutes = 5;
inline constexpr int kDefaultMaxRevisionsPerNote = 50;
inline constexpr int kDefaultRetentionDays = 30;

inline constexpr int kMinSnapshotIntervalMinutes = 1;
inline constexpr int kMaxSnapshotIntervalMinutes = 1440;
inline constexpr int kMinMaxRevisionsPerNote = 1;
inline constexpr int kMaxMaxRevisionsPerNote = 1000;
inline constexpr int kMinRetentionDays = 1;
inline constexpr int kMaxRetentionDays = 3650;

struct RevisionConfig {
    int snapshotIntervalMinutes = kDefaultSnapshotIntervalMinutes;
    int maxRevisionsPerNote = kDefaultMaxRevisionsPerNote;
    int retentionDays = kDefaultRetentionDays;
};

struct NoteRevisionSummary {
    int64_t id = 0;
    int noteId = 0;
    std::string createTime;
    size_t contentBytes = 0;
};

struct NoteRevisionRecord {
    int64_t id = 0;
    int noteId = 0;
    std::string content;
    std::vector<unsigned char> styleData;
    std::string createTime;
};

inline int NormalizeRevisionIntervalMinutes(long value) {
    if (value < kMinSnapshotIntervalMinutes) {
        return kMinSnapshotIntervalMinutes;
    }
    if (value > kMaxSnapshotIntervalMinutes) {
        return kMaxSnapshotIntervalMinutes;
    }
    return static_cast<int>(value);
}

inline int NormalizeRevisionMaxCount(long value) {
    if (value < kMinMaxRevisionsPerNote) {
        return kMinMaxRevisionsPerNote;
    }
    if (value > kMaxMaxRevisionsPerNote) {
        return kMaxMaxRevisionsPerNote;
    }
    return static_cast<int>(value);
}

inline int NormalizeRevisionRetentionDays(long value) {
    if (value < kMinRetentionDays) {
        return kMinRetentionDays;
    }
    if (value > kMaxRetentionDays) {
        return kMaxRetentionDays;
    }
    return static_cast<int>(value);
}

inline RevisionConfig NormalizeConfig(const RevisionConfig& cfg) {
    RevisionConfig out;
    out.snapshotIntervalMinutes = NormalizeRevisionIntervalMinutes(cfg.snapshotIntervalMinutes);
    out.maxRevisionsPerNote = NormalizeRevisionMaxCount(cfg.maxRevisionsPerNote);
    out.retentionDays = NormalizeRevisionRetentionDays(cfg.retentionDays);
    return out;
}

inline std::string CurrentUtcTimestamp() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm utcTm{};
#if defined(_WIN32)
    gmtime_s(&utcTm, &t);
#else
    gmtime_r(&t, &utcTm);
#endif
    char buf[32] = {};
    if (std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &utcTm) == 0) {
        return "1970-01-01 00:00:00";
    }
    return std::string(buf);
}

// Howard Hinnant's civil-to-days algorithm (UTC, timezone-independent).
inline int64_t DaysFromCivil(int64_t y, unsigned m, unsigned d) {
    y -= (m <= 2) ? 1 : 0;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

// Parses a strict fixed-width 19-char UTC timestamp ("YYYY-MM-DD HH:MM:SS", matching
// CurrentUtcTimestamp() and SQLite CURRENT_TIMESTAMP). Unlike std::sscanf, leading
// whitespace and single-digit fields are rejected; any trailing suffix after index 18 is ignored.
inline bool ParseUtcTimestampToEpochSeconds(const std::string& ts, int64_t& outSeconds) {
    if (ts.size() < 19 || ts[4] != '-' || ts[7] != '-' || ts[10] != ' ' ||
        ts[13] != ':' || ts[16] != ':') {
        return false;
    }
    auto parseFixedDigits = [&](size_t pos, size_t len, int& outVal) -> bool {
        int val = 0;
        for (size_t i = 0; i < len; ++i) {
            const char ch = ts[pos + i];
            if (ch < '0' || ch > '9') {
                return false;
            }
            val = val * 10 + (ch - '0');
        }
        outVal = val;
        return true;
    };
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    if (!parseFixedDigits(0, 4, year) || !parseFixedDigits(5, 2, month) ||
        !parseFixedDigits(8, 2, day) || !parseFixedDigits(11, 2, hour) ||
        !parseFixedDigits(14, 2, minute) || !parseFixedDigits(17, 2, second)) {
        return false;
    }
    if (month < 1 || month > 12 || day < 1 || day > 31 ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 60) {
        return false;
    }
    const int64_t days = DaysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
    outSeconds = days * 86400 + static_cast<int64_t>(hour) * 3600 +
                 static_cast<int64_t>(minute) * 60 + static_cast<int64_t>(second);
    return true;
}

inline bool HasThrottleIntervalElapsed(
    const std::string& lastTimestampUtc,
    const std::string& nowTimestampUtc,
    int intervalMinutes) {
    int64_t lastSec = 0;
    int64_t nowSec = 0;
    if (!ParseUtcTimestampToEpochSeconds(lastTimestampUtc, lastSec) ||
        !ParseUtcTimestampToEpochSeconds(nowTimestampUtc, nowSec)) {
        return true;
    }
    const int64_t requiredSeconds = static_cast<int64_t>(NormalizeRevisionIntervalMinutes(intervalMinutes)) * 60;
    return (nowSec - lastSec) >= requiredSeconds;
}

inline std::string ReadColumnText(sqlite3_stmt* stmt, int col) {
    const unsigned char* text = sqlite3_column_text(stmt, col);
    const int bytes = sqlite3_column_bytes(stmt, col);
    if (!text || bytes <= 0) {
        return {};
    }
    return std::string(reinterpret_cast<const char*>(text), static_cast<size_t>(bytes));
}

inline std::vector<unsigned char> ReadColumnBlob(sqlite3_stmt* stmt, int col) {
    const void* blob = sqlite3_column_blob(stmt, col);
    const int bytes = sqlite3_column_bytes(stmt, col);
    if (!blob || bytes <= 0) {
        return {};
    }
    const auto* ptr = static_cast<const unsigned char*>(blob);
    return std::vector<unsigned char>(ptr, ptr + bytes);
}

inline int BindBlobOrNull(sqlite3_stmt* stmt, int index, const std::vector<unsigned char>& data) {
    if (data.empty()) {
        return sqlite3_bind_null(stmt, index);
    }
    return sqlite3_bind_blob(stmt, index, data.data(), static_cast<int>(data.size()), SQLITE_TRANSIENT);
}

inline bool PruneRevisionsInTx(
    sqlite3* db,
    int noteId,
    const RevisionConfig& rawConfig,
    const std::string& nowUtcOverride = {}) {
    if (!db || noteId <= 0) {
        return false;
    }
    const RevisionConfig cfg = NormalizeConfig(rawConfig);
    const std::string nowUtc = nowUtcOverride.empty() ? CurrentUtcTimestamp() : nowUtcOverride;

    // 1. Prune by age (retentionDays)
    {
        sqlite3_stmt* stmt = nullptr;
        const char* sql =
            "DELETE FROM NOTE_REVISIONS "
            "WHERE NOTE_ID = ? "
            "  AND CREATE_TIME < datetime(?, '-' || ? || ' days');";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            return false;
        }
        sqlite3_bind_int(stmt, 1, noteId);
        sqlite3_bind_text(stmt, 2, nowUtc.c_str(), static_cast<int>(nowUtc.size()), SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 3, cfg.retentionDays);
        const int rc = sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE) {
            return false;
        }
    }

    // 2. Prune by count (keep newest maxRevisionsPerNote rows)
    {
        sqlite3_stmt* stmt = nullptr;
        const char* sql =
            "DELETE FROM NOTE_REVISIONS "
            "WHERE NOTE_ID = ? "
            "  AND ID NOT IN ("
            "      SELECT ID FROM NOTE_REVISIONS "
            "      WHERE NOTE_ID = ? "
            "      ORDER BY CREATE_TIME DESC, ID DESC "
            "      LIMIT ?"
            "  );";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            return false;
        }
        sqlite3_bind_int(stmt, 1, noteId);
        sqlite3_bind_int(stmt, 2, noteId);
        sqlite3_bind_int(stmt, 3, cfg.maxRevisionsPerNote);
        const int rc = sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE) {
            return false;
        }
    }

    return true;
}

inline bool InsertRevisionRowInTx(
    sqlite3* db,
    int noteId,
    const std::string& content,
    const std::vector<unsigned char>& styleData,
    const std::string& timestampUtc) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO NOTE_REVISIONS (NOTE_ID, CONTENT, STYLEDATA, CREATE_TIME) "
        "VALUES (?, ?, ?, ?);";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_int(stmt, 1, noteId);
    sqlite3_bind_text(stmt, 2, content.data(), static_cast<int>(content.size()), SQLITE_TRANSIENT);
    BindBlobOrNull(stmt, 3, styleData);
    sqlite3_bind_text(stmt, 4, timestampUtc.c_str(), static_cast<int>(timestampUtc.size()), SQLITE_TRANSIENT);
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

// Captures the pre-update NOTES row into NOTE_REVISIONS inside an active SQLite transaction.
// Returns true if a snapshot was inserted, false if skipped or on error (check *okOut if provided).
inline bool MaybeCaptureRevisionInTx(
    sqlite3* db,
    int noteId,
    const std::string& newContent,
    const std::vector<unsigned char>& newStyleData,
    bool forceRevision,
    const RevisionConfig& rawConfig,
    const std::string& nowUtcOverride = {},
    bool* okOut = nullptr) {
    if (okOut) *okOut = true;
    if (!db || noteId <= 0) {
        if (okOut) *okOut = false;
        return false;
    }

    const RevisionConfig cfg = NormalizeConfig(rawConfig);
    const std::string nowUtc = nowUtcOverride.empty() ? CurrentUtcTimestamp() : nowUtcOverride;

    // 0. Fast covering-index throttle pre-check before reading large NOTES/NOTE_REVISIONS blobs.
    if (!forceRevision) {
        sqlite3_stmt* stmt = nullptr;
        const char* sql =
            "SELECT CREATE_TIME "
            "FROM NOTE_REVISIONS "
            "WHERE NOTE_ID = ? "
            "ORDER BY CREATE_TIME DESC, ID DESC "
            "LIMIT 1;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            if (okOut) *okOut = false;
            return false;
        }
        sqlite3_bind_int(stmt, 1, noteId);
        const int rc = sqlite3_step(stmt);
        if (rc == SQLITE_ROW) {
            const std::string latestCreateTime = ReadColumnText(stmt, 0);
            sqlite3_finalize(stmt);
            if (!HasThrottleIntervalElapsed(latestCreateTime, nowUtc, cfg.snapshotIntervalMinutes)) {
                return false;
            }
        } else if (rc == SQLITE_DONE) {
            sqlite3_finalize(stmt);
        } else {
            sqlite3_finalize(stmt);
            if (okOut) *okOut = false;
            return false;
        }
    }

    // 1. Read existing NOTES row
    std::string prevContent;
    std::vector<unsigned char> prevStyleData;
    bool noteExists = false;
    {
        sqlite3_stmt* stmt = nullptr;
        const char* sql = "SELECT CONTENT, STYLEDATA FROM NOTES WHERE ID = ?;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            if (okOut) *okOut = false;
            return false;
        }
        sqlite3_bind_int(stmt, 1, noteId);
        const int rc = sqlite3_step(stmt);
        if (rc == SQLITE_ROW) {
            noteExists = true;
            prevContent = ReadColumnText(stmt, 0);
            prevStyleData = ReadColumnBlob(stmt, 1);
        } else if (rc != SQLITE_DONE) {
            sqlite3_finalize(stmt);
            if (okOut) *okOut = false;
            return false;
        }
        sqlite3_finalize(stmt);
    }

    if (!noteExists) {
        return false;
    }

    // Skip if text and style are identical to what is already stored in NOTES.
    if (prevContent == newContent && prevStyleData == newStyleData) {
        return false;
    }

    // 2. Check latest revision for duplicate suppression and throttling.
    bool hasLatest = false;
    std::string latestContent;
    std::vector<unsigned char> latestStyleData;
    std::string latestCreateTime;
    {
        sqlite3_stmt* stmt = nullptr;
        const char* sql =
            "SELECT CONTENT, STYLEDATA, CREATE_TIME "
            "FROM NOTE_REVISIONS "
            "WHERE NOTE_ID = ? "
            "ORDER BY CREATE_TIME DESC, ID DESC "
            "LIMIT 1;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            if (okOut) *okOut = false;
            return false;
        }
        sqlite3_bind_int(stmt, 1, noteId);
        const int rc = sqlite3_step(stmt);
        if (rc == SQLITE_ROW) {
            hasLatest = true;
            latestContent = ReadColumnText(stmt, 0);
            latestStyleData = ReadColumnBlob(stmt, 1);
            latestCreateTime = ReadColumnText(stmt, 2);
        } else if (rc != SQLITE_DONE) {
            sqlite3_finalize(stmt);
            if (okOut) *okOut = false;
            return false;
        }
        sqlite3_finalize(stmt);
    }

    if (hasLatest) {
        if (latestContent == prevContent && latestStyleData == prevStyleData) {
            return false;
        }
        if (!forceRevision &&
            !HasThrottleIntervalElapsed(latestCreateTime, nowUtc, cfg.snapshotIntervalMinutes)) {
            return false;
        }
    }

    // 3. Insert snapshot and prune old revisions within the same transaction.
    if (!InsertRevisionRowInTx(db, noteId, prevContent, prevStyleData, nowUtc)) {
        if (okOut) *okOut = false;
        return false;
    }
    if (!PruneRevisionsInTx(db, noteId, cfg, nowUtc)) {
        if (okOut) *okOut = false;
        return false;
    }
    return true;
}

inline std::vector<NoteRevisionSummary> ListRevisions(sqlite3* db, int noteId) {
    std::vector<NoteRevisionSummary> results;
    if (!db || noteId <= 0) {
        return results;
    }
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT ID, NOTE_ID, CREATE_TIME, COALESCE(LENGTH(CAST(CONTENT AS BLOB)), 0) "
        "FROM NOTE_REVISIONS "
        "WHERE NOTE_ID = ? "
        "ORDER BY CREATE_TIME DESC, ID DESC;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return results;
    }
    sqlite3_bind_int(stmt, 1, noteId);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        NoteRevisionSummary item;
        item.id = sqlite3_column_int64(stmt, 0);
        item.noteId = sqlite3_column_int(stmt, 1);
        item.createTime = ReadColumnText(stmt, 2);
        const sqlite3_int64 byteLen = sqlite3_column_int64(stmt, 3);
        item.contentBytes = byteLen > 0 ? static_cast<size_t>(byteLen) : 0;
        results.push_back(std::move(item));
    }
    sqlite3_finalize(stmt);
    return results;
}

inline bool GetRevisionById(sqlite3* db, int64_t revisionId, NoteRevisionRecord& outRecord) {
    if (!db || revisionId <= 0) {
        return false;
    }
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT ID, NOTE_ID, CONTENT, STYLEDATA, CREATE_TIME "
        "FROM NOTE_REVISIONS "
        "WHERE ID = ?;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_int64(stmt, 1, revisionId);
    bool found = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        outRecord.id = sqlite3_column_int64(stmt, 0);
        outRecord.noteId = sqlite3_column_int(stmt, 1);
        outRecord.content = ReadColumnText(stmt, 2);
        outRecord.styleData = ReadColumnBlob(stmt, 3);
        outRecord.createTime = ReadColumnText(stmt, 4);
        found = true;
    }
    sqlite3_finalize(stmt);
    return found;
}

// Saves a pre-restore safety snapshot of currentContent/currentStyleData,
// updates NOTES with the selected revision (triggering TRIGGER_NOTES_AU for FTS5 sync),
// syncs NOTE_LINKS when present, prunes according to retention limits, and commits atomically.
inline bool RestoreRevision(
    sqlite3* db,
    int noteId,
    int64_t revisionId,
    const std::string& currentContent,
    const std::vector<unsigned char>& currentStyleData,
    const RevisionConfig& rawConfig,
    NoteRevisionRecord& outRestored,
    const std::string& nowUtcOverride = {}) {
    if (!db || noteId <= 0 || revisionId <= 0) {
        return false;
    }

    const RevisionConfig cfg = NormalizeConfig(rawConfig);
    const std::string nowUtc = nowUtcOverride.empty() ? CurrentUtcTimestamp() : nowUtcOverride;

    if (sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        return false;
    }

    auto rollbackAndFail = [db]() {
        sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
        return false;
    };

    // 1. Load target revision and verify it belongs to noteId.
    NoteRevisionRecord target;
    {
        sqlite3_stmt* stmt = nullptr;
        const char* sql =
            "SELECT ID, NOTE_ID, CONTENT, STYLEDATA, CREATE_TIME "
            "FROM NOTE_REVISIONS "
            "WHERE ID = ? AND NOTE_ID = ?;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            return rollbackAndFail();
        }
        sqlite3_bind_int64(stmt, 1, revisionId);
        sqlite3_bind_int(stmt, 2, noteId);
        const int rc = sqlite3_step(stmt);
        if (rc != SQLITE_ROW) {
            sqlite3_finalize(stmt);
            return rollbackAndFail();
        }
        target.id = sqlite3_column_int64(stmt, 0);
        target.noteId = sqlite3_column_int(stmt, 1);
        target.content = ReadColumnText(stmt, 2);
        target.styleData = ReadColumnBlob(stmt, 3);
        target.createTime = ReadColumnText(stmt, 4);
        sqlite3_finalize(stmt);
    }

    // 2. Save a pre-restore safety snapshot of the current note state.
    if (!InsertRevisionRowInTx(db, noteId, currentContent, currentStyleData, nowUtc)) {
        return rollbackAndFail();
    }

    // 3. Apply the selected revision via normal UPDATE so TRIGGER_NOTES_AU updates NOTES_FTS.
    {
        sqlite3_stmt* stmt = nullptr;
        const char* sql =
            "UPDATE NOTES "
            "SET CONTENT = ?, STYLEDATA = ?, MODIFY_TIME = CURRENT_TIMESTAMP, ACCESS_TIME = CURRENT_TIMESTAMP "
            "WHERE ID = ?;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            return rollbackAndFail();
        }
        sqlite3_bind_text(stmt, 1, target.content.data(), static_cast<int>(target.content.size()), SQLITE_TRANSIENT);
        BindBlobOrNull(stmt, 2, target.styleData);
        sqlite3_bind_int(stmt, 3, noteId);
        const int rc = sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE || sqlite3_changes(db) <= 0) {
            return rollbackAndFail();
        }
    }

    // 4. Sync outgoing NOTE_LINKS inside the same transaction when the table exists.
    if (NoteLinkDb::TableExists(db, "NOTE_LINKS")) {
        const int sourcePathId = NoteLinkDb::LookupPathIdForNoteId(db, noteId);
        if (sourcePathId > 0) {
            if (!NoteLinkDb::SyncOutgoingLinksInTxn(db, sourcePathId, target.content)) {
                return rollbackAndFail();
            }
        }
    }

    // 5. Prune according to retention policy.
    if (!PruneRevisionsInTx(db, noteId, cfg, nowUtc)) {
        return rollbackAndFail();
    }

    if (sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        return rollbackAndFail();
    }

    outRestored = std::move(target);
    return true;
}

} // namespace NoteRevision
