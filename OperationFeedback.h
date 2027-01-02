#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace OperationFeedback {

struct ExportSummary {
    size_t exportedNotes = 0;
    size_t createdFolders = 0;
    size_t failedItems = 0;
    std::wstring firstFailureTarget;
    std::wstring firstFailureReason;

    void RecordExportedNote() noexcept {
        ++exportedNotes;
    }

    void RecordCreatedFolder() noexcept {
        ++createdFolders;
    }

    void RecordFailure(std::wstring_view target, std::wstring_view reason) {
        ++failedItems;
        if (firstFailureTarget.empty() && firstFailureReason.empty()) {
            firstFailureTarget.assign(target);
            firstFailureReason.assign(reason);
        }
    }

    bool HasFailures() const noexcept {
        return failedItems > 0;
    }

    bool IsPartialFailure() const noexcept {
        return failedItems > 0 && (exportedNotes > 0 || createdFolders > 0);
    }

    bool IsTotalFailure() const noexcept {
        return failedItems > 0 && exportedNotes == 0 && createdFolders == 0;
    }
};

struct ImportSummary {
    size_t importedNotes = 0;
    size_t createdFolders = 0;
    bool rolledBack = false;
    bool isFolderImport = false;
    std::wstring failureTarget;
    std::wstring failureReason;

    void RecordImportedNote() noexcept {
        ++importedNotes;
    }

    void RecordCreatedFolder() noexcept {
        ++createdFolders;
    }

    void RecordRollback(std::wstring_view target, std::wstring_view reason) {
        rolledBack = true;
        if (failureTarget.empty() && failureReason.empty()) {
            failureTarget.assign(target);
            failureReason.assign(reason);
        }
    }

    bool IsZeroFiles() const noexcept {
        return !rolledBack && importedNotes == 0 && createdFolders == 0;
    }
};

enum class LinkFeedbackReason {
    FileMissing,
    FileBlocked,
    UnsafeScheme,
};

inline std::wstring ExtractDisplayName(std::wstring_view path) {
    if (path.empty()) {
        return {};
    }

    auto isSep = [](wchar_t ch) noexcept {
        return ch == L'/' || ch == L'\\';
    };

    size_t end = path.size();
    while (end > 1 && isSep(path[end - 1])) {
        // Preserve Windows drive root like "C:\"
        if (end == 3 && path[1] == L':') {
            break;
        }
        --end;
    }

    std::wstring_view trimmed = path.substr(0, end);
    if (trimmed.size() == 1 && isSep(trimmed[0])) {
        return std::wstring(trimmed);
    }
    if (trimmed.size() == 3 && trimmed[1] == L':' && isSep(trimmed[2])) {
        return std::wstring(trimmed);
    }

    const size_t lastSep = trimmed.find_last_of(L"/\\");
    if (lastSep == std::wstring_view::npos || lastSep + 1 >= trimmed.size()) {
        return std::wstring(trimmed);
    }
    return std::wstring(trimmed.substr(lastSep + 1));
}

inline std::wstring FormatExportStatusMessage(const ExportSummary& summary, std::wstring_view targetDir) {
    const std::wstring displayDir = ExtractDisplayName(targetDir);

    if (summary.IsTotalFailure()) {
        return L"导出失败：共 " + std::to_wstring(summary.failedItems) + L" 项失败";
    }

    if (summary.IsPartialFailure()) {
        std::wstring msg = L"导出部分失败：已导出 " + std::to_wstring(summary.exportedNotes) + L" 篇笔记";
        if (summary.createdFolders > 0) {
            msg += L"、" + std::to_wstring(summary.createdFolders) + L" 个文件夹";
        }
        msg += L"，失败 " + std::to_wstring(summary.failedItems) + L" 项";
        return msg;
    }

    std::wstring msg = L"导出完成：共导出 " + std::to_wstring(summary.exportedNotes) + L" 篇笔记";
    if (summary.createdFolders > 0) {
        msg += L"、" + std::to_wstring(summary.createdFolders) + L" 个文件夹";
    }
    if (!displayDir.empty()) {
        msg += L"到 " + displayDir;
    }
    return msg;
}

inline std::wstring FormatExportDialogTitle(const ExportSummary& summary) {
    return summary.IsPartialFailure() ? L"导出部分失败" : L"导出失败";
}

inline std::wstring FormatExportDialogMessage(const ExportSummary& summary, std::wstring_view errorLogPath) {
    std::wstring msg;
    if (summary.IsPartialFailure()) {
        msg = L"导出已完成，但有 " + std::to_wstring(summary.failedItems) +
              L" 项失败（已成功导出 " + std::to_wstring(summary.exportedNotes) + L" 篇笔记";
        if (summary.createdFolders > 0) {
            msg += L"、" + std::to_wstring(summary.createdFolders) + L" 个文件夹";
        }
        msg += L"）。";
    } else {
        msg = L"导出失败（共 " + std::to_wstring(summary.failedItems) + L" 项失败）。";
    }

    if (!summary.firstFailureTarget.empty()) {
        msg += L"\n\n首个失败项：" + summary.firstFailureTarget;
    }
    if (!summary.firstFailureReason.empty()) {
        msg += L"\n失败原因：" + summary.firstFailureReason;
    }
    if (!errorLogPath.empty()) {
        msg += L"\n\n错误日志：";
        msg.append(errorLogPath);
    }
    return msg;
}

inline std::wstring FormatImportStatusMessage(const ImportSummary& summary, std::wstring_view sourceDir = {}) {
    if (summary.rolledBack) {
        return summary.isFolderImport ? L"导入文件夹失败，已回滚更改" : L"导入失败，已回滚更改";
    }

    if (summary.IsZeroFiles()) {
        if (summary.isFolderImport) {
            const std::wstring displayDir = ExtractDisplayName(sourceDir);
            if (!displayDir.empty()) {
                return L"文件夹「" + displayDir + L"」中未找到可导入的 .txt 或 .md 文件";
            }
            return L"未找到可导入的 .txt 或 .md 文件";
        }
        return L"未导入任何笔记";
    }

    std::wstring msg = L"导入完成：共导入 " + std::to_wstring(summary.importedNotes) + L" 篇笔记";
    if (summary.createdFolders > 0) {
        msg += L"、" + std::to_wstring(summary.createdFolders) + L" 个文件夹";
    }
    return msg;
}

inline std::wstring FormatImportRollbackDialogTitle(const ImportSummary& summary) {
    return summary.isFolderImport ? L"导入文件夹失败" : L"导入失败";
}

inline std::wstring FormatImportRollbackDialogMessage(const ImportSummary& summary, std::wstring_view errorLogPath) {
    std::wstring msg = L"导入过程中发生错误，已回滚全部更改，未保留任何部分导入的笔记或文件夹。";
    if (!summary.failureTarget.empty()) {
        msg += L"\n\n失败项：" + summary.failureTarget;
    }
    if (!summary.failureReason.empty()) {
        msg += L"\n失败原因：" + summary.failureReason;
    }
    if (!errorLogPath.empty()) {
        msg += L"\n\n错误日志：";
        msg.append(errorLogPath);
    }
    return msg;
}

inline std::wstring FormatLinkFeedbackMessage(LinkFeedbackReason reason, std::wstring_view url) {
    std::wstring msg;
    switch (reason) {
    case LinkFeedbackReason::FileMissing:
        msg = L"未找到本地文件：";
        break;
    case LinkFeedbackReason::FileBlocked:
        msg = L"已阻止不安全的本地文件链接：";
        break;
    case LinkFeedbackReason::UnsafeScheme:
        msg = L"已阻止不安全的链接协议：";
        break;
    }
    msg.append(url);
    return msg;
}

} // namespace OperationFeedback
