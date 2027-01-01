#pragma once

#include <sqlite3.h>

#include <cstddef>
#include <cstdint>
#include <cwctype>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

inline std::wstring SanitizeExportFileName(std::wstring_view originalName) {
    // 1. 清理文件名中的控制字符与 Windows 非法字符：\ / : * ? " < > |
    std::wstring cleanedName;
    cleanedName.reserve(originalName.size());
    for (wchar_t ch : originalName) {
        const auto code = static_cast<unsigned int>(ch);
        if (code < 0x20U || code == 0x7FU) {
            continue;
        }
        if (ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' ||
            ch == L'?' || ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|') {
            cleanedName.push_back(L'_');
        } else {
            cleanedName.push_back(ch);
        }
    }

    // 清理文件名首部空白
    size_t lead = 0;
    while (lead < cleanedName.size() && std::iswspace(static_cast<wint_t>(cleanedName[lead])) != 0) {
        ++lead;
    }
    if (lead > 0) {
        cleanedName.erase(0, lead);
    }

    // 清理文件名尾部空白及末尾的点
    while (!cleanedName.empty()) {
        const wchar_t last = cleanedName.back();
        if (last == L' ' || last == L'\t' || last == L'.') {
            cleanedName.pop_back();
        } else {
            break;
        }
    }

    // 如果清理后文件名为空，给一个默认名
    if (cleanedName.empty()) {
        cleanedName = L"未命名";
    }

    // 规避 Windows 保留设备名（CON/PRN/AUX/NUL/COM1-9/LPT1-9，含带扩展前缀如 CON.txt）
    std::wstring_view baseStem = cleanedName;
    const size_t dotPos = baseStem.find(L'.');
    if (dotPos != std::wstring_view::npos) {
        baseStem = baseStem.substr(0, dotPos);
    }
    std::wstring upperStem;
    upperStem.reserve(baseStem.size());
    for (wchar_t ch : baseStem) {
        if (ch >= L'a' && ch <= L'z') {
            upperStem.push_back(static_cast<wchar_t>(ch - (L'a' - L'A')));
        } else {
            upperStem.push_back(ch);
        }
    }
    if (upperStem == L"CON" || upperStem == L"PRN" || upperStem == L"AUX" || upperStem == L"NUL" ||
        (upperStem.size() == 4 &&
         (upperStem.starts_with(L"COM") || upperStem.starts_with(L"LPT")) &&
         upperStem[3] >= L'1' && upperStem[3] <= L'9')) {
        cleanedName.push_back(L'_');
    }

    return cleanedName;
}

inline std::wstring FoldExportNameKey(std::wstring_view entryName) {
    std::wstring folded;
    folded.reserve(entryName.size());
    for (wchar_t ch : entryName) {
        if (ch >= L'A' && ch <= L'Z') {
            folded.push_back(static_cast<wchar_t>(ch + (L'a' - L'A')));
        } else {
            folded.push_back(static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch))));
        }
    }
    return folded;
}

template <typename ExistsOnDiskFn>
inline std::wstring MakeUniqueExportName(
    std::wstring_view originalName,
    bool isFolder,
    std::unordered_set<std::wstring>& usedNames,
    ExistsOnDiskFn&& existsOnDisk,
    std::wstring_view extension = L"txt")
{
    std::wstring_view normalizedExt = extension;
    while (!normalizedExt.empty() && normalizedExt.front() == L'.') {
        normalizedExt.remove_prefix(1);
    }

    const std::wstring cleanedName = SanitizeExportFileName(originalName);
    std::wstring finalName = cleanedName;
    int counter = 1;

    while (true) {
        std::wstring entryName = finalName;
        if (!isFolder && !normalizedExt.empty()) {
            entryName.push_back(L'.');
            entryName.append(normalizedExt);
        }
        std::wstring key = FoldExportNameKey(entryName);

        if (usedNames.find(key) == usedNames.end()) {
            if (!existsOnDisk(finalName, isFolder)) {
                usedNames.insert(std::move(key));
                return finalName;
            }
            // 记录磁盘上已存在的冲突条目，避免后续兄弟节点重复探测磁盘
            usedNames.insert(std::move(key));
        }

        finalName = cleanedName;
        finalName.push_back(L'(');
        finalName += std::to_wstring(counter++);
        finalName.push_back(L')');
    }
}

class NoteExportSession {
public:
    enum class QueryMode {
        ContentOnly,
        FullNote,
    };

    enum class InitStatus {
        Ok,
        InvalidDb,
        BeginTransactionFailed,
        PrepareFailed,
    };

    enum class FetchStatus {
        Ok,
        SkippedInvalidNoteId,
        BindFailed,
        QueryFailed,
    };

    class NoteRowView {
    public:
        NoteRowView(
            sqlite3_stmt* stmt,
            FetchStatus status,
            const char* data,
            size_t size,
            const uint8_t* styleData = nullptr,
            size_t styleSize = 0,
            std::string_view url = {},
            std::string_view createTime = {},
            std::string_view modifyTime = {}) noexcept
            : m_stmt(stmt),
              m_status(status),
              m_data(data),
              m_size(size),
              m_styleData(styleData),
              m_styleSize(styleSize),
              m_url(url),
              m_createTime(createTime),
              m_modifyTime(modifyTime) {}

        ~NoteRowView() {
            Reset();
        }

        NoteRowView(const NoteRowView&) = delete;
        NoteRowView& operator=(const NoteRowView&) = delete;

        NoteRowView(NoteRowView&& other) noexcept
            : m_stmt(other.m_stmt),
              m_status(other.m_status),
              m_data(other.m_data),
              m_size(other.m_size),
              m_styleData(other.m_styleData),
              m_styleSize(other.m_styleSize),
              m_url(other.m_url),
              m_createTime(other.m_createTime),
              m_modifyTime(other.m_modifyTime) {
            other.ClearFields();
        }

        NoteRowView& operator=(NoteRowView&& other) noexcept {
            if (this != &other) {
                Reset();
                m_stmt = other.m_stmt;
                m_status = other.m_status;
                m_data = other.m_data;
                m_size = other.m_size;
                m_styleData = other.m_styleData;
                m_styleSize = other.m_styleSize;
                m_url = other.m_url;
                m_createTime = other.m_createTime;
                m_modifyTime = other.m_modifyTime;
                other.ClearFields();
            }
            return *this;
        }

        FetchStatus Status() const noexcept { return m_status; }
        const char* Data() const noexcept { return m_data; }
        size_t Size() const noexcept { return m_size; }
        std::string_view Content() const noexcept {
            return (m_data != nullptr && m_size > 0) ? std::string_view(m_data, m_size) : std::string_view();
        }
        const uint8_t* StyleBlobData() const noexcept { return m_styleData; }
        size_t StyleBlobSize() const noexcept { return m_styleSize; }
        std::string_view Url() const noexcept { return m_url; }
        std::string_view CreateTime() const noexcept { return m_createTime; }
        std::string_view ModifyTime() const noexcept { return m_modifyTime; }

    private:
        void ClearFields() noexcept {
            m_stmt = nullptr;
            m_data = nullptr;
            m_size = 0;
            m_styleData = nullptr;
            m_styleSize = 0;
            m_url = {};
            m_createTime = {};
            m_modifyTime = {};
        }

        void Reset() noexcept {
            if (m_stmt != nullptr) {
                sqlite3_reset(m_stmt);
            }
            ClearFields();
        }

        sqlite3_stmt* m_stmt = nullptr;
        FetchStatus m_status = FetchStatus::QueryFailed;
        const char* m_data = nullptr;
        size_t m_size = 0;
        const uint8_t* m_styleData = nullptr;
        size_t m_styleSize = 0;
        std::string_view m_url;
        std::string_view m_createTime;
        std::string_view m_modifyTime;
    };

    using ContentRowView = NoteRowView;

    NoteExportSession() = default;
    ~NoteExportSession() {
        Close();
    }

    NoteExportSession(const NoteExportSession&) = delete;
    NoteExportSession& operator=(const NoteExportSession&) = delete;

    InitStatus Begin(sqlite3* db, std::string* outError = nullptr) {
        return Begin(db, QueryMode::ContentOnly, false, outError);
    }

    InitStatus Begin(sqlite3* db, QueryMode mode, bool prepareTags = false, std::string* outError = nullptr) {
        Close();
        if (db == nullptr) {
            if (outError) {
                *outError = "Database handle is null";
            }
            return InitStatus::InvalidDb;
        }

        m_db = db;
        m_mode = mode;
        if (sqlite3_get_autocommit(m_db) != 0) {
            char* errMsg = nullptr;
            const int rc = sqlite3_exec(m_db, "BEGIN DEFERRED;", nullptr, nullptr, &errMsg);
            if (rc != SQLITE_OK) {
                if (outError) {
                    *outError = errMsg ? errMsg : sqlite3_errmsg(m_db);
                }
                if (errMsg) {
                    sqlite3_free(errMsg);
                }
                m_db = nullptr;
                return InitStatus::BeginTransactionFailed;
            }
            m_ownsTransaction = true;
        }

        static constexpr const char* kSelectContentSql =
            "SELECT CONTENT FROM NOTES WHERE ID = ?;";
        static constexpr const char* kSelectFullNoteSql =
            "SELECT CONTENT, STYLEDATA, URL, CREATE_TIME, MODIFY_TIME FROM NOTES WHERE ID = ?;";
        const char* noteSql = (mode == QueryMode::FullNote) ? kSelectFullNoteSql : kSelectContentSql;
        const int prepareRc = sqlite3_prepare_v3(m_db, noteSql, -1, SQLITE_PREPARE_PERSISTENT, &m_stmt, nullptr);
        if (prepareRc != SQLITE_OK) {
            if (outError) {
                *outError = sqlite3_errmsg(m_db);
            }
            Close();
            return InitStatus::PrepareFailed;
        }

        if (prepareTags) {
            static constexpr const char* kSelectTagsSql =
                "SELECT T.TAG_NAME "
                "FROM PATHS_TAGS PT "
                "JOIN TAGS T ON PT.TAG_ID = T.ID "
                "WHERE PT.PATH_ID = ? "
                "ORDER BY PT.TAG_ID;";
            const int tagsRc = sqlite3_prepare_v3(m_db, kSelectTagsSql, -1, SQLITE_PREPARE_PERSISTENT, &m_tagsStmt, nullptr);
            if (tagsRc != SQLITE_OK) {
                if (outError) {
                    *outError = sqlite3_errmsg(m_db);
                }
                Close();
                return InitStatus::PrepareFailed;
            }
        }

        return InitStatus::Ok;
    }

    NoteRowView FetchNote(int noteID, std::string* outError = nullptr) {
        if (noteID == -1) {
            return NoteRowView(nullptr, FetchStatus::SkippedInvalidNoteId, nullptr, 0);
        }
        if (m_db == nullptr || m_stmt == nullptr) {
            if (outError) {
                *outError = "Export session is not initialized";
            }
            return NoteRowView(nullptr, FetchStatus::QueryFailed, nullptr, 0);
        }

        sqlite3_reset(m_stmt);
        sqlite3_clear_bindings(m_stmt);

        if (sqlite3_bind_int(m_stmt, 1, noteID) != SQLITE_OK) {
            if (outError) {
                *outError = sqlite3_errmsg(m_db);
            }
            sqlite3_reset(m_stmt);
            return NoteRowView(nullptr, FetchStatus::BindFailed, nullptr, 0);
        }

        const int stepRc = sqlite3_step(m_stmt);
        if (stepRc == SQLITE_ROW) {
            auto readTextCol = [this](int col) -> std::string_view {
                const unsigned char* text = sqlite3_column_text(m_stmt, col);
                const int byteLen = text ? sqlite3_column_bytes(m_stmt, col) : 0;
                if (text != nullptr && byteLen > 0) {
                    return std::string_view(reinterpret_cast<const char*>(text), static_cast<size_t>(byteLen));
                }
                return {};
            };

            const std::string_view content = readTextCol(0);
            const uint8_t* styleData = nullptr;
            size_t styleSize = 0;
            std::string_view url;
            std::string_view createTime;
            std::string_view modifyTime;

            if (m_mode == QueryMode::FullNote) {
                const void* rawBlob = sqlite3_column_blob(m_stmt, 1);
                const int blobBytes = rawBlob ? sqlite3_column_bytes(m_stmt, 1) : 0;
                if (rawBlob != nullptr && blobBytes > 0) {
                    styleData = static_cast<const uint8_t*>(rawBlob);
                    styleSize = static_cast<size_t>(blobBytes);
                }
                url = readTextCol(2);
                createTime = readTextCol(3);
                modifyTime = readTextCol(4);
            }

            return NoteRowView(
                m_stmt,
                FetchStatus::Ok,
                content.empty() ? nullptr : content.data(),
                content.size(),
                styleData,
                styleSize,
                url,
                createTime,
                modifyTime);
        }

        if (outError) {
            *outError = sqlite3_errmsg(m_db);
        }
        sqlite3_reset(m_stmt);
        return NoteRowView(nullptr, FetchStatus::QueryFailed, nullptr, 0);
    }

    ContentRowView FetchNoteContent(int noteID, std::string* outError = nullptr) {
        return FetchNote(noteID, outError);
    }

    std::vector<std::string> FetchNoteTags(int pathID, std::string* outError = nullptr) {
        std::vector<std::string> tags;
        if (pathID < 1 || m_db == nullptr || m_tagsStmt == nullptr) {
            return tags;
        }

        sqlite3_reset(m_tagsStmt);
        sqlite3_clear_bindings(m_tagsStmt);

        if (sqlite3_bind_int(m_tagsStmt, 1, pathID) != SQLITE_OK) {
            if (outError) {
                *outError = sqlite3_errmsg(m_db);
            }
            sqlite3_reset(m_tagsStmt);
            return tags;
        }

        int stepRc = SQLITE_OK;
        while ((stepRc = sqlite3_step(m_tagsStmt)) == SQLITE_ROW) {
            const unsigned char* rawTag = sqlite3_column_text(m_tagsStmt, 0);
            const int byteLen = rawTag ? sqlite3_column_bytes(m_tagsStmt, 0) : 0;
            if (rawTag != nullptr && byteLen > 0) {
                tags.emplace_back(reinterpret_cast<const char*>(rawTag), static_cast<size_t>(byteLen));
            }
        }
        if (stepRc != SQLITE_DONE && outError) {
            *outError = sqlite3_errmsg(m_db);
        }
        sqlite3_reset(m_tagsStmt);
        return tags;
    }

    void Close() noexcept {
        if (m_tagsStmt != nullptr) {
            sqlite3_finalize(m_tagsStmt);
            m_tagsStmt = nullptr;
        }
        if (m_stmt != nullptr) {
            sqlite3_finalize(m_stmt);
            m_stmt = nullptr;
        }
        if (m_ownsTransaction && m_db != nullptr) {
            if (sqlite3_exec(m_db, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
                sqlite3_exec(m_db, "ROLLBACK;", nullptr, nullptr, nullptr);
            }
            m_ownsTransaction = false;
        }
        m_db = nullptr;
        m_mode = QueryMode::ContentOnly;
    }

private:
    sqlite3* m_db = nullptr;
    sqlite3_stmt* m_stmt = nullptr;
    sqlite3_stmt* m_tagsStmt = nullptr;
    QueryMode m_mode = QueryMode::ContentOnly;
    bool m_ownsTransaction = false;
};
