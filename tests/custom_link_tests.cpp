#include "CustomLinkHelper.h"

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

void TestSplitCommandLineWindows() {
    std::vector<std::string> args;
    CustomLinkError err = CustomLinkError::None;

    // Quoted executable path and quoted %s (must not keep outer quotes)
    EXPECT_TRUE(SplitCommandLineWindows(R"("C:\Program Files\Notepad\notepad.exe" "%s")", args, err));
    EXPECT_EQ(err, CustomLinkError::None);
    EXPECT_EQ(args.size(), 2u);
    EXPECT_EQ(args[0], R"(C:\Program Files\Notepad\notepad.exe)");
    EXPECT_EQ(args[1], "%s");

    // Trailing backslashes before quotes (CommandLineToArgvW rule)
    EXPECT_TRUE(SplitCommandLineWindows(R"(app.exe "C:\dir\\" "a \"b\" c")", args, err));
    EXPECT_EQ(args.size(), 3u);
    EXPECT_EQ(args[0], "app.exe");
    EXPECT_EQ(args[1], R"(C:\dir\)");
    EXPECT_EQ(args[2], R"(a "b" c)");

    // Empty quoted argument preserved
    EXPECT_TRUE(SplitCommandLineWindows(R"(app.exe "" --flag)", args, err));
    EXPECT_EQ(args.size(), 3u);
    EXPECT_EQ(args[1], "");
    EXPECT_EQ(args[2], "--flag");

    // Unbalanced quotes rejected
    EXPECT_FALSE(SplitCommandLineWindows(R"(app.exe "unterminated)", args, err));
    EXPECT_EQ(err, CustomLinkError::UnbalancedQuotes);

    // Empty template rejected
    EXPECT_FALSE(SplitCommandLineWindows("   \t  ", args, err));
    EXPECT_EQ(err, CustomLinkError::EmptyTemplate);
}

void TestBuildCustomCommandArgvSanitization() {
    std::vector<std::string> argv;
    bool confirm = false;
    CustomLinkError err = CustomLinkError::None;

    // Quoted %s is not double-quoted; quotes, spaces, backslashes, shell metacharacters stay in one literal arg
    const std::string payload = R"(hello "world" & calc.exe | whoami; C:\trailing\backslash\)";
    EXPECT_TRUE(BuildCustomCommandArgv(R"(notepad.exe "%s")", payload, argv, confirm, err));
    EXPECT_EQ(err, CustomLinkError::None);
    EXPECT_FALSE(confirm);
    EXPECT_EQ(argv.size(), 2u);
    EXPECT_EQ(argv[0], "notepad.exe");
    EXPECT_EQ(argv[1], payload);

    // Embedded %s inside a flag token
    EXPECT_TRUE(BuildCustomCommandArgv(R"(tool.exe --query="%s" --extra)", R"(a & b | c; "d")", argv, confirm, err));
    EXPECT_EQ(argv.size(), 3u);
    EXPECT_EQ(argv[0], "tool.exe");
    EXPECT_EQ(argv[1], R"(--query=a & b | c; "d")");
    EXPECT_EQ(argv[2], "--extra");

    // Template without %s executes unchanged even when selection is empty or has newlines
    EXPECT_TRUE(BuildCustomCommandArgv(R"("C:\Tools\app.exe" --open "C:\My Notes\todo.txt")", "", argv, confirm, err));
    EXPECT_EQ(err, CustomLinkError::None);
    EXPECT_FALSE(confirm);
    EXPECT_EQ(argv.size(), 3u);
    EXPECT_EQ(argv[0], R"(C:\Tools\app.exe)");
    EXPECT_EQ(argv[1], "--open");
    EXPECT_EQ(argv[2], R"(C:\My Notes\todo.txt)");

    // Empty selection rejected when %s is present
    EXPECT_FALSE(BuildCustomCommandArgv(R"(notepad.exe "%s")", "", argv, confirm, err));
    EXPECT_EQ(err, CustomLinkError::EmptySelection);

    // Newlines (\n, \r) rejected when %s is present
    EXPECT_FALSE(BuildCustomCommandArgv(R"(notepad.exe "%s")", "line1\nline2", argv, confirm, err));
    EXPECT_EQ(err, CustomLinkError::ControlCharactersInSelection);

    EXPECT_FALSE(BuildCustomCommandArgv(R"(notepad.exe "%s")", "line1\r\nline2", argv, confirm, err));
    EXPECT_EQ(err, CustomLinkError::ControlCharactersInSelection);

    // Embedded NUL byte rejected when %s is present
    std::string withNul("abc", 3);
    withNul.push_back('\0');
    withNul.append("def");
    EXPECT_FALSE(BuildCustomCommandArgv(R"(notepad.exe "%s")", withNul, argv, confirm, err));
    EXPECT_EQ(err, CustomLinkError::ControlCharactersInSelection);
}

void TestCommandInterpreterDetection() {
    EXPECT_TRUE(IsCommandInterpreter("cmd"));
    EXPECT_TRUE(IsCommandInterpreter("cmd.exe"));
    EXPECT_TRUE(IsCommandInterpreter("CMD.EXE"));
    EXPECT_TRUE(IsCommandInterpreter(R"(C:\Windows\System32\cmd.exe)"));
    EXPECT_TRUE(IsCommandInterpreter("powershell"));
    EXPECT_TRUE(IsCommandInterpreter("PowerShell.exe"));
    EXPECT_TRUE(IsCommandInterpreter(R"(C:/Windows/System32/WindowsPowerShell/v1.0/powershell.exe)"));
    EXPECT_TRUE(IsCommandInterpreter("pwsh"));
    EXPECT_TRUE(IsCommandInterpreter("PWSH.EXE"));

    EXPECT_FALSE(IsCommandInterpreter("notepad.exe"));
    EXPECT_FALSE(IsCommandInterpreter(R"(C:\Program Files\MyApp\mycmd.exe)"));
    EXPECT_FALSE(IsCommandInterpreter("powershell_helper.exe"));

    std::vector<std::string> argv;
    bool confirm = false;
    CustomLinkError err = CustomLinkError::None;
    EXPECT_TRUE(BuildCustomCommandArgv(R"(cmd.exe /c echo "%s")", "hello", argv, confirm, err));
    EXPECT_TRUE(confirm);
    EXPECT_EQ(argv.size(), 4u);
    EXPECT_EQ(argv[0], "cmd.exe");
    EXPECT_EQ(argv[3], "hello");
}

void TestPercentEncodeUtf8() {
    EXPECT_EQ(PercentEncodeUtf8("abcXYZ012-._~"), "abcXYZ012-._~");
    EXPECT_EQ(PercentEncodeUtf8("a b&c=d?e#f/g:h%i\"j;k|l"),
              "a%20b%26c%3Dd%3Fe%23f%2Fg%3Ah%25i%22j%3Bk%7Cl");
    // UTF-8 Chinese characters: "中文" -> E4 B8 AD E6 96 87
    EXPECT_EQ(PercentEncodeUtf8("\xE4\xB8\xAD\xE6\x96\x87"), "%E4%B8%AD%E6%96%87");
}

void TestBuildCustomLinkUrl() {
    std::string url;
    CustomLinkError err = CustomLinkError::None;

    // Standard HTTPS search template with special characters and UTF-8
    EXPECT_TRUE(BuildCustomLinkUrl("https://example.com/search?q=%s", "c++ & \"quotes\" | a;b", url, err));
    EXPECT_EQ(err, CustomLinkError::None);
    EXPECT_EQ(url, "https://example.com/search?q=c%2B%2B%20%26%20%22quotes%22%20%7C%20a%3Bb");

    // Case-insensitive HTTP/HTTPS allowed
    EXPECT_TRUE(BuildCustomLinkUrl("HTTP://example.com/?q=%s", "test", url, err));
    EXPECT_EQ(url, "HTTP://example.com/?q=test");

    // Template without %s executes unchanged if valid HTTP(S)
    EXPECT_TRUE(BuildCustomLinkUrl("https://example.com/docs", "", url, err));
    EXPECT_EQ(url, "https://example.com/docs");

    // Non-HTTP schemes rejected (both static and via %s at start)
    EXPECT_FALSE(BuildCustomLinkUrl("javascript:%s", "alert(1)", url, err));
    EXPECT_EQ(err, CustomLinkError::InvalidUrlScheme);

    EXPECT_FALSE(BuildCustomLinkUrl("file:///C:/Windows/%s", "notepad.exe", url, err));
    EXPECT_EQ(err, CustomLinkError::InvalidUrlScheme);

    EXPECT_FALSE(BuildCustomLinkUrl("ms-msdt:%s", "payload", url, err));
    EXPECT_EQ(err, CustomLinkError::InvalidUrlScheme);

    EXPECT_FALSE(BuildCustomLinkUrl("%s", "javascript:alert(1)", url, err));
    EXPECT_EQ(err, CustomLinkError::InvalidUrlScheme);

    EXPECT_FALSE(BuildCustomLinkUrl("%s", "file:///C:/Windows/System32/cmd.exe", url, err));
    EXPECT_EQ(err, CustomLinkError::InvalidUrlScheme);

    // Empty authority rejected
    EXPECT_FALSE(BuildCustomLinkUrl("https://", "", url, err));
    EXPECT_EQ(err, CustomLinkError::InvalidUrlScheme);

    // Empty selection rejected when %s is present
    EXPECT_FALSE(BuildCustomLinkUrl("https://example.com/?q=%s", "", url, err));
    EXPECT_EQ(err, CustomLinkError::EmptySelection);

    // Newlines / control characters rejected in selection
    EXPECT_FALSE(BuildCustomLinkUrl("https://example.com/?q=%s", "foo\nbar", url, err));
    EXPECT_EQ(err, CustomLinkError::ControlCharactersInSelection);

    EXPECT_FALSE(BuildCustomLinkUrl("https://example.com/?q=%s", "foo\rbar", url, err));
    EXPECT_EQ(err, CustomLinkError::ControlCharactersInSelection);
}

} // namespace

int main() {
    TestSplitCommandLineWindows();
    TestBuildCustomCommandArgvSanitization();
    TestCommandInterpreterDetection();
    TestPercentEncodeUtf8();
    TestBuildCustomLinkUrl();

    if (g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All custom link tests passed.\n";
    return EXIT_SUCCESS;
}
