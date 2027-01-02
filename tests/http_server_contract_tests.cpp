#include "HelperCore.h"
#include "HttpActionContract.h"
#include "HttpServerGuard.h"
#include "SQLdefs.h"
#include "WebClipperQuery.h"

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <sqlite3.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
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

// Minimal RFC 8259 JSON parser (standard C++23, zero external dependencies).
struct JsonValue {
    using Object = std::map<std::string, JsonValue>;
    using Array = std::vector<JsonValue>;
    using Storage = std::variant<std::nullptr_t, bool, int64_t, std::string, Array, Object>;

    Storage data = nullptr;

    bool IsObject() const { return std::holds_alternative<Object>(data); }
    bool IsArray() const { return std::holds_alternative<Array>(data); }
    bool IsString() const { return std::holds_alternative<std::string>(data); }
    bool IsInt() const { return std::holds_alternative<int64_t>(data); }
    bool IsBool() const { return std::holds_alternative<bool>(data); }

    const Object& AsObject() const { return std::get<Object>(data); }
    const Array& AsArray() const { return std::get<Array>(data); }
    const std::string& AsString() const { return std::get<std::string>(data); }
    int64_t AsInt() const { return std::get<int64_t>(data); }
    bool AsBool() const { return std::get<bool>(data); }

    const JsonValue& At(const std::string& key) const {
        const auto& obj = AsObject();
        auto it = obj.find(key);
        if (it == obj.end()) {
            throw std::runtime_error("Missing JSON key: " + key);
        }
        return it->second;
    }

    bool operator==(const JsonValue& other) const {
        return data == other.data;
    }
};

class JsonParser {
public:
    explicit JsonParser(std::string_view input) : m_input(input) {}

    JsonValue Parse() {
        SkipWs();
        JsonValue val = ParseValue();
        SkipWs();
        if (m_pos != m_input.size()) {
            throw std::runtime_error("Trailing characters in JSON");
        }
        return val;
    }

private:
    void SkipWs() {
        while (m_pos < m_input.size() &&
               (m_input[m_pos] == ' ' || m_input[m_pos] == '\t' ||
                m_input[m_pos] == '\r' || m_input[m_pos] == '\n')) {
            ++m_pos;
        }
    }

    char Peek() const {
        if (m_pos >= m_input.size()) {
            throw std::runtime_error("Unexpected end of JSON");
        }
        return m_input[m_pos];
    }

    char Get() {
        char c = Peek();
        ++m_pos;
        return c;
    }

    JsonValue ParseValue() {
        SkipWs();
        char c = Peek();
        if (c == '{') return ParseObject();
        if (c == '[') return ParseArray();
        if (c == '"') return JsonValue{ ParseString() };
        if (c == 't') {
            ConsumeLiteral("true");
            return JsonValue{ true };
        }
        if (c == 'f') {
            ConsumeLiteral("false");
            return JsonValue{ false };
        }
        if (c == 'n') {
            ConsumeLiteral("null");
            return JsonValue{ nullptr };
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return JsonValue{ ParseInt() };
        }
        throw std::runtime_error("Unexpected JSON token");
    }

    void ConsumeLiteral(std::string_view lit) {
        if (m_input.substr(m_pos, lit.size()) != lit) {
            throw std::runtime_error("Invalid JSON literal");
        }
        m_pos += lit.size();
    }

    int64_t ParseInt() {
        bool neg = false;
        if (Peek() == '-') {
            neg = true;
            ++m_pos;
        }
        if (m_pos >= m_input.size() || !std::isdigit(static_cast<unsigned char>(m_input[m_pos]))) {
            throw std::runtime_error("Invalid JSON integer");
        }
        int64_t val = 0;
        while (m_pos < m_input.size() && std::isdigit(static_cast<unsigned char>(m_input[m_pos]))) {
            val = val * 10 + (m_input[m_pos] - '0');
            ++m_pos;
        }
        return neg ? -val : val;
    }

    static uint32_t ParseHexDigit(char c) {
        if (c >= '0' && c <= '9') return static_cast<uint32_t>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<uint32_t>(c - 'a' + 10);
        if (c >= 'A' && c <= 'F') return static_cast<uint32_t>(c - 'A' + 10);
        throw std::runtime_error("Invalid hex digit in \\u escape");
    }

    std::string ParseString() {
        if (Get() != '"') {
            throw std::runtime_error("Expected '\"'");
        }
        std::string out;
        while (true) {
            char c = Get();
            if (c == '"') {
                break;
            }
            if (c == '\\') {
                char esc = Get();
                switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    for (int i = 0; i < 4; ++i) {
                        cp = (cp << 4) | ParseHexDigit(Get());
                    }
                    if (cp < 0x80u) {
                        out.push_back(static_cast<char>(cp));
                    } else if (cp < 0x800u) {
                        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
                        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                    } else {
                        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
                        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                    }
                    break;
                }
                default:
                    throw std::runtime_error("Invalid JSON escape sequence");
                }
            } else {
                out.push_back(c);
            }
        }
        return out;
    }

    JsonValue ParseArray() {
        Get(); // '['
        JsonValue::Array arr;
        SkipWs();
        if (Peek() == ']') {
            Get();
            return JsonValue{ std::move(arr) };
        }
        while (true) {
            arr.push_back(ParseValue());
            SkipWs();
            char c = Get();
            if (c == ']') break;
            if (c != ',') throw std::runtime_error("Expected ',' or ']' in array");
        }
        return JsonValue{ std::move(arr) };
    }

    JsonValue ParseObject() {
        Get(); // '{'
        JsonValue::Object obj;
        SkipWs();
        if (Peek() == '}') {
            Get();
            return JsonValue{ std::move(obj) };
        }
        while (true) {
            SkipWs();
            std::string key = ParseString();
            SkipWs();
            if (Get() != ':') throw std::runtime_error("Expected ':' in object");
            obj.emplace(std::move(key), ParseValue());
            SkipWs();
            char c = Get();
            if (c == '}') break;
            if (c != ',') throw std::runtime_error("Expected ',' or '}' in object");
        }
        return JsonValue{ std::move(obj) };
    }

    std::string_view m_input;
    size_t m_pos = 0;
};

JsonValue ParseJson(std::string_view text) {
    return JsonParser(text).Parse();
}

std::string LoadFixtureText() {
    const std::string path = std::string(WXNOTEPAD2_TESTS_DIR) + "/fixtures/http_api_contract_vectors.json";
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to open fixture file: " + path);
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::wstring Utf8BytesToWideBestEffort(std::string_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (unsigned char ch : s) {
        out.push_back(static_cast<wchar_t>(ch));
    }
    return out;
}

std::string DecisionKindToString(HttpServerGuard::GuardDecisionKind kind) {
    switch (kind) {
    case HttpServerGuard::GuardDecisionKind::Reply:
        return "Reply";
    case HttpServerGuard::GuardDecisionKind::ServeIndex:
        return "ServeIndex";
    case HttpServerGuard::GuardDecisionKind::DispatchAction:
        return "DispatchAction";
    }
    return "Unknown";
}

void TestTokenValidationVectors(const JsonValue& fixture) {
    const auto& vectors = fixture.At("tokenValidation").AsArray();
    EXPECT_TRUE(!vectors.empty());
    for (const auto& entry : vectors) {
        const std::string& token = entry.At("token").AsString();
        const bool expectedValid = entry.At("valid").AsBool();
        EXPECT_EQ(HelperCore::IsValidNetToken(token), expectedValid);
        EXPECT_EQ(HelperCore::IsValidNetToken(Utf8BytesToWideBestEffort(token)), expectedValid);
    }
}

void TestHttpServerGuardVectors(const JsonValue& fixture) {
    const auto& cases = fixture.At("guardCases").AsArray();
    EXPECT_TRUE(!cases.empty());

    for (const auto& tc : cases) {
        HttpServerGuard::HttpRequestContext req;
        req.port = static_cast<int>(tc.At("port").AsInt());
        req.method = tc.At("method").AsString();
        req.uri = tc.At("uri").AsString();
        req.hasHost = tc.At("hasHost").AsBool();
        req.host = tc.At("host").AsString();
        req.hasOrigin = tc.At("hasOrigin").AsBool();
        req.origin = tc.At("origin").AsString();
        req.hasToken = tc.At("hasToken").AsBool();
        req.token = tc.At("token").AsString();
        req.expectedToken = tc.At("expectedToken").AsString();
        req.hasAction = tc.At("hasAction").AsBool();
        req.serverReady = tc.At("serverReady").AsBool();

        const auto decision = HttpServerGuard::EvaluateRequest(req);
        EXPECT_EQ(DecisionKindToString(decision.kind), tc.At("expectedKind").AsString());
        EXPECT_EQ(decision.statusCode, static_cast<int>(tc.At("expectedStatus").AsInt()));
        EXPECT_EQ(std::string(decision.body), tc.At("expectedBody").AsString());
    }

    // Verify invalid ports are always rejected
    EXPECT_FALSE(HttpServerGuard::IsAllowedHost("127.0.0.1:0", 0));
    EXPECT_FALSE(HttpServerGuard::IsAllowedHost("127.0.0.1:-1", -1));
    EXPECT_FALSE(HttpServerGuard::IsAllowedHost("127.0.0.1:70000", 70000));
    EXPECT_FALSE(HttpServerGuard::IsAllowedOrigin("http://127.0.0.1:0", 0));
    EXPECT_FALSE(HttpServerGuard::IsAllowedOrigin("chrome-extension://abc", 0));
    EXPECT_FALSE(HttpServerGuard::IsValidToken("", ""));
    EXPECT_FALSE(HttpServerGuard::IsValidToken("abc", ""));
    EXPECT_FALSE(HttpServerGuard::IsValidToken("", "abc"));
    EXPECT_TRUE(HttpServerGuard::IsValidToken("abc", "abc"));

    // Cross-check probe & unauthorized guard bodies against golden actions
    const auto& actions = fixture.At("actions");
    {
        HttpServerGuard::HttpRequestContext probeReq;
        probeReq.port = static_cast<int>(fixture.At("defaultPort").AsInt());
        probeReq.method = "POST";
        probeReq.uri = "/api";
        probeReq.hasHost = true;
        probeReq.host = "127.0.0.1:8080";
        probeReq.hasToken = true;
        probeReq.token = fixture.At("validToken").AsString();
        probeReq.expectedToken = fixture.At("validToken").AsString();
        probeReq.hasAction = false;
        const auto d = HttpServerGuard::EvaluateRequest(probeReq);
        EXPECT_EQ(d.statusCode, static_cast<int>(actions.At("probe").At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(d.body), actions.At("probe").At("response"));
    }
    {
        HttpServerGuard::HttpRequestContext unauthReq;
        unauthReq.port = static_cast<int>(fixture.At("defaultPort").AsInt());
        unauthReq.method = "POST";
        unauthReq.uri = "/api";
        unauthReq.hasHost = true;
        unauthReq.host = "127.0.0.1:8080";
        unauthReq.hasToken = true;
        unauthReq.token = "bad-token";
        unauthReq.expectedToken = fixture.At("validToken").AsString();
        const auto d = HttpServerGuard::EvaluateRequest(unauthReq);
        EXPECT_EQ(d.statusCode, static_cast<int>(actions.At("unauthorized").At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(d.body), actions.At("unauthorized").At("response"));
    }
}

void TestSessionTableKeepAliveCleanup() {
    struct FakeConn { int id; };
    FakeConn connA{ 1 };
    FakeConn connB{ 2 };

    HttpServerGuard::SessionTable<FakeConn*> table;
    EXPECT_EQ(table.Size(), 0u);

    // Keep-Alive: multiple concurrent requests bound to the same connection pointer
    const uint64_t r1 = table.Register(&connA);
    const uint64_t r2 = table.Register(&connA);
    const uint64_t r3 = table.Register(&connB);
    const uint64_t r4 = table.Register(&connA);
    const uint64_t r5 = table.Register(&connB);

    EXPECT_TRUE(r1 < r2 && r2 < r3 && r3 < r4 && r4 < r5);
    EXPECT_EQ(table.Size(), 5u);

    // Popping a session before reply removes it atomically (second Pop returns nullptr)
    EXPECT_EQ(table.Pop(r1), &connA);
    EXPECT_EQ(table.Pop(r1), static_cast<FakeConn*>(nullptr));
    EXPECT_EQ(table.Size(), 4u);

    // Closing connA (MG_EV_CLOSE / MG_EV_ERROR) erases ALL pending requests bound to connA
    const size_t removedA = table.EraseByConnection(&connA);
    EXPECT_EQ(removedA, 2u);
    EXPECT_EQ(table.Size(), 2u);
    EXPECT_EQ(table.Pop(r2), static_cast<FakeConn*>(nullptr));
    EXPECT_EQ(table.Pop(r4), static_cast<FakeConn*>(nullptr));

    // Requests bound to connB remain intact
    EXPECT_EQ(table.Pop(r3), &connB);
    EXPECT_EQ(table.Size(), 1u);

    // Clear removes everything remaining
    table.Clear();
    EXPECT_EQ(table.Size(), 0u);
    EXPECT_EQ(table.Pop(r5), static_cast<FakeConn*>(nullptr));
}

void TestHttpActionContractVectors(const JsonValue& fixture) {
    const auto& actions = fixture.At("actions");

    EXPECT_EQ(HttpActionContract::ParseAction("get_by_url"), HttpActionContract::HttpActionKind::GetByUrl);
    EXPECT_EQ(HttpActionContract::ParseAction("save_by_url"), HttpActionContract::HttpActionKind::SaveByUrl);
    EXPECT_EQ(HttpActionContract::ParseAction("append_to_note"), HttpActionContract::HttpActionKind::AppendToNote);
    EXPECT_EQ(HttpActionContract::ParseAction("does_not_exist"), HttpActionContract::HttpActionKind::Unknown);
    EXPECT_EQ(HttpActionContract::ParseAction(""), HttpActionContract::HttpActionKind::Unknown);

    // get_by_url 200 "ok"
    {
        const auto& vec = actions.At("get_by_url_ok");
        const auto& expectedObj = vec.At("response");
        const auto res = HttpActionContract::FormatGetByUrlResponse(
            true, false,
            expectedObj.At("title").AsString(),
            expectedObj.At("content").AsString(),
            "");
        EXPECT_EQ(res.statusCode, static_cast<int>(vec.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(res.jsonBody), expectedObj);
    }

    // get_by_url 404
    {
        const auto& vec = actions.At("get_by_url_not_found");
        const auto& expectedObj = vec.At("response");
        const auto res = HttpActionContract::FormatGetByUrlResponse(
            false, false, "", "", expectedObj.At("message").AsString());
        EXPECT_EQ(res.statusCode, static_cast<int>(vec.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(res.jsonBody), expectedObj);
    }

    // get_by_url 500
    {
        const auto& vec = actions.At("get_by_url_db_error");
        const auto& expectedObj = vec.At("response");
        const auto res = HttpActionContract::FormatGetByUrlResponse(
            false, true, "", "", expectedObj.At("message").AsString());
        EXPECT_EQ(res.statusCode, static_cast<int>(vec.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(res.jsonBody), expectedObj);
    }

    // save_by_url 200 / 500 / 503
    {
        const auto& vecOk = actions.At("save_by_url_success");
        const auto resOk = HttpActionContract::FormatSaveByUrlResponse(HttpActionContract::SaveNoteOutcome::Saved);
        EXPECT_EQ(resOk.statusCode, static_cast<int>(vecOk.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(resOk.jsonBody), vecOk.At("response"));

        const auto& vecErr = actions.At("save_by_url_db_error");
        const auto resErr = HttpActionContract::FormatSaveByUrlResponse(HttpActionContract::SaveNoteOutcome::DatabaseError);
        EXPECT_EQ(resErr.statusCode, static_cast<int>(vecErr.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(resErr.jsonBody), vecErr.At("response"));

        const auto& vecUnavail = actions.At("save_by_url_tree_unavailable");
        const auto resUnavail = HttpActionContract::FormatSaveByUrlResponse(HttpActionContract::SaveNoteOutcome::TreeUnavailable);
        EXPECT_EQ(resUnavail.statusCode, static_cast<int>(vecUnavail.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(resUnavail.jsonBody), vecUnavail.At("response"));
    }

    // append_to_note 200 / 409 / 503
    {
        const auto& vecOk = actions.At("append_to_note_success");
        const auto resOk = HttpActionContract::FormatAppendToNoteResponse(HttpActionContract::AppendNoteOutcome::Appended);
        EXPECT_EQ(resOk.statusCode, static_cast<int>(vecOk.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(resOk.jsonBody), vecOk.At("response"));

        const auto& vecTarget = actions.At("append_to_note_target_unavailable");
        const auto resTarget = HttpActionContract::FormatAppendToNoteResponse(HttpActionContract::AppendNoteOutcome::TargetNoteUnavailable);
        EXPECT_EQ(resTarget.statusCode, static_cast<int>(vecTarget.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(resTarget.jsonBody), vecTarget.At("response"));

        const auto& vecMismatch = actions.At("append_to_note_mismatch");
        const auto resMismatch = HttpActionContract::FormatAppendToNoteResponse(HttpActionContract::AppendNoteOutcome::TargetNoteMismatch);
        EXPECT_EQ(resMismatch.statusCode, static_cast<int>(vecMismatch.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(resMismatch.jsonBody), vecMismatch.At("response"));

        const auto& vecEditor = actions.At("append_to_note_editor_unavailable");
        const auto resEditor = HttpActionContract::FormatAppendToNoteResponse(HttpActionContract::AppendNoteOutcome::EditorUnavailable);
        EXPECT_EQ(resEditor.statusCode, static_cast<int>(vecEditor.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(resEditor.jsonBody), vecEditor.At("response"));
    }

    // unknown action 400
    {
        const auto& vec = actions.At("unknown_action");
        const auto res = HttpActionContract::FormatUnknownActionResponse();
        EXPECT_EQ(res.statusCode, static_cast<int>(vec.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(res.jsonBody), vec.At("response"));
    }

    // Control characters and embedded NUL escaping produces valid JSON
    {
        const std::string ctrlTitle("A\0B\tC\r\nD\x1f", 10);
        const auto res = HttpActionContract::FormatGetByUrlResponse(true, false, ctrlTitle, "body", "");
        const JsonValue parsed = ParseJson(res.jsonBody);
        EXPECT_EQ(parsed.At("status").AsString(), std::string("ok"));
        EXPECT_EQ(parsed.At("title").AsString(), ctrlTitle);
    }
}

void TestQueryNoteByUrlEndToEnd(const JsonValue& fixture) {
    const auto& actions = fixture.At("actions");

    // 500 when DB is null
    {
        const auto lookup = QueryNoteByUrl(nullptr, "https://example.com/db-error");
        const auto res = HttpActionContract::FormatGetByUrlResponse(
            lookup.found, lookup.error, lookup.title, lookup.content, lookup.message);
        const auto& vec = actions.At("get_by_url_db_error");
        EXPECT_EQ(res.statusCode, static_cast<int>(vec.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(res.jsonBody), vec.At("response"));
    }

    sqlite3* db = nullptr;
    EXPECT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
    if (!db) return;

    const char* setupSql =
        SQLITE_CREATE_TABLE_PATHS
        SQLITE_CREATE_TABLE_NOTES
        SQLITE_NOTES_ADD_URL;
    EXPECT_EQ(sqlite3_exec(db, setupSql, nullptr, nullptr, nullptr), SQLITE_OK);

    const auto& okVec = actions.At("get_by_url_ok");
    const std::string& url = okVec.At("url").AsString();
    const std::string& title = okVec.At("response").At("title").AsString();
    const std::string& content = okVec.At("response").At("content").AsString();

    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(
        db,
        "INSERT INTO PATHS (ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) "
        "VALUES (1, ?, -2, 0, 0, 0, -1, 0);",
        -1, &stmt, nullptr);
    sqlite3_bind_text(stmt, 1, title.data(), static_cast<int>(title.size()), SQLITE_TRANSIENT);
    EXPECT_EQ(sqlite3_step(stmt), SQLITE_DONE);
    sqlite3_finalize(stmt);

    sqlite3_prepare_v2(
        db,
        "INSERT INTO NOTES (PATH_ID, CONTENT, URL) VALUES (1, ?, ?);",
        -1, &stmt, nullptr);
    sqlite3_bind_text(stmt, 1, content.data(), static_cast<int>(content.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, url.data(), static_cast<int>(url.size()), SQLITE_TRANSIENT);
    EXPECT_EQ(sqlite3_step(stmt), SQLITE_DONE);
    sqlite3_finalize(stmt);

    // 200 hit
    {
        const auto lookup = QueryNoteByUrl(db, url);
        const auto res = HttpActionContract::FormatGetByUrlResponse(
            lookup.found, lookup.error, lookup.title, lookup.content, lookup.message);
        EXPECT_EQ(res.statusCode, static_cast<int>(okVec.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(res.jsonBody), okVec.At("response"));
    }

    // 404 miss
    {
        const auto& missVec = actions.At("get_by_url_not_found");
        const auto lookup = QueryNoteByUrl(db, missVec.At("url").AsString());
        const auto res = HttpActionContract::FormatGetByUrlResponse(
            lookup.found, lookup.error, lookup.title, lookup.content, lookup.message);
        EXPECT_EQ(res.statusCode, static_cast<int>(missVec.At("statusCode").AsInt()));
        EXPECT_EQ(ParseJson(res.jsonBody), missVec.At("response"));
    }

    sqlite3_close(db);
}

} // namespace

int main() {
    try {
        const JsonValue fixture = ParseJson(LoadFixtureText());
        TestTokenValidationVectors(fixture);
        TestHttpServerGuardVectors(fixture);
        TestSessionTableKeepAliveCleanup();
        TestHttpActionContractVectors(fixture);
        TestQueryNoteByUrlEndToEnd(fixture);
    } catch (const std::exception& ex) {
        std::cerr << "[FATAL] Unhandled exception: " << ex.what() << "\n";
        return EXIT_FAILURE;
    }

    if (g_failures > 0) {
        std::cerr << g_failures << " test failure(s).\n";
        return EXIT_FAILURE;
    }
    std::cout << "All http_server_contract_tests passed!\n";
    return EXIT_SUCCESS;
}
