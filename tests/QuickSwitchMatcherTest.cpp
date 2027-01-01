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

void AssertMatchesEqual(
    const std::vector<QuickSwitchMatch>& a,
    const std::vector<QuickSwitchMatch>& b) {
    assert(a.size() == b.size());
    for (size_t i = 0; i < a.size(); ++i) {
        assert(a[i].index == b[i].index);
        assert(a[i].score == b[i].score);
    }
}

void TestPreparedIndexParityAcrossQueries() {
    std::vector<QuickSwitchCandidate> candidates = {
        { 1, "My_API_Notes", "Folder/Docs", -1 },
        { 2, "api", "Folder/Docs", -1 },
        { 3, "API Reference", "Folder/Docs", 2 },
        { 4, "Rapid Prototyping", "Folder/Docs", -1 },
        { 5, "Alpha Project Ideas", "Folder/Docs", -1 },
        { 6, "Meeting Notes", "Folder/API/2026", 0 },
        { 7, "camelCaseParser", "Workspace/Core", -1 },
        { 8, "camelcaseparser", "Workspace/Core", -1 },
        { 9, "Budget", "Folder/Finance/2026", 1 },
        { 10, "工作计划", "文件夹/2026", -1 },
        { 11, "季度工作总结与计划", "文件夹/2026", 3 },
        { 12, "个人日记", "文件夹/工作计划归档", -1 },
        { 13, "架构设计", "文件夹/研发", -1 },
        { 14, "\xEF\xBC\xA1\xEF\xBC\xB0\xEF\xBC\xA9 Fullwidth", "Folder/Unicode", -1 }, // ＡＰＩ Fullwidth
        { 15, "\xC3\x9C" "berblick", "Folder/Latin1", -1 },                               // Überblick
        { 16, "\xCE\xA9" "mega", "Folder/Greek", -1 },                                    // Ωmega
        { 17, "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82", "Folder/Cyrillic", -1 }, // Привет
        // Tie-breaker cases: same score, different title length / order / pathId
        { 22, "Spec", "Folder/B", -1 },
        { 21, "Spec", "Folder/A", -1 },
        { 23, "SpecA", "Folder/A", -1 },
        { 24, "SpecB", "Folder/A", -1 },
    };

    auto prepared = QuickSwitchMatcher::PrepareQuickSwitchCandidates(candidates);

    const std::vector<std::string> queries = {
        "",
        "   \t\r\n  ",
        "\xE3\x80\x80  \xE3\x80\x80", // fullwidth ideographic spaces
        "api",
        "API",
        "case",
        "cCP",
        "2026/bud",
        "工作计划",
        "工划",
        "研发/架构",
        "\xEF\xBD\x81\xEF\xBD\x90\xEF\xBD\x89", // fullwidth lowercase ａｐｉ
        "\xC3\xBC" "ber",                        // über
        "\xCF\x89" "mega",                       // ωmega
        "\xD0\xBF\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82", // привет
        "spec",
        "zzzzzz-no-match",
    };

    // Snapshot baseline vector-overload results for every query
    std::vector<std::vector<QuickSwitchMatch>> expectedResults;
    expectedResults.reserve(queries.size());
    for (const auto& q : queries) {
        auto expected = QuickSwitchMatcher::FilterQuickSwitchCandidates(candidates, q);
        auto actual = QuickSwitchMatcher::FilterQuickSwitchCandidates(prepared, q);
        AssertMatchesEqual(expected, actual);
        expectedResults.push_back(std::move(expected));
    }

    // camelCase boundary should rank "camelCaseParser" ahead of "camelcaseparser" for "case"
    auto camelMatches = QuickSwitchMatcher::FilterQuickSwitchCandidates(prepared, "case");
    assert(camelMatches.size() >= 2);
    assert(candidates[camelMatches[0].index].pathId == 7);
    assert(candidates[camelMatches[1].index].pathId == 8);
    assert(camelMatches[0].score > camelMatches[1].score);

    // Empty and whitespace-only queries return the pre-sorted emptyQueryMatches verbatim
    AssertMatchesEqual(prepared.emptyQueryMatches, QuickSwitchMatcher::FilterQuickSwitchCandidates(prepared, ""));
    AssertMatchesEqual(prepared.emptyQueryMatches, QuickSwitchMatcher::FilterQuickSwitchCandidates(prepared, "   \t "));
    AssertMatchesEqual(prepared.emptyQueryMatches, QuickSwitchMatcher::FilterQuickSwitchCandidates(prepared, "\xE3\x80\x80"));

    // Destroying the source UTF-8 candidates vector proves repeated keystrokes
    // operate solely on pre-decoded buffers with zero candidate UTF-8 decoding.
    candidates.clear();
    candidates.shrink_to_fit();
    for (size_t i = 0; i < queries.size(); ++i) {
        auto actual = QuickSwitchMatcher::FilterQuickSwitchCandidates(prepared, queries[i]);
        AssertMatchesEqual(expectedResults[i], actual);
    }

    // Empty prepared index
    std::vector<QuickSwitchCandidate> emptyCandidates;
    auto emptyPrepared = QuickSwitchMatcher::PrepareQuickSwitchCandidates(emptyCandidates);
    assert(emptyPrepared.candidates.empty());
    assert(emptyPrepared.emptyQueryMatches.empty());
    assert(QuickSwitchMatcher::FilterQuickSwitchCandidates(emptyPrepared, "").empty());
    assert(QuickSwitchMatcher::FilterQuickSwitchCandidates(emptyPrepared, "abc").empty());
}

void TestPreparedIndexReplacementAndProgressivePrefixQueries() {
    // Simulate WikiLinkPopup lifecycle: SetEntries builds PreparedIndex once,
    // followed by sequential progressive prefix keystrokes, then re-opening with
    // replaced entries (including a smaller list and an empty list).
    std::vector<QuickSwitchCandidate> initialEntries = {
        { 1, "API Design", "Docs/Backend", 1 },
        { 2, "API Reference", "Docs/Backend", 0 },
        { 3, "Application Guide", "Docs/Frontend", -1 },
        { 4, "工作计划", "文件夹/2026", 2 },
        { 5, "工作总结", "文件夹/2026", -1 },
    };

    QuickSwitchMatcher::PreparedIndex prepared =
        QuickSwitchMatcher::PrepareQuickSwitchCandidates(initialEntries);

    const std::vector<std::string> initialPrefixes = {
        "", "a", "ap", "api", "api ", "api r", "api ref",
        "工", "工作", "工作计", "工作计划", "zzzz",
    };
    for (const auto& q : initialPrefixes) {
        auto expected = QuickSwitchMatcher::FilterQuickSwitchCandidates(initialEntries, q);
        auto actual = QuickSwitchMatcher::FilterQuickSwitchCandidates(prepared, q);
        AssertMatchesEqual(expected, actual);
        for (const auto& m : actual) {
            assert(m.index < initialEntries.size());
        }
    }

    // Replace entries with a smaller, modified set (simulating popup close/re-open)
    std::vector<QuickSwitchCandidate> replacedEntries = {
        { 10, "Release Notes", "Docs/Releases", 0 },
        { 11, "API Changelog", "Docs/Releases", -1 },
        { 12, "架构设计", "文件夹/研发", 1 },
    };
    prepared = QuickSwitchMatcher::PrepareQuickSwitchCandidates(replacedEntries);

    const std::vector<std::string> replacedPrefixes = {
        "", "a", "ap", "api", "api c", "rel", "架", "架构", "工作计划",
    };
    for (const auto& q : replacedPrefixes) {
        auto expected = QuickSwitchMatcher::FilterQuickSwitchCandidates(replacedEntries, q);
        auto actual = QuickSwitchMatcher::FilterQuickSwitchCandidates(prepared, q);
        AssertMatchesEqual(expected, actual);
        for (const auto& m : actual) {
            assert(m.index < replacedEntries.size());
        }
    }
    // Stale entry from initialEntries ("API Reference") must not match after replacement
    assert(QuickSwitchMatcher::FilterQuickSwitchCandidates(prepared, "API Reference").empty());
    // Replaced entry ("API Changelog") must match cleanly
    auto apiMatches = QuickSwitchMatcher::FilterQuickSwitchCandidates(prepared, "api");
    assert(apiMatches.size() == 1);
    assert(replacedEntries[apiMatches[0].index].pathId == 11);

    // Replace entries with an empty set
    std::vector<QuickSwitchCandidate> emptyEntries;
    prepared = QuickSwitchMatcher::PrepareQuickSwitchCandidates(emptyEntries);
    assert(prepared.candidates.empty());
    assert(prepared.emptyQueryMatches.empty());
    assert(QuickSwitchMatcher::FilterQuickSwitchCandidates(prepared, "").empty());
    assert(QuickSwitchMatcher::FilterQuickSwitchCandidates(prepared, "api").empty());
}

} // namespace

int main() {
    TestEmptyQueryRecentOrdering();
    TestCaseInsensitiveAsciiAndRanking();
    TestCjkTitleAndSubsequenceMatching();
    TestBreadcrumbAndCrossSegmentMatching();
    TestZeroMatchesAndEmptyInput();
    TestRecentTieBreakerOnEqualScores();
    TestPreparedIndexParityAcrossQueries();
    TestPreparedIndexReplacementAndProgressivePrefixQueries();
    std::cout << "All QuickSwitchMatcher tests passed!\n";
    return 0;
}
