#include "OperationFeedback.h"

#include <cassert>
#include <iostream>
#include <string>

namespace {

int g_failures = 0;

void ExpectTrue(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] line " << line << ": expected true: " << expr << "\n";
        ++g_failures;
    }
}

void ExpectFalse(bool cond, const char* expr, int line) {
    if (cond) {
        std::cerr << "[FAIL] line " << line << ": expected false: " << expr << "\n";
        ++g_failures;
    }
}

template <typename T, typename U>
void ExpectEq(const T& actual, const U& expected, const char* expr, int line) {
    if (!(actual == expected)) {
        std::cerr << "[FAIL] line " << line << ": mismatch for " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT_TRUE(x) ExpectTrue((x), #x, __LINE__)
#define EXPECT_FALSE(x) ExpectFalse((x), #x, __LINE__)
#define EXPECT_EQ(a, b) ExpectEq((a), (b), #a " == " #b, __LINE__)

void TestExtractDisplayName() {
    EXPECT_EQ(OperationFeedback::ExtractDisplayName(L""), std::wstring(L""));
    EXPECT_EQ(OperationFeedback::ExtractDisplayName(L"C:\\Users\\demo\\Notes"), std::wstring(L"Notes"));
    EXPECT_EQ(OperationFeedback::ExtractDisplayName(L"C:\\Users\\demo\\Notes\\"), std::wstring(L"Notes"));
    EXPECT_EQ(OperationFeedback::ExtractDisplayName(L"C:\\Users\\demo\\Notes\\\\"), std::wstring(L"Notes"));
    EXPECT_EQ(OperationFeedback::ExtractDisplayName(L"C:\\"), std::wstring(L"C:\\"));
    EXPECT_EQ(OperationFeedback::ExtractDisplayName(L"/tmp/export/folder/"), std::wstring(L"folder"));
    EXPECT_EQ(OperationFeedback::ExtractDisplayName(L"/"), std::wstring(L"/"));
    EXPECT_EQ(OperationFeedback::ExtractDisplayName(L"导出目录"), std::wstring(L"导出目录"));
}

void TestExportSuccessSummaryAndFormatting() {
    OperationFeedback::ExportSummary summary;
    summary.RecordCreatedFolder();
    summary.RecordCreatedFolder();
    summary.RecordExportedNote();
    summary.RecordExportedNote();
    summary.RecordExportedNote();

    EXPECT_EQ(summary.exportedNotes, static_cast<size_t>(3));
    EXPECT_EQ(summary.createdFolders, static_cast<size_t>(2));
    EXPECT_EQ(summary.failedItems, static_cast<size_t>(0));
    EXPECT_FALSE(summary.HasFailures());
    EXPECT_FALSE(summary.IsPartialFailure());
    EXPECT_FALSE(summary.IsTotalFailure());

    const std::wstring status = OperationFeedback::FormatExportStatusMessage(summary, L"D:\\Backups\\MyNotes\\");
    EXPECT_EQ(status, std::wstring(L"导出完成：共导出 3 篇笔记、2 个文件夹到 MyNotes"));

    OperationFeedback::ExportSummary notesOnly;
    notesOnly.RecordExportedNote();
    EXPECT_EQ(
        OperationFeedback::FormatExportStatusMessage(notesOnly, L"D:\\Export"),
        std::wstring(L"导出完成：共导出 1 篇笔记到 Export"));
    EXPECT_EQ(
        OperationFeedback::FormatExportStatusMessage(notesOnly, L""),
        std::wstring(L"导出完成：共导出 1 篇笔记"));
}

void TestExportPartialFailureFormatting() {
    OperationFeedback::ExportSummary summary;
    summary.RecordCreatedFolder();
    summary.RecordExportedNote();
    summary.RecordExportedNote();
    summary.RecordFailure(L"D:\\Export\\sub\\broken.md", L"无法打开文件进行写入");
    summary.RecordFailure(L"D:\\Export\\sub\\second.md", L"写入文件内容失败");

    EXPECT_TRUE(summary.HasFailures());
    EXPECT_TRUE(summary.IsPartialFailure());
    EXPECT_FALSE(summary.IsTotalFailure());
    EXPECT_EQ(summary.failedItems, static_cast<size_t>(2));
    // Preserves first failure target and reason
    EXPECT_EQ(summary.firstFailureTarget, std::wstring(L"D:\\Export\\sub\\broken.md"));
    EXPECT_EQ(summary.firstFailureReason, std::wstring(L"无法打开文件进行写入"));

    const std::wstring status = OperationFeedback::FormatExportStatusMessage(summary, L"D:\\Export");
    EXPECT_EQ(status, std::wstring(L"导出部分失败：已导出 2 篇笔记、1 个文件夹，失败 2 项"));
    EXPECT_EQ(OperationFeedback::FormatExportDialogTitle(summary), std::wstring(L"导出部分失败"));

    const std::wstring dialog = OperationFeedback::FormatExportDialogMessage(
        summary, L"C:\\Users\\demo\\AppData\\wxNotePad_error.log");
    EXPECT_TRUE(dialog.find(L"有 2 项失败") != std::wstring::npos);
    EXPECT_TRUE(dialog.find(L"已成功导出 2 篇笔记、1 个文件夹") != std::wstring::npos);
    EXPECT_TRUE(dialog.find(L"首个失败项：D:\\Export\\sub\\broken.md") != std::wstring::npos);
    EXPECT_TRUE(dialog.find(L"失败原因：无法打开文件进行写入") != std::wstring::npos);
    EXPECT_TRUE(dialog.find(L"错误日志：C:\\Users\\demo\\AppData\\wxNotePad_error.log") != std::wstring::npos);
}

void TestExportTotalFailureFormatting() {
    OperationFeedback::ExportSummary summary;
    summary.RecordFailure(L"D:\\ReadOnly\\Notes", L"无法创建目录");

    EXPECT_TRUE(summary.HasFailures());
    EXPECT_FALSE(summary.IsPartialFailure());
    EXPECT_TRUE(summary.IsTotalFailure());

    EXPECT_EQ(
        OperationFeedback::FormatExportStatusMessage(summary, L"D:\\ReadOnly"),
        std::wstring(L"导出失败：共 1 项失败"));
    EXPECT_EQ(OperationFeedback::FormatExportDialogTitle(summary), std::wstring(L"导出失败"));

    const std::wstring dialogWithLog = OperationFeedback::FormatExportDialogMessage(
        summary, L"C:\\logs\\wxNotePad_error.log");
    EXPECT_TRUE(dialogWithLog.find(L"导出失败（共 1 项失败）") != std::wstring::npos);
    EXPECT_TRUE(dialogWithLog.find(L"首个失败项：D:\\ReadOnly\\Notes") != std::wstring::npos);
    EXPECT_TRUE(dialogWithLog.find(L"失败原因：无法创建目录") != std::wstring::npos);
    EXPECT_TRUE(dialogWithLog.find(L"错误日志：C:\\logs\\wxNotePad_error.log") != std::wstring::npos);

    const std::wstring dialogWithoutLog = OperationFeedback::FormatExportDialogMessage(summary, L"");
    EXPECT_TRUE(dialogWithoutLog.find(L"错误日志：") == std::wstring::npos);
}

void TestImportSuccessAndZeroFiles() {
    OperationFeedback::ImportSummary singleSuccess;
    singleSuccess.isFolderImport = false;
    singleSuccess.RecordImportedNote();
    singleSuccess.RecordImportedNote();
    EXPECT_FALSE(singleSuccess.IsZeroFiles());
    EXPECT_FALSE(singleSuccess.rolledBack);
    EXPECT_EQ(
        OperationFeedback::FormatImportStatusMessage(singleSuccess),
        std::wstring(L"导入完成：共导入 2 篇笔记"));

    OperationFeedback::ImportSummary folderSuccess;
    folderSuccess.isFolderImport = true;
    folderSuccess.RecordCreatedFolder();
    folderSuccess.RecordImportedNote();
    folderSuccess.RecordImportedNote();
    folderSuccess.RecordImportedNote();
    EXPECT_FALSE(folderSuccess.IsZeroFiles());
    EXPECT_EQ(
        OperationFeedback::FormatImportStatusMessage(folderSuccess, L"D:\\Docs"),
        std::wstring(L"导入完成：共导入 3 篇笔记、1 个文件夹"));

    OperationFeedback::ImportSummary zeroFolder;
    zeroFolder.isFolderImport = true;
    EXPECT_TRUE(zeroFolder.IsZeroFiles());
    EXPECT_EQ(
        OperationFeedback::FormatImportStatusMessage(zeroFolder, L"D:\\EmptyFolder\\"),
        std::wstring(L"文件夹「EmptyFolder」中未找到可导入的 .txt 或 .md 文件"));
    EXPECT_EQ(
        OperationFeedback::FormatImportStatusMessage(zeroFolder, L""),
        std::wstring(L"未找到可导入的 .txt 或 .md 文件"));

    OperationFeedback::ImportSummary zeroSingle;
    zeroSingle.isFolderImport = false;
    EXPECT_TRUE(zeroSingle.IsZeroFiles());
    EXPECT_EQ(
        OperationFeedback::FormatImportStatusMessage(zeroSingle),
        std::wstring(L"未导入任何笔记"));
}

void TestImportRollbackFormatting() {
    OperationFeedback::ImportSummary fileRollback;
    fileRollback.isFolderImport = false;
    fileRollback.RecordImportedNote();
    fileRollback.RecordRollback(L"D:\\Import\\bad.txt", L"无法读取文件内容");
    fileRollback.RecordRollback(L"D:\\Import\\ignored.txt", L"后续错误不应覆盖");

    EXPECT_TRUE(fileRollback.rolledBack);
    EXPECT_FALSE(fileRollback.IsZeroFiles());
    EXPECT_EQ(fileRollback.failureTarget, std::wstring(L"D:\\Import\\bad.txt"));
    EXPECT_EQ(fileRollback.failureReason, std::wstring(L"无法读取文件内容"));
    EXPECT_EQ(
        OperationFeedback::FormatImportStatusMessage(fileRollback),
        std::wstring(L"导入失败，已回滚更改"));
    EXPECT_EQ(
        OperationFeedback::FormatImportRollbackDialogTitle(fileRollback),
        std::wstring(L"导入失败"));

    const std::wstring dialog = OperationFeedback::FormatImportRollbackDialogMessage(
        fileRollback, L"C:\\data\\wxNotePad_error.log");
    EXPECT_TRUE(dialog.find(L"已回滚全部更改") != std::wstring::npos);
    EXPECT_TRUE(dialog.find(L"未保留任何部分导入的笔记或文件夹") != std::wstring::npos);
    EXPECT_TRUE(dialog.find(L"失败项：D:\\Import\\bad.txt") != std::wstring::npos);
    EXPECT_TRUE(dialog.find(L"失败原因：无法读取文件内容") != std::wstring::npos);
    EXPECT_TRUE(dialog.find(L"错误日志：C:\\data\\wxNotePad_error.log") != std::wstring::npos);

    OperationFeedback::ImportSummary folderRollback;
    folderRollback.isFolderImport = true;
    folderRollback.RecordCreatedFolder();
    folderRollback.RecordRollback(L"D:\\Import\\sub\\corrupt.md", L"无法在数据库 NOTES 中创建新笔记");
    EXPECT_EQ(
        OperationFeedback::FormatImportStatusMessage(folderRollback, L"D:\\Import"),
        std::wstring(L"导入文件夹失败，已回滚更改"));
    EXPECT_EQ(
        OperationFeedback::FormatImportRollbackDialogTitle(folderRollback),
        std::wstring(L"导入文件夹失败"));
}

void TestLinkFeedbackFormatting() {
    EXPECT_EQ(
        OperationFeedback::FormatLinkFeedbackMessage(
            OperationFeedback::LinkFeedbackReason::FileMissing,
            L"file:///C:/notes/missing.png"),
        std::wstring(L"未找到本地文件：file:///C:/notes/missing.png"));

    EXPECT_EQ(
        OperationFeedback::FormatLinkFeedbackMessage(
            OperationFeedback::LinkFeedbackReason::FileBlocked,
            L"file:///C:/Windows/System32/cmd.exe"),
        std::wstring(L"已阻止不安全的本地文件链接：file:///C:/Windows/System32/cmd.exe"));

    EXPECT_EQ(
        OperationFeedback::FormatLinkFeedbackMessage(
            OperationFeedback::LinkFeedbackReason::UnsafeScheme,
            L"javascript:alert(1)"),
        std::wstring(L"已阻止不安全的链接协议：javascript:alert(1)"));
}

} // namespace

int main() {
    TestExtractDisplayName();
    TestExportSuccessSummaryAndFormatting();
    TestExportPartialFailureFormatting();
    TestExportTotalFailureFormatting();
    TestImportSuccessAndZeroFiles();
    TestImportRollbackFormatting();
    TestLinkFeedbackFormatting();

    if (g_failures > 0) {
        std::cerr << "operation_feedback_tests FAILED with " << g_failures << " failure(s).\n";
        return 1;
    }

    std::cout << "operation_feedback_tests PASSED.\n";
    return 0;
}
