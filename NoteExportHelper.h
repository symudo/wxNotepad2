#pragma once

#include <sqlite3.h>

#include <cstddef>
#include <cwctype>
#include <string>
#include <string_view>
#include <unordered_set>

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
    ExistsOnDiskFn&& existsOnDisk)
{
    const std::wstring cleanedName = SanitizeExportFileName(originalName);
    std::wstring finalName = cleanedName;
    int counter = 1;

    while (true) {
        std::wstring entryName = finalName;
        if (!isFolder) {
            entryName += L".txt";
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

    class ContentRowView {
    public:
        ContentRowView(sqlite3_stmt* stmt, FetchStatus status, const char* data, size_t size) noexcept
            : m_stmt(stmt), m_status(status), m_data(data), m_size(size) {}

        ~ContentRowView() {
            Reset();
        }

        ContentRowView(const ContentRowView&) = delete;
        ContentRowView& operator=(const ContentRowView&) = delete;

        ContentRowView(ContentRowView&& other) noexcept
            : m_stmt(other.m_stmt),
              m_status(other.m_status),
              m_data(other.m_data),
              m_size(other.m_size) {
            other.m_stmt = nullptr;
            other.m_data = nullptr;
            other.m_size = 0;
        }

        ContentRowView& operator=(ContentRowView&& other) noexcept {
            if (this != &other) {
                Reset();
                m_stmt = other.m_stmt;
                m_status = other.m_status;
                m_data = other.m_data;
                m_size = other.m_size;
                other.m_stmt = nullptr;
                other.m_data = nullptr;
                other.m_size = 0;
            }
            return *this;
        }

        FetchStatus Status() const noexcept { return m_status; }
        const char* Data() const noexcept { return m_data; }
        size_t Size() const noexcept { return m_size; }

    private:
        void Reset() noexcept {
            if (m_stmt != nullptr) {
                sqlite3_reset(m_stmt);
                m_stmt = nullptr;
            }
            m_data = nullptr;
            m_size = 0;
        }

        sqlite3_stmt* m_stmt = nullptr;
        FetchStatus m_status = FetchStatus::QueryFailed;
        const char* m_data = nullptr;
        size_t m_size = 0;
    };

    NoteExportSession() = default;
    ~NoteExportSession() {
        Close();
    }

    NoteExportSession(const NoteExportSession&) = delete;
    NoteExportSession& operator=(const NoteExportSession&) = delete;

    InitStatus Begin(sqlite3* db, std::string* outError = nullptr) {
        Close();
        if (db == nullptr) {
            if (outError) {
                *outError = "Database handle is null";
            }
            return InitStatus::InvalidDb;
        }

        m_db = db;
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
        const int prepareRc = sqlite3_prepare_v2(m_db, kSelectContentSql, -1, &m_stmt, nullptr);
        if (prepareRc != SQLITE_OK) {
            if (outError) {
                *outError = sqlite3_errmsg(m_db);
            }
            Close();
            return InitStatus::PrepareFailed;
        }

        return InitStatus::Ok;
    }

    ContentRowView FetchNoteContent(int noteID, std::string* outError = nullptr) {
        if (noteID == -1) {
            return ContentRowView(nullptr, FetchStatus::SkippedInvalidNoteId, nullptr, 0);
        }
        if (m_db == nullptr || m_stmt == nullptr) {
            if (outError) {
                *outError = "Export session is not initialized";
            }
            return ContentRowView(nullptr, FetchStatus::QueryFailed, nullptr, 0);
        }

        sqlite3_reset(m_stmt);
        sqlite3_clear_bindings(m_stmt);

        if (sqlite3_bind_int(m_stmt, 1, noteID) != SQLITE_OK) {
            if (outError) {
                *outError = sqlite3_errmsg(m_db);
            }
            sqlite3_reset(m_stmt);
            return ContentRowView(nullptr, FetchStatus::BindFailed, nullptr, 0);
        }

        const int stepRc = sqlite3_step(m_stmt);
        if (stepRc == SQLITE_ROW) {
            const unsigned char* columnText = sqlite3_column_text(m_stmt, 0);
            const int byteLen = columnText ? sqlite3_column_bytes(m_stmt, 0) : 0;
            const char* utf8Data = reinterpret_cast<const char*>(columnText);
            const size_t utf8Size = (columnText != nullptr && byteLen > 0) ? static_cast<size_t>(byteLen) : 0;
            return ContentRowView(m_stmt, FetchStatus::Ok, utf8Data, utf8Size);
        }

        if (outError) {
            *outError = sqlite3_errmsg(m_db);
        }
        sqlite3_reset(m_stmt);
        return ContentRowView(nullptr, FetchStatus::QueryFailed, nullptr, 0);
    }

    void Close() noexcept {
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
    }

private:
    sqlite3* m_db = nullptr;
    sqlite3_stmt* m_stmt = nullptr;
    bool m_ownsTransaction = false;
};
