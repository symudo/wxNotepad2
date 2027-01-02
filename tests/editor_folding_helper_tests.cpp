#include <cassert>
#include <iostream>
#include <string>
#include <vector>

#include "EditorFoldingHelper.h"

namespace {

using EditorFoldingHelper::ComputeCustomFoldLevels;
using EditorFoldingHelper::FoldHeaderInfo;
using EditorFoldingHelper::HasAnyCustomFoldTitle;
using EditorFoldingHelper::kDefaultFoldLevelBase;
using EditorFoldingHelper::kDefaultFoldLevelHeaderFlag;

constexpr int kBase = kDefaultFoldLevelBase;
constexpr int kHdr = kDefaultFoldLevelHeaderFlag;

void TestHasAnyCustomFoldTitle() {
    assert(!HasAnyCustomFoldTitle(""));
    assert(!HasAnyCustomFoldTitle("plain text\nno headers here\r\n   indented text"));
    assert(!HasAnyCustomFoldTitle("a > b\nfoo>bar\n\t>tabbed-not-space"));

    assert(HasAnyCustomFoldTitle(">Header"));
    assert(HasAnyCustomFoldTitle("   >Indented Header"));
    assert(HasAnyCustomFoldTitle("intro\n>Section 1\nbody"));
    assert(HasAnyCustomFoldTitle("intro\r\n  >Section 2\r\nbody"));
    assert(HasAnyCustomFoldTitle("intro\r>Mac CR Header\rbody"));
    assert(HasAnyCustomFoldTitle("\n\n   \n>After blank lines"));
}

void TestSingleHeaderAndBody() {
    const std::string doc =
        ">Title\n"
        "  body line 1\n"
        "  body line 2\n"
        "outside line";

    const auto levels = ComputeCustomFoldLevels(doc, 4);
    assert(levels.size() == 4);
    assert(levels[0] == ((kBase + 0) | kHdr));
    assert(levels[1] == (kBase + 1));
    assert(levels[2] == (kBase + 1));
    assert(levels[3] == (kBase + 0));
}

void TestNestedHeadersAndSiblingReset() {
    const std::string doc =
        ">Root\n"
        "  >Child\n"
        "    grandchild\n"
        "  >SiblingChild\n"
        "    sibling body\n"
        ">SecondRoot\n"
        "  second body";

    const auto levels = ComputeCustomFoldLevels(doc, 7);
    assert(levels.size() == 7);
    assert(levels[0] == ((kBase + 0) | kHdr));
    assert(levels[1] == ((kBase + 1) | kHdr));
    assert(levels[2] == (kBase + 3));
    assert(levels[3] == ((kBase + 1) | kHdr));
    assert(levels[4] == (kBase + 3));
    assert(levels[5] == ((kBase + 0) | kHdr));
    assert(levels[6] == (kBase + 1));
}

void TestEmptyLinesInheritFollowingNonEmptyDepth() {
    const std::string doc =
        ">Section\n"
        "\n"
        "   \n"
        "  inside\n"
        "\n"
        "outside\n"
        "\n";

    // Scintilla reports 7 lines for a string ending with '\n' (line 6 is empty trailing line).
    const auto levels = ComputeCustomFoldLevels(doc, 7);
    assert(levels.size() == 7);
    assert(levels[0] == ((kBase + 0) | kHdr));
    // Blank lines between ">Section" and "  inside" get curLogicDepth of "  inside" (1).
    assert(levels[1] == (kBase + 1));
    assert(levels[2] == (kBase + 1));
    assert(levels[3] == (kBase + 1));
    // Blank line before "outside" gets curLogicDepth of "outside" (0).
    assert(levels[4] == (kBase + 0));
    assert(levels[5] == (kBase + 0));
    // Trailing empty line remains base fold level.
    assert(levels[6] == kBase);
}

void TestCrlfAndCrLineEndings() {
    const std::string crlfDoc =
        ">WinTitle\r\n"
        "  line A\r\n"
        "  line B\r\n"
        "top";
    const auto crlfLevels = ComputeCustomFoldLevels(crlfDoc, 4);
    assert(crlfLevels.size() == 4);
    assert(crlfLevels[0] == ((kBase + 0) | kHdr));
    assert(crlfLevels[1] == (kBase + 1));
    assert(crlfLevels[2] == (kBase + 1));
    assert(crlfLevels[3] == (kBase + 0));

    const std::string crDoc = ">MacTitle\r  line A\rtop";
    const auto crLevels = ComputeCustomFoldLevels(crDoc, 3);
    assert(crLevels.size() == 3);
    assert(crLevels[0] == ((kBase + 0) | kHdr));
    assert(crLevels[1] == (kBase + 1));
    assert(crLevels[2] == (kBase + 0));
}

void TestHeaderWithoutChildrenIsNotMarkedHeader() {
    const std::string doc =
        ">EmptySection\n"
        ">NextSection\n"
        "  child";
    const auto levels = ComputeCustomFoldLevels(doc, 3);
    assert(levels.size() == 3);
    assert(levels[0] == (kBase + 0));
    assert((levels[0] & kHdr) == 0);
    assert(levels[1] == ((kBase + 0) | kHdr));
    assert(levels[2] == (kBase + 1));
}

void TestScratchBufferReuseAndZeroLines() {
    std::vector<FoldHeaderInfo> headerStack;
    std::vector<int> pendingEmptyLines;
    std::vector<int> levels;

    ComputeCustomFoldLevels("", 0, kBase, kHdr, headerStack, pendingEmptyLines, levels);
    assert(levels.empty());

    const std::string doc1 = ">A\n  b\n\n";
    ComputeCustomFoldLevels(doc1, 3, kBase, kHdr, headerStack, pendingEmptyLines, levels);
    assert(levels.size() == 3);
    assert(levels[0] == (kBase | kHdr));
    assert(levels[1] == (kBase + 1));
    assert(levels[2] == kBase);

    // Reuse the same scratch vectors on a completely different document.
    const std::string doc2 = "plain\n>B\n  c";
    ComputeCustomFoldLevels(doc2, 3, kBase, kHdr, headerStack, pendingEmptyLines, levels);
    assert(levels.size() == 3);
    assert(levels[0] == kBase);
    assert(levels[1] == (kBase | kHdr));
    assert(levels[2] == (kBase + 1));
}

} // namespace

int main() {
    TestHasAnyCustomFoldTitle();
    TestSingleHeaderAndBody();
    TestNestedHeadersAndSiblingReset();
    TestEmptyLinesInheritFollowingNonEmptyDepth();
    TestCrlfAndCrLineEndings();
    TestHeaderWithoutChildrenIsNotMarkedHeader();
    TestScratchBufferReuseAndZeroLines();
    std::cout << "All editor_folding_helper_tests passed." << std::endl;
    return 0;
}
