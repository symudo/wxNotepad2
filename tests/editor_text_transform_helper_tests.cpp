#include <cassert>
#include <iostream>
#include <string>

#include "EditorTextTransformHelper.h"

namespace {

using EditorTextTransformHelper::CollapseEmptyLines;
using EditorTextTransformHelper::IsLineBlank;
using EditorTextTransformHelper::JoinLines;
using EditorTextTransformHelper::RemoveEmptyLines;
using EditorTextTransformHelper::TrimLines;

void TestIsLineBlank() {
    assert(IsLineBlank(""));
    assert(IsLineBlank("   \t\r\n\v\f"));
    assert(!IsLineBlank("a"));
    assert(!IsLineBlank("  hello  "));
    assert(!IsLineBlank("  \xE4\xB8\xAD\xE6\x96\x87  ")); // "中文"
}

void TestTrimLines() {
    assert(TrimLines("").empty());
    assert(TrimLines("  hello  ") == "hello");
    assert(TrimLines("  a  \n\t b \t\n   \n  c") == "a\nb\n\nc");
    // Preserve CRLF when present
    assert(TrimLines("  a  \r\n  b  \r\n") == "a\r\nb\r\n");
    // Normalize bare CR to LF when no CRLF exists
    assert(TrimLines("  a  \r  b  ") == "a\nb");
    // Idempotent on already-trimmed text
    assert(TrimLines("alpha\nbeta") == "alpha\nbeta");
}

void TestCollapseEmptyLines() {
    assert(CollapseEmptyLines("").empty());
    // Consecutive blank or whitespace-only lines collapse to a single empty line;
    // non-empty lines keep their original indentation.
    assert(CollapseEmptyLines("  first\n\n   \n\t\n  second") == "  first\n\n  second");
    // Leading consecutive blank lines collapse to one empty line.
    assert(CollapseEmptyLines("\n\n  \nhello") == "\nhello");
    // Trailing consecutive blank lines collapse to one empty line.
    assert(CollapseEmptyLines("hello\n\n\n") == "hello\n");
    // Preserve CRLF when present.
    assert(CollapseEmptyLines("a\r\n\r\n   \r\nb") == "a\r\n\r\nb");
    // Single empty line is preserved unchanged.
    assert(CollapseEmptyLines("a\n\nb") == "a\n\nb");
}

void TestJoinLines() {
    assert(JoinLines("").empty());
    assert(JoinLines("   \n\t\n  ").empty());
    // Adjacent ASCII word chars get a space separator.
    assert(JoinLines("hello\nworld\n123") == "hello world 123");
    // Adjacent CJK lines join seamlessly without inserting a space.
    assert(JoinLines("\xE4\xBD\xA0\xE5\xA5\xBD\n\xE4\xB8\x96\xE7\x95\x8C") ==
           "\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xE7\x95\x8C"); // "你好\n世界" -> "你好世界"
    // Mixed CJK and ASCII: no space needed across CJK boundary.
    assert(JoinLines("\xE4\xBD\xA0\xE5\xA5\xBD\nworld") == "\xE4\xBD\xA0\xE5\xA5\xBDworld");
    assert(JoinLines("hello\n\xE4\xB8\x96\xE7\x95\x8C") == "hello\xE4\xB8\x96\xE7\x95\x8C");
    // Punctuation boundary does not insert an extra space.
    assert(JoinLines("hello,\nworld") == "hello,world");
    // Blank lines and surrounding whitespace are skipped; CRLF/CR handled.
    assert(JoinLines("  foo  \r\n\r\n  bar  \r  baz  ") == "foo bar baz");
}

void TestRemoveEmptyLines() {
    assert(RemoveEmptyLines("").empty());
    assert(RemoveEmptyLines("   \n\t\n").empty());
    assert(RemoveEmptyLines("a\n\n  \nb\n") == "a\nb");
    assert(RemoveEmptyLines("  keep indent\r\n\r\n   \r\nnext\r\n") == "  keep indent\r\nnext");
}

} // namespace

int main() {
    TestIsLineBlank();
    TestTrimLines();
    TestCollapseEmptyLines();
    TestJoinLines();
    TestRemoveEmptyLines();
    std::cout << "All editor_text_transform_helper_tests passed." << std::endl;
    return 0;
}
