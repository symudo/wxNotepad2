#include "ErrorLogCore.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

int g_failures = 0;

void ExpectTrue(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] line " << line << ": expected true: " << expr << "\n";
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
#define EXPECT_EQ(a, b) ExpectEq((a), (b), #a " == " #b, __LINE__)

struct ScopedTempDir {
    std::filesystem::path path;

    explicit ScopedTempDir(const std::string& suffix) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() /
            ("wxnotepad2_error_log_test_" + suffix + "_" + std::to_string(stamp));
        std::filesystem::create_directories(path);
    }

    ~ScopedTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

std::string ReadAllBytes(const std::filesystem::path& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void TestNewlineSanitization() {
    EXPECT_EQ(ErrorLogCore::SanitizeLogMessage(""), std::string{});
    EXPECT_EQ(ErrorLogCore::SanitizeLogMessage("plain message"), std::string("plain message"));
    EXPECT_EQ(ErrorLogCore::SanitizeLogMessage("line1\r\nline2"), std::string("line1 line2"));
    EXPECT_EQ(ErrorLogCore::SanitizeLogMessage("line1\nline2"), std::string("line1 line2"));
    EXPECT_EQ(ErrorLogCore::SanitizeLogMessage("line1\rline2"), std::string("line1 line2"));
    EXPECT_EQ(ErrorLogCore::SanitizeLogMessage("a\r\nb\nc\rd\r\r\ne"), std::string("a b c d  e"));
    EXPECT_EQ(ErrorLogCore::SanitizeLogMessage("中文\r\n错误\n详情\r结束"), std::string("中文 错误 详情 结束"));
}

void TestWriteEntrySanitizesAndAppendsSingleLines() {
    ScopedTempDir tempDir("sanitize");
    const std::filesystem::path logPath = tempDir.path / "wxNotePad_error.log";
    const std::filesystem::path backupPath = ErrorLogCore::MakeBackupLogPath(logPath);

    EXPECT_TRUE(!ErrorLogCore::RotateLogIfNeeded(logPath, 64));
    EXPECT_TRUE(!std::filesystem::exists(backupPath));

    EXPECT_TRUE(ErrorLogCore::WriteErrorEntry(logPath, "first\r\nsecond\nthird\rfourth", 4096));
    EXPECT_TRUE(ErrorLogCore::WriteErrorEntry(logPath, "next entry", 4096));

    const std::string content = ReadAllBytes(logPath);
    EXPECT_TRUE(content.find("[ERROR] first second third fourth\n") != std::string::npos);
    EXPECT_TRUE(content.find("[ERROR] next entry\n") != std::string::npos);
    EXPECT_TRUE(content.find('\r') == std::string::npos);

    size_t lineCount = 0;
    for (char ch : content) {
        if (ch == '\n') {
            ++lineCount;
        }
    }
    EXPECT_EQ(lineCount, 2u);
    EXPECT_TRUE(!std::filesystem::exists(backupPath));
}

void TestSizeBasedRotationAndBackupOverwrite() {
    ScopedTempDir tempDir("rotation");
    const std::filesystem::path logPath = tempDir.path / "wxNotePad_error.log";
    const std::filesystem::path backupPath = ErrorLogCore::MakeBackupLogPath(logPath);

    // Threshold small enough to trigger rotation deterministically
    constexpr std::uintmax_t kThreshold = 64;

    // Write first entry (below or around threshold depending on timestamp length ~35 bytes)
    EXPECT_TRUE(ErrorLogCore::WriteErrorEntry(logPath, "entry-1", kThreshold));
    EXPECT_TRUE(std::filesystem::exists(logPath));
    EXPECT_TRUE(!std::filesystem::exists(backupPath));

    // Grow primary log past threshold without rotating yet
    const std::string firstBatch = ReadAllBytes(logPath);
    EXPECT_TRUE(firstBatch.size() < kThreshold);

    EXPECT_TRUE(ErrorLogCore::WriteErrorEntry(logPath, "entry-2-padding-to-exceed-threshold", kThreshold));
    EXPECT_TRUE(!std::filesystem::exists(backupPath));
    const std::string beforeFirstRotation = ReadAllBytes(logPath);
    EXPECT_TRUE(beforeFirstRotation.size() >= kThreshold);

    // Next write triggers rotation: primary moves to .1, fresh primary gets entry-3
    EXPECT_TRUE(ErrorLogCore::WriteErrorEntry(logPath, "entry-3-after-first-rotation", kThreshold));
    EXPECT_TRUE(std::filesystem::exists(backupPath));
    EXPECT_EQ(ReadAllBytes(backupPath), beforeFirstRotation);

    const std::string afterFirstRotation = ReadAllBytes(logPath);
    EXPECT_TRUE(afterFirstRotation.find("[ERROR] entry-3-after-first-rotation\n") != std::string::npos);
    EXPECT_TRUE(afterFirstRotation.find("entry-1") == std::string::npos);

    // Ensure primary log exceeds threshold again, then verify existing .1 is overwritten cleanly
    EXPECT_TRUE(ErrorLogCore::WriteErrorEntry(logPath, "entry-4-padding-to-trigger-second-rotation", kThreshold));
    const std::string beforeSecondRotation = ReadAllBytes(logPath);
    EXPECT_TRUE(beforeSecondRotation.size() >= kThreshold);

    EXPECT_TRUE(ErrorLogCore::WriteErrorEntry(logPath, "entry-5-after-second-rotation", kThreshold));
    EXPECT_TRUE(std::filesystem::exists(backupPath));
    EXPECT_EQ(ReadAllBytes(backupPath), beforeSecondRotation);

    const std::string afterSecondRotation = ReadAllBytes(logPath);
    EXPECT_TRUE(afterSecondRotation.find("[ERROR] entry-5-after-second-rotation\n") != std::string::npos);
    EXPECT_TRUE(afterSecondRotation.find("entry-3-after-first-rotation") == std::string::npos);
}

} // namespace

int main() {
    TestNewlineSanitization();
    TestWriteEntrySanitizesAndAppendsSingleLines();
    TestSizeBasedRotationAndBackupOverwrite();

    if (g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All error log tests passed.\n";
    return EXIT_SUCCESS;
}
