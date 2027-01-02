#pragma once

#include <sqlite3.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace NoteReadHelper {

constexpr int32_t kStyleBlobV2Magic = -2;
constexpr int kDefaultAccessTimeDebounceMs = 1000;
// UTF-8 bytes for "无标签" (charset-independent fallback).
inline constexpr const char* kNoTagsFallbackUtf8 = "\xE6\x97\xA0\xE6\xA0\x87\xE7\xAD\xBE";

struct NoteRecord {
    std::string contentUtf8;
    std::string createTimeUtc;
    std::string urlUtf8;
    std::string tagsUtf8 = kNoTagsFallbackUtf8;
    std::vector<uint32_t> styleData;
};

inline uint32_t CompressStyleInfoV2(int style, int pos) {
    int mappedStyle = (style == 0) ? 0 : (style - 39);
    uint32_t highStyle = (static_cast<uint32_t>(mappedStyle) & 0x0Fu) << 28;
    uint32_t lowPos = static_cast<uint32_t>(pos < 0 ? 0 : pos) & 0x0FFFFFFFu;
    return highStyle | lowPos;
}

inline std::pair<int, int> DecompressStyleInfoV1(uint16_t compressed) {
    int pos = compressed & 0x0FFF;
    int mappedStyle = compressed >> 12;
    int actualStyle = (mappedStyle == 0) ? 0 : (mappedStyle + 39);
    return { actualStyle, pos };
}

inline void DecodeStyleBlob(const void* blobData, int totalBytes, std::vector<uint32_t>& styleData) {
    styleData.clear();
    if (!blobData || totalBytes < static_cast<int>(sizeof(int32_t))) {
        return;
    }

    const unsigned char* bytes = static_cast<const unsigned char*>(blobData);
    int32_t header = 0;
    std::memcpy(&header, bytes, sizeof(int32_t));

    if (header == kStyleBlobV2Magic && totalBytes >= static_cast<int>(sizeof(int32_t) * 2)) {
        int32_t elementCount = 0;
        std::memcpy(&elementCount, bytes + sizeof(int32_t), sizeof(int32_t));
        size_t payloadBytes = static_cast<size_t>(totalBytes) - sizeof(int32_t) * 2;
        if (elementCount > 0 && static_cast<size_t>(elementCount) * sizeof(uint32_t) <= payloadBytes) {
            styleData.resize(static_cast<size_t>(elementCount));
            std::memcpy(styleData.data(), bytes + sizeof(int32_t) * 2,
                        static_cast<size_t>(elementCount) * sizeof(uint32_t));
        }
    } else if (header > 0) {
        // 向后兼容旧版 16-bit V1 STYLEDATA 格式
        int32_t elementCount = header;
        size_t payloadBytes = static_cast<size_t>(totalBytes) - sizeof(int32_t);
        if (static_cast<size_t>(elementCount) * sizeof(uint16_t) <= payloadBytes) {
            std::vector<uint16_t> legacyData(static_cast<size_t>(elementCount));
            std::memcpy(legacyData.data(), bytes + sizeof(int32_t),
                        static_cast<size_t>(elementCount) * sizeof(uint16_t));
            styleData.reserve(static_cast<size_t>(elementCount));
            for (uint16_t entry : legacyData) {
                auto [st, pos] = DecompressStyleInfoV1(entry);
                styleData.push_back(CompressStyleInfoV2(st, pos));
            }
        }
    }
}

// Fetches CONTENT, STYLEDATA, CREATE_TIME, URL, and concatenated tag names in one SQLite SELECT.
inline bool LoadNoteRecord(sqlite3* db, int pathID, int noteID, NoteRecord& outRecord, std::string* outError = nullptr) {
    outRecord.contentUtf8.clear();
    outRecord.createTimeUtc.clear();
    outRecord.urlUtf8.clear();
    outRecord.tagsUtf8 = kNoTagsFallbackUtf8;
    outRecord.styleData.clear();

    if (!db || noteID <= 0) {
        return false;
    }

    static constexpr const char* kSql =
        "SELECT n.CONTENT, "
        "       n.STYLEDATA, "
        "       n.CREATE_TIME, "
        "       n.URL, "
        "       (SELECT GROUP_CONCAT(t.TAG_NAME, ', ') "
        "          FROM PATHS_TAGS pt "
        "          JOIN TAGS t ON pt.TAG_ID = t.ID "
        "         WHERE pt.PATH_ID = ?) AS TAGS "
        "FROM NOTES n "
        "WHERE n.ID = ?;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, kSql, -1, &stmt, nullptr) != SQLITE_OK) {
        if (outError) {
            *outError = sqlite3_errmsg(db);
        }
        return false;
    }

    if (sqlite3_bind_int(stmt, 1, pathID) != SQLITE_OK ||
        sqlite3_bind_int(stmt, 2, noteID) != SQLITE_OK) {
        if (outError) {
            *outError = sqlite3_errmsg(db);
        }
        sqlite3_finalize(stmt);
        return false;
    }

    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        if (const unsigned char* contentCol = sqlite3_column_text(stmt, 0)) {
            int contentBytes = sqlite3_column_bytes(stmt, 0);
            if (contentBytes > 0) {
                outRecord.contentUtf8.assign(reinterpret_cast<const char*>(contentCol),
                                             static_cast<size_t>(contentBytes));
            }
        }

        const void* blobData = sqlite3_column_blob(stmt, 1);
        int blobBytes = sqlite3_column_bytes(stmt, 1);
        DecodeStyleBlob(blobData, blobBytes, outRecord.styleData);

        if (const unsigned char* createTimeCol = sqlite3_column_text(stmt, 2)) {
            outRecord.createTimeUtc.assign(reinterpret_cast<const char*>(createTimeCol));
        }

        if (const unsigned char* urlCol = sqlite3_column_text(stmt, 3)) {
            outRecord.urlUtf8.assign(reinterpret_cast<const char*>(urlCol));
        }

        const unsigned char* tagsCol = sqlite3_column_text(stmt, 4);
        if (tagsCol && tagsCol[0] != '\0') {
            outRecord.tagsUtf8.assign(reinterpret_cast<const char*>(tagsCol));
        } else {
            outRecord.tagsUtf8 = kNoTagsFallbackUtf8;
        }

        sqlite3_finalize(stmt);
        return true;
    }

    if (outError) {
        *outError = sqlite3_errmsg(db);
    }
    sqlite3_finalize(stmt);
    return false;
}

// Fetches only NOTES.CONTENT using sqlite3_column_bytes (preserving embedded NULs) without touching STYLEDATA.
inline bool LoadNoteContentOnly(sqlite3* db, int noteID, std::string& outContentUtf8, std::string* outError = nullptr) {
    outContentUtf8.clear();
    if (!db || noteID <= 0) {
        return false;
    }

    static constexpr const char* kSql = "SELECT CONTENT FROM NOTES WHERE ID = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, kSql, -1, &stmt, nullptr) != SQLITE_OK) {
        if (outError) {
            *outError = sqlite3_errmsg(db);
        }
        return false;
    }

    if (sqlite3_bind_int(stmt, 1, noteID) != SQLITE_OK) {
        if (outError) {
            *outError = sqlite3_errmsg(db);
        }
        sqlite3_finalize(stmt);
        return false;
    }

    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        if (const unsigned char* contentCol = sqlite3_column_text(stmt, 0)) {
            int contentBytes = sqlite3_column_bytes(stmt, 0);
            if (contentBytes > 0) {
                outContentUtf8.assign(reinterpret_cast<const char*>(contentCol),
                                      static_cast<size_t>(contentBytes));
            }
        }
        sqlite3_finalize(stmt);
        return true;
    }

    if (outError) {
        *outError = sqlite3_errmsg(db);
    }
    sqlite3_finalize(stmt);
    return false;
}

inline bool TouchNoteAccessTime(sqlite3* db, int noteID) {
    if (!db || noteID <= 0) {
        return false;
    }
    sqlite3_stmt* stmt = nullptr;
    static constexpr const char* kSql = "UPDATE NOTES SET ACCESS_TIME = CURRENT_TIMESTAMP WHERE ID = ?;";
    if (sqlite3_prepare_v2(db, kSql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    bool ok = (sqlite3_bind_int(stmt, 1, noteID) == SQLITE_OK) && (sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
    return ok;
}

// Coalesces rapid note-selection ACCESS_TIME updates so only the latest selected note ID is pending.
class AccessTimeDebouncer {
public:
    void Schedule(int noteID) {
        if (noteID <= 0) {
            return;
        }
        m_pendingNoteID = noteID;
    }

    bool ClearIfMatches(int noteID) {
        if (noteID > 0 && m_pendingNoteID == noteID) {
            m_pendingNoteID = -1;
            return true;
        }
        return false;
    }

    bool Flush(sqlite3* db) {
        int pendingID = m_pendingNoteID;
        m_pendingNoteID = -1;
        if (pendingID <= 0) {
            return false;
        }
        return TouchNoteAccessTime(db, pendingID);
    }

    bool HasPending() const { return m_pendingNoteID > 0; }
    int GetPendingNoteID() const { return m_pendingNoteID; }
    void Reset() { m_pendingNoteID = -1; }

private:
    int m_pendingNoteID = -1;
};

} // namespace NoteReadHelper
