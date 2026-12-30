#include "../QuickSwitchMatcher.h"

#include <cassert>
#include <iostream>
#include <string>
#include <vector>

namespace {

std::vector<int> FilterIds(const std::vector<QuickSwitchCandidate>& candidates, std::string_view query) {
    auto matches = QuickSwitchMatcher::FilterQuickSwitchCandidates(candidates, query);
    std::vector<int> ids;
    ids.reserve(matches.size());
    for (const auto& m : matches) {
        ids.push_back(candidates[m.index].pathId);
    }
    return ids;
}

void TestEmptyQueryRecentOrdering() {
    std::vector<QuickSwitchCandidate> candidates = {
        { 10, "Zebra Notes", "Folder/Work", -1 },
        { 20, "Alpha Plan", "Folder/Personal", -1 },
        { 30, "Recent Second", "Folder/Work", 1 },
        { 40, "Recent First", "Folder/Work", 0 },
        { 50, "Middle Note", "Folder/Archive", 2 },
    };

    // Empty query and whitespace-only query both list recent notes first in rank order,
    // followed by non-recent notes sorted alphabetically by title.
    auto idsEmpty = FilterIds(candidates, "");
    assert((idsEmpty == std::vector<int>{ 40, 30, 50, 20, 10 }));

    auto idsSpaces = FilterIds(candidates, "   \t  ");
    assert((idsSpaces == std::vector<int>{ 40, 30, 50, 20, 10 }));
}

void TestCaseInsensitiveAsciiAndRanking() {
    std::vector<QuickSwitchCandidate> candidates = {
        { 1, "My_API_Notes", "Folder/Docs", -1 },        // word-boundary substring
        { 2, "api", "Folder/Docs", -1 },                 // exact match
        { 3, "API Reference", "Folder/Docs", -1 },       // prefix match
        { 4, "Rapid Prototyping", "Folder/Docs", -1 },   // non-boundary substring
        { 5, "Alpha Project Ideas", "Folder/Docs", -1 }, // subsequence match (A-P-I)
        { 6, "Meeting Notes", "Folder/API/2026", -1 },   // path-only match
    };

    auto ids = FilterIds(candidates, "api");
    assert(ids.size() == 6);
    // Exact > prefix > word-boundary substring > non-boundary substring > subsequence > path-only
    assert(ids[0] == 2);
    assert(ids[1] == 3);
    assert(ids[2] == 1);
    assert(ids[3] == 4);
    assert(ids[4] == 5);
    assert(ids[5] == 6);

    // Uppercase query gives identical ranking
    auto idsUpper = FilterIds(candidates, "API");
    assert(idsUpper == ids);
}

void TestCjkTitleAndSubsequenceMatching() {
    std::vector<QuickSwitchCandidate> candidates = {
        { 101, "工作计划", "文件夹/2026", -1 },
        { 102, "季度工作总结与计划", "文件夹/2026", -1 },
        { 103, "个人日记", "文件夹/工作计划归档", -1 },
        { 104, "项目需求文档", "文件夹/研发", -1 },
    };

    // Exact CJK title beats subsequence CJK title, which beats path-only CJK match
    auto ids = FilterIds(candidates, "工作计划");
    assert((ids == std::vector<int>{ 101, 102, 103 }));

    // CJK subsequence match
    auto subIds = FilterIds(candidates, "工划");
    assert(subIds.size() == 3);
    assert(subIds[0] == 101); // tighter span in title
    assert(subIds[1] == 102); // wider span in title
    assert(subIds[2] == 103); // path-only match
}

void TestBreadcrumbAndCrossSegmentMatching() {
    std::vector<QuickSwitchCandidate> candidates = {
        { 201, "Budget", "Folder/Finance/2026", -1 },
        { 202, "Finance Overview", "Folder/Misc", -1 },
        { 203, "Notes", "Folder/Personal", -1 },
    };

    // Title match ("Finance Overview") ranks ahead of breadcrumb-only match ("Budget" in Finance)
    auto idsFinance = FilterIds(candidates, "finance");
    assert((idsFinance == std::vector<int>{ 202, 201 }));

    // Cross-segment query spanning breadcrumb + title matches via combined path
    auto idsCombined = FilterIds(candidates, "2026/bud");
    assert((idsCombined == std::vector<int>{ 201 }));
}

void TestZeroMatchesAndEmptyInput() {
    std::vector<QuickSwitchCandidate> candidates = {
        { 301, "Daily Standup", "Folder/Team", 0 },
        { 302, "架构设计", "文件夹/技术", 1 },
    };

    auto none = FilterIds(candidates, "zzzzzz-no-match");
    assert(none.empty());

    std::vector<QuickSwitchCandidate> emptyCandidates;
    assert(FilterIds(emptyCandidates, "").empty());
    assert(FilterIds(emptyCandidates, "abc").empty());
}

void TestRecentTieBreakerOnEqualScores() {
    std::vector<QuickSwitchCandidate> candidates = {
        { 401, "Readme", "Folder/A", 5 },
        { 402, "Readme", "Folder/B", 0 },
        { 403, "Readme", "Folder/C", -1 },
    };

    auto ids = FilterIds(candidates, "readme");
    assert((ids == std::vector<int>{ 402, 401, 403 }));
}

void TestPreparedIndexParityAndEmptyQueryCache() {
    std::vector<QuickSwitchCandidate> candidates = {
        { 1, "My_API_Notes", "Folder/Docs", -1 },
        { 2, "api", "Folder/Docs", 1 },
        { 3, "API Reference", "Folder/Docs", 0 },
        { 4, "Rapid Prototyping", "Folder/Docs", -1 },
        { 5, "工作计划", "文件夹/2026", 2 },
        { 6, "季度工作总结与计划", "文件夹/2026", -1 },
        { 7, "Budget", "Folder/Finance/2026", -1 },
        { 8, "Zebra Notes", "Folder/Work", -1 },
        { 9, "Alpha Plan", "Folder/Personal", -1 },
    };

    QuickSwitchMatcher::PreparedQuickSwitchIndex index;
    index.Build(candidates);
    assert(index.Size() == candidates.size());

    const std::vector<std::string> queries = {
        "",
        "   \t  ",
        "api",
        "API",
        "工作计划",
        "工划",
        "2026/bud",
        "finance",
        "zzzzzz-no-match",
    };

    for (const auto& q : queries) {
        auto expected = QuickSwitchMatcher::FilterQuickSwitchCandidates(candidates, q);
        auto actual = index.Filter(q);
        assert(actual.size() == expected.size());
        for (size_t i = 0; i < expected.size(); ++i) {
            assert(actual[i].index == expected[i].index);
            assert(actual[i].score == expected[i].score);
        }
    }

    // EmptyQueryMatches matches Filter("") and Filter("   ")
    const auto& cachedEmpty = index.EmptyQueryMatches();
    auto fromEmpty = index.Filter("");
    auto fromSpaces = index.Filter("   ");
    assert(cachedEmpty.size() == fromEmpty.size());
    assert(cachedEmpty.size() == fromSpaces.size());
    for (size_t i = 0; i < cachedEmpty.size(); ++i) {
        assert(cachedEmpty[i].index == fromEmpty[i].index);
        assert(cachedEmpty[i].index == fromSpaces[i].index);
    }

    // Rebuilding index with empty candidates clears previous state
    index.Build({});
    assert(index.Size() == 0);
    assert(index.EmptyQueryMatches().empty());
    assert(index.Filter("").empty());
    assert(index.Filter("api").empty());
}

} // namespace

int main() {
    TestEmptyQueryRecentOrdering();
    TestCaseInsensitiveAsciiAndRanking();
    TestCjkTitleAndSubsequenceMatching();
    TestBreadcrumbAndCrossSegmentMatching();
    TestZeroMatchesAndEmptyInput();
    TestRecentTieBreakerOnEqualScores();
    TestPreparedIndexParityAndEmptyQueryCache();
    std::cout << "All QuickSwitchMatcher tests passed!\n";
    return 0;
}
