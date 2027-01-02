#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

namespace HttpServerGuard {

inline bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') {
            ca = static_cast<unsigned char>(ca - 'A' + 'a');
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = static_cast<unsigned char>(cb - 'A' + 'a');
        }
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

inline bool StartsWithIgnoreCaseAscii(std::string_view s, std::string_view prefix) noexcept {
    if (s.size() < prefix.size()) {
        return false;
    }
    return EqualsIgnoreCaseAscii(s.substr(0, prefix.size()), prefix);
}

inline bool IsAllowedHost(std::string_view host, int port) {
    if (port <= 0 || port > 65535 || host.empty()) {
        return false;
    }
    const std::string portStr = std::to_string(port);
    const std::string host127 = "127.0.0.1:" + portStr;
    const std::string hostLocal = "localhost:" + portStr;
    return host == host127 || host == hostLocal;
}

inline bool IsAllowedOrigin(std::string_view origin, int port) {
    if (port <= 0 || port > 65535 || origin.empty()) {
        return false;
    }
    const std::string portStr = std::to_string(port);
    const std::string origin127 = "http://127.0.0.1:" + portStr;
    const std::string originLocal = "http://localhost:" + portStr;
    if (EqualsIgnoreCaseAscii(origin, origin127) ||
        EqualsIgnoreCaseAscii(origin, originLocal)) {
        return true;
    }
    constexpr std::string_view kChromeExt = "chrome-extension://";
    constexpr std::string_view kMozExt = "moz-extension://";
    if ((StartsWithIgnoreCaseAscii(origin, kChromeExt) && origin.size() > kChromeExt.size()) ||
        (StartsWithIgnoreCaseAscii(origin, kMozExt) && origin.size() > kMozExt.size())) {
        return true;
    }
    return false;
}

inline bool IsValidToken(std::string_view receivedToken, std::string_view expectedToken) noexcept {
    return !receivedToken.empty() && !expectedToken.empty() && receivedToken == expectedToken;
}

struct HttpRequestContext {
    int port = 8080;
    std::string_view method;
    std::string_view uri;
    bool hasHost = false;
    std::string_view host;
    bool hasOrigin = false;
    std::string_view origin;
    bool hasToken = false;
    std::string_view token;
    std::string_view expectedToken;
    bool hasAction = false;
    bool serverReady = true;
};

enum class GuardDecisionKind {
    Reply,
    ServeIndex,
    DispatchAction,
};

struct GuardDecision {
    GuardDecisionKind kind = GuardDecisionKind::Reply;
    int statusCode = 200;
    const char* headers = "";
    std::string_view body;
};

inline GuardDecision EvaluateRequest(const HttpRequestContext& req) {
    if (!req.hasHost || !IsAllowedHost(req.host, req.port)) {
        return GuardDecision{
            GuardDecisionKind::Reply,
            403,
            "",
            "Forbidden: Localhost Only",
        };
    }

    if (req.method == "OPTIONS") {
        return GuardDecision{
            GuardDecisionKind::Reply,
            403,
            "",
            "Forbidden: CORS Preflight Not Allowed",
        };
    }

    if (req.hasOrigin && !IsAllowedOrigin(req.origin, req.port)) {
        return GuardDecision{
            GuardDecisionKind::Reply,
            403,
            "",
            "Forbidden: Cross-Origin Request Not Allowed",
        };
    }

    if (req.method == "GET") {
        if (req.uri == "/") {
            return GuardDecision{
                GuardDecisionKind::ServeIndex,
                200,
                "Content-Type: text/html; charset=utf-8\r\n",
                "",
            };
        }
        return GuardDecision{
            GuardDecisionKind::Reply,
            404,
            "",
            "Not Found",
        };
    }

    if (req.method == "POST") {
        if (req.uri != "/api") {
            return GuardDecision{
                GuardDecisionKind::Reply,
                404,
                "",
                "Not Found",
            };
        }

        if (!req.hasToken || !IsValidToken(req.token, req.expectedToken)) {
            return GuardDecision{
                GuardDecisionKind::Reply,
                401,
                "Content-Type: application/json\r\n",
                "{\"status\":\"error\",\"message\":\"Unauthorized: Invalid Token\"}",
            };
        }

        if (!req.hasAction) {
            return GuardDecision{
                GuardDecisionKind::Reply,
                200,
                "Content-Type: application/json\r\n",
                "{\"status\":\"online\"}",
            };
        }

        if (!req.serverReady) {
            return GuardDecision{
                GuardDecisionKind::Reply,
                503,
                "Content-Type: application/json\r\n",
                "{\"status\":\"error\",\"message\":\"Service Unavailable\"}",
            };
        }

        return GuardDecision{
            GuardDecisionKind::DispatchAction,
            200,
            "",
            "",
        };
    }

    return GuardDecision{
        GuardDecisionKind::Reply,
        405,
        "",
        "Method Not Allowed",
    };
}

template <typename ConnectionPtr = void*>
class SessionTable {
public:
    uint64_t Register(ConnectionPtr conn) {
        std::lock_guard<std::mutex> lock(m_mutex);
        const uint64_t rid = m_nextRequestId++;
        m_sessions[rid] = conn;
        return rid;
    }

    ConnectionPtr Pop(uint64_t requestId) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_sessions.find(requestId);
        if (it == m_sessions.end()) {
            return nullptr;
        }
        ConnectionPtr conn = it->second;
        m_sessions.erase(it);
        return conn;
    }

    size_t EraseByConnection(ConnectionPtr conn) {
        std::lock_guard<std::mutex> lock(m_mutex);
        size_t removed = 0;
        for (auto it = m_sessions.begin(); it != m_sessions.end(); ) {
            if (it->second == conn) {
                it = m_sessions.erase(it);
                ++removed;
            } else {
                ++it;
            }
        }
        return removed;
    }

    void Clear() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_sessions.clear();
    }

    size_t Size() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_sessions.size();
    }

private:
    mutable std::mutex m_mutex;
    uint64_t m_nextRequestId = 1;
    std::unordered_map<uint64_t, ConnectionPtr> m_sessions;
};

} // namespace HttpServerGuard
