#include "../FileUrlValidator.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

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

void ExpectEq(const std::wstring& actual, const std::wstring& expected, const char* expr, int line) {
    if (actual != expected) {
        std::cerr << "[FAIL] line " << line << ": mismatch for " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT_TRUE(x) ExpectTrue((x), #x, __LINE__)
#define EXPECT_FALSE(x) ExpectFalse((x), #x, __LINE__)
#define EXPECT_EQ(a, b) ExpectEq((a), (b), #a " == " #b, __LINE__)

// Simulates the caller flow (ShowImagePreview / OnStcIndicatorReleased) to verify
// that rejected URLs never invoke FileExists.
template <typename ExistsFn>
std::optional<std::wstring> ResolveWithFileExists(
    std::wstring_view url,
    std::wstring_view portableFold,
    FileUrlValidator::ExtensionPolicy policy,
    ExistsFn&& fileExists) {
    const auto candidates = FileUrlValidator::ResolveLocalFileUrlCandidates(url, portableFold, policy);
    for (const auto& candidate : candidates) {
        if (fileExists(candidate)) {
            return candidate;
        }
    }
    return std::nullopt;
}

void TestValidLocalFiles() {
    using FileUrlValidator::ExtensionPolicy;
    const std::wstring portableFold = L"C:\\Apps\\wxNotepad2\\wxNotePadFiles";

    // Standard drag-and-drop format (file://C:/...)
    {
        auto cands = FileUrlValidator::ResolveLocalFileUrlCandidates(
            L"file://C:/Users/Alice/Documents/report.pdf", portableFold, ExtensionPolicy::SafeOpen);
        EXPECT_TRUE(cands.size() == 1);
        EXPECT_EQ(cands[0], L"C:\\Users\\Alice\\Documents\\report.pdf");
    }

    // RFC 8089 format (file:///D:/...)
    {
        auto cands = FileUrlValidator::ResolveLocalFileUrlCandidates(
            L"file:///d:/notes/readme.txt", portableFold, ExtensionPolicy::SafeOpen);
        EXPECT_TRUE(cands.size() == 1);
        EXPECT_EQ(cands[0], L"D:\\notes\\readme.txt");
    }

    // Uppercase / mixed-case scheme and mixed slashes and percent-encoded space
    {
        auto cands = FileUrlValidator::ResolveLocalFileUrlCandidates(
            L"FILE://C:\\Pics/my%20photo.PNG", portableFold, ExtensionPolicy::ImagePreview);
        EXPECT_TRUE(cands.size() == 2);
        EXPECT_EQ(cands[0], L"C:\\Pics\\my photo.PNG");
        EXPECT_EQ(cands[1], L"C:\\Pics\\my%20photo.PNG");
    }

    // Lexical normalization of safe inner ".."
    {
        auto cands = FileUrlValidator::ResolveLocalFileUrlCandidates(
            L"file://C:/Users/Alice/sub/../photo.webp", portableFold, ExtensionPolicy::ImagePreview);
        EXPECT_TRUE(cands.size() == 1);
        EXPECT_EQ(cands[0], L"C:\\Users\\Alice\\photo.webp");
    }

    // Portable ./wxNotePadFiles/ image
    {
        auto cands = FileUrlValidator::ResolveLocalFileUrlCandidates(
            L"file://./wxNotePadFiles/screenshot%201.png", portableFold, ExtensionPolicy::ImagePreview);
        EXPECT_TRUE(cands.size() == 2);
        EXPECT_EQ(cands[0], L"C:\\Apps\\wxNotepad2\\wxNotePadFiles\\screenshot 1.png");
        EXPECT_EQ(cands[1], L"C:\\Apps\\wxNotepad2\\wxNotePadFiles\\screenshot%201.png");
    }

    // Portable ./<file> non-executable document
    {
        auto cands = FileUrlValidator::ResolveLocalFileUrlCandidates(
            L"file://./notes.md", portableFold, ExtensionPolicy::SafeOpen);
        EXPECT_TRUE(cands.size() == 1);
        EXPECT_EQ(cands[0], L"C:\\Apps\\wxNotepad2\\wxNotePadFiles\\notes.md");
    }

    // Unicode (Chinese) local path and UTF-8 percent-encoded filename
    {
        auto cands = FileUrlValidator::ResolveLocalFileUrlCandidates(
            L"file://C:/\u7528\u6237/\u6587\u6863/\u622a\u56fe%201.png", portableFold, ExtensionPolicy::ImagePreview);
        EXPECT_TRUE(cands.size() == 2);
        EXPECT_EQ(cands[0], L"C:\\\u7528\u6237\\\u6587\u6863\\\u622a\u56fe 1.png");
    }
    {
        auto cands = FileUrlValidator::ResolveLocalFileUrlCandidates(
            L"file://C:/Users/%E6%B5%8B%E8%AF%95.png", portableFold, ExtensionPolicy::ImagePreview);
        EXPECT_TRUE(!cands.empty());
        EXPECT_EQ(cands[0], L"C:\\Users\\\u6d4b\u8bd5.png");
    }

    // ImagePreview rejects non-image safe files (e.g. .txt, .pdf)
    {
        auto cands = FileUrlValidator::ResolveLocalFileUrlCandidates(
            L"file://C:/Users/Alice/notes.txt", portableFold, ExtensionPolicy::ImagePreview);
        EXPECT_TRUE(cands.empty());
    }
    {
        auto cands = FileUrlValidator::ResolveLocalFileUrlCandidates(
            L"file://./wxNotePadFiles/report.pdf", portableFold, ExtensionPolicy::ImagePreview);
        EXPECT_TRUE(cands.empty());
    }
}

void TestBlockedUncDeviceAndRemoteHost() {
    using FileUrlValidator::ExtensionPolicy;
    const std::wstring portableFold = L"C:\\Apps\\wxNotepad2\\wxNotePadFiles";

    const std::vector<std::wstring> blockedUrls = {
        // UNC paths (backslashes, forward slashes, mixed slashes)
        L"file://\\\\server\\share\\file.png",
        L"file:////server/share/file.png",
        L"file:///\\\\server\\share\\file.png",
        L"file:///\\server/share/file.png",
        L"file://\\/server/share/file.png",
        L"FILE://\\\\server\\share\\file.png",
        // Percent-encoded UNC paths
        L"file://%5C%5Cserver%5Cshare%5Cfile.png",
        L"file://%5c%5cserver%5cshare%5cfile.png",
        L"file://%2F%2Fserver%2Fshare%2Ffile.png",
        L"file:///%5C%5Cserver%5Cshare%5Cfile.png",
        L"FILE://%5C%2Fserver%2Fshare%2Ffile.png",
        // Windows device paths
        L"file://\\\\?\\C:\\file.png",
        L"file://\\\\.\\C:\\file.png",
        L"file:////?/C:/file.png",
        L"file:////./C:/file.png",
        L"file://\\\\?\\UNC\\server\\share\\file.png",
        L"file://%5C%5C?%5CC:%5Cfile.png",
        // Non-empty remote host components
        L"file://host/share/app.exe",
        L"file://host/share/file.png",
        L"file://evil.example.com/share/doc.pdf",
        L"file://192.168.1.10/share/photo.jpg",
        L"file://localhost/C:/photo.png",
        // Non-drive / relative / empty paths
        L"file://",
        L"file:///",
        L"file:///etc/passwd",
        L"file://C:",
        L"file://C:/",
        L"file://C:relative.png",
    };

    for (const auto& url : blockedUrls) {
        int fsCalls = 0;
        auto resOpen = ResolveWithFileExists(url, portableFold, ExtensionPolicy::SafeOpen, [&](const std::wstring&) {
            ++fsCalls;
            return true;
        });
        auto resPreview = ResolveWithFileExists(url, portableFold, ExtensionPolicy::ImagePreview, [&](const std::wstring&) {
            ++fsCalls;
            return true;
        });
        EXPECT_FALSE(resOpen.has_value());
        EXPECT_FALSE(resPreview.has_value());
        EXPECT_TRUE(fsCalls == 0);
    }
}

void TestBlockedExecutablesAndBypasses() {
    using FileUrlValidator::ExtensionPolicy;
    const std::wstring portableFold = L"C:\\Apps\\wxNotepad2\\wxNotePadFiles";

    const std::vector<std::wstring> blockedUrls = {
        // Executables and scripts
        L"file://C:/Windows/System32/notepad.exe",
        L"file://C:/Windows/System32/calc.EXE",
        L"file://./evil.bat",
        L"file://./wxNotePadFiles/evil.bat",
        L"file://./wxNotePadFiles/run.cmd",
        L"file://C:/temp/payload.ps1",
        L"file://C:/temp/payload.vbs",
        L"file://C:/temp/payload.js",
        L"file://C:/temp/payload.hta",
        L"file://C:/temp/payload.lnk",
        L"file://C:/temp/payload.msi",
        L"file://C:/temp/payload.scr",
        L"file://C:/temp/macro.docm",
        L"file://C:/temp/macro.xlsm",
        L"file://C:/temp/noextension",
        // Trailing dots / spaces bypass attempts
        L"file://C:/temp/evil.exe.",
        L"file://C:/temp/evil.exe ",
        L"file://C:/temp/evil.exe%20",
        L"file://C:/temp/evil.exe%2E",
        L"file://C:/temp/photo.png.",
        L"file://C:/temp/photo.png ",
        L"file://C:/temp/photo.png%20",
        L"file://C:/temp/photo.png%2e",
        L"file://./wxNotePadFiles/photo.png.",
        // NTFS Alternate Data Streams
        L"file://C:/temp/photo.png:evil.exe",
        L"file://C:/temp/photo.png:$DATA",
        // Path traversal
        L"file://./../secret.txt",
        L"file://./wxNotePadFiles/../../secret.txt",
        L"file://./%2e%2e/secret.txt",
        L"file://./wxNotePadFiles/%2e%2e/secret.txt",
        L"file://./wxNotePadFiles/sub%2Fphoto.png",
        L"file://C:/../../Windows/win.ini",
        L"file://C:/temp/..%5C..%5CWindows%5Cwin.ini",
        // Null byte injection
        L"file://C:/temp/evil.exe%00.png",
        // Reserved Windows DOS device names
        L"file://C:/temp/CON.png",
        L"file://C:/temp/NUL.txt",
        L"file://./wxNotePadFiles/AUX.png",
    };

    for (const auto& url : blockedUrls) {
        int fsCalls = 0;
        auto resOpen = ResolveWithFileExists(url, portableFold, ExtensionPolicy::SafeOpen, [&](const std::wstring&) {
            ++fsCalls;
            return true;
        });
        auto resPreview = ResolveWithFileExists(url, portableFold, ExtensionPolicy::ImagePreview, [&](const std::wstring&) {
            ++fsCalls;
            return true;
        });
        EXPECT_FALSE(resOpen.has_value());
        EXPECT_FALSE(resPreview.has_value());
        EXPECT_TRUE(fsCalls == 0);
    }

    // Portable path rejected when portableImagesFold is empty or UNC
    {
        int fsCalls = 0;
        auto r1 = ResolveWithFileExists(L"file://./wxNotePadFiles/a.png", L"", ExtensionPolicy::ImagePreview,
            [&](const std::wstring&) { ++fsCalls; return true; });
        auto r2 = ResolveWithFileExists(L"file://./wxNotePadFiles/a.png", L"\\\\server\\share\\wxNotePadFiles",
            ExtensionPolicy::ImagePreview, [&](const std::wstring&) { ++fsCalls; return true; });
        EXPECT_FALSE(r1.has_value());
        EXPECT_FALSE(r2.has_value());
        EXPECT_TRUE(fsCalls == 0);
    }
}

void TestWebUrlValidation() {
    EXPECT_TRUE(FileUrlValidator::IsSafeWebUrl(L"https://example.com/path?a=1"));
    EXPECT_TRUE(FileUrlValidator::IsSafeWebUrl(L"http://example.com"));
    EXPECT_TRUE(FileUrlValidator::IsSafeWebUrl(L"HTTPS://EXAMPLE.COM"));
    EXPECT_TRUE(FileUrlValidator::IsSafeWebUrl(L"www.example.com/page"));
    EXPECT_TRUE(FileUrlValidator::IsSafeWebUrl(L"WWW.example.com"));
    EXPECT_TRUE(FileUrlValidator::IsSafeWebUrl(L"ftp://files.example.com/pub/readme.txt"));

    EXPECT_FALSE(FileUrlValidator::IsSafeWebUrl(L""));
    EXPECT_FALSE(FileUrlValidator::IsSafeWebUrl(L"http://"));
    EXPECT_FALSE(FileUrlValidator::IsSafeWebUrl(L"https://"));
    EXPECT_FALSE(FileUrlValidator::IsSafeWebUrl(L"www."));
    EXPECT_FALSE(FileUrlValidator::IsSafeWebUrl(L"ftp://"));
    EXPECT_FALSE(FileUrlValidator::IsSafeWebUrl(L"file://C:/Windows/System32/calc.exe"));
    EXPECT_FALSE(FileUrlValidator::IsSafeWebUrl(L"FILE://\\\\server\\share\\file.png"));
    EXPECT_FALSE(FileUrlValidator::IsSafeWebUrl(L"javascript:alert(1)"));
    EXPECT_FALSE(FileUrlValidator::IsSafeWebUrl(L"ms-msdt:/id"));
    EXPECT_FALSE(FileUrlValidator::IsSafeWebUrl(L"https://example.com/has space"));
}

} // namespace

int main() {
    TestValidLocalFiles();
    TestBlockedUncDeviceAndRemoteHost();
    TestBlockedExecutablesAndBypasses();
    TestWebUrlValidation();

    if (g_failures == 0) {
        std::cout << "All FileUrlValidator tests passed!\n";
        return EXIT_SUCCESS;
    }
    std::cerr << g_failures << " test(s) failed.\n";
    return EXIT_FAILURE;
}
