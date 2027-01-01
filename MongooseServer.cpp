#include "pch.h"
#include "MongooseServer.h"
#include "events.h"
#include "mainFrame.h"
#include "App.h"
#include <algorithm>

namespace {
std::string_view ToStringView(struct mg_str s) noexcept {
    return std::string_view(s.buf ? s.buf : "", s.len);
}

std::string_view ToStringView(const struct mg_str* s) noexcept {
    if (!s) {
        return {};
    }
    return ToStringView(*s);
}
} // namespace

MongooseServer::MongooseServer(MainFrame* mainFrame) :m_mainFrame(mainFrame) {
}

MongooseServer::~MongooseServer() {
    Stop();
}

void MongooseServer::WakePollLoop() {
    std::lock_guard<std::mutex> lock(m_wakeupMutex);
    if (m_wakeupEnabled && m_listenerConnId != 0) {
        static constexpr char kWakeSignal = 1;
        mg_wakeup(&m_mgr, m_listenerConnId, &kWakeSignal, sizeof(kWakeSignal));
    }
}

void MongooseServer::SendResponse(uint64_t requestId, const std::string& json, int statusCode) {
    {
        std::lock_guard<std::mutex> lock(m_responseMutex);
        m_responseQueue.push_back({ requestId, json, statusCode });
    }
    WakePollLoop();
}

bool MongooseServer::Start(int port, const wxString& html) {
    if (m_running) return false;
    if (m_thread.joinable()) {
        m_thread.join();
    }
    m_port = port;
    m_htmlContent = html;
    m_running = true;

    const std::string listenAddress = "127.0.0.1:" + std::to_string(m_port);

    std::promise<bool> startPromise;
    std::future<bool> startFuture = startPromise.get_future();
    m_thread = std::thread(&MongooseServer::Run, this, listenAddress, std::move(startPromise));

    bool started = startFuture.get();
    if (!started) {
        m_running = false;
        if (m_thread.joinable()) {
            m_thread.join();
        }
    }
    return started;
}

void MongooseServer::Stop() {
    m_running = false;
    WakePollLoop();

    if (m_thread.joinable()) {
        m_thread.join();
    }
    m_sessionTable.Clear();
    {
        std::lock_guard<std::mutex> lock(m_responseMutex);
        m_responseQueue.clear();
    }
}

void MongooseServer::Run(std::string address, std::promise<bool> startPromise) {
    mg_mgr_init(&m_mgr);
    const bool wakeupReady = mg_wakeup_init(&m_mgr);
    //尝试监听
    struct mg_connection* fn_conn = mg_http_listen(&m_mgr, address.c_str(), EventHandler, this);

    if (fn_conn == NULL) {
        m_running = false;
        mg_mgr_free(&m_mgr);
        startPromise.set_value(false);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(m_wakeupMutex);
        m_wakeupEnabled = wakeupReady;
        m_listenerConnId = fn_conn->id;
    }
    startPromise.set_value(true);

    while (m_running) {
        mg_mgr_poll(&m_mgr, 100); // 每 100 毫秒检查一次网络事件（mg_wakeup 失败时作为安全兜底）
        if (!m_running) break;
        // 处理待发送队列
        std::vector<NoteResponse> toSend;
        {
            std::lock_guard<std::mutex> lock(m_responseMutex);
            if (!m_responseQueue.empty()) toSend.swap(m_responseQueue);
        }

        for (const auto& res : toSend) {
            // 根据 ID 找连接并在持锁区内移除，避免持锁调 mg_http_reply 触发 MG_EV_ERROR 重入死锁
            struct mg_connection* c = m_sessionTable.Pop(res.requestId);
            if (c) {
                mg_http_reply(c, res.statusCode,
                    "Content-Type: application/json; charset=utf-8\r\n",
                    "%s", res.jsonData.c_str());
            }
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_wakeupMutex);
        m_wakeupEnabled = false;
        m_listenerConnId = 0;
    }
    mg_mgr_free(&m_mgr);
}
/*
    HTTP POST请求：Query储存请求类型和参数，Body储存笔记内容
    1.获取存在笔记: action=get_by_url,url=...,Body=NULL
    2.储存关联笔记: action=save_by_url,url=...,title=...,Body=TEXT
    3.追加到指定笔记:action=append_to_note,title=...,Body=TEXT
*/
void MongooseServer::EventHandler(struct mg_connection* c, int ev, void* ev_data) {
    MongooseServer* self = static_cast<MongooseServer*>(c->fn_data);

    switch (ev) {
    case MG_EV_HTTP_MSG:
    {
        struct mg_http_message* hm = (struct mg_http_message*)ev_data;
        struct mg_str* hostHeader = mg_http_get_header(hm, "Host");
        struct mg_str* originHeader = mg_http_get_header(hm, "Origin");
        struct mg_str* tokenHeader = mg_http_get_header(hm, "X-Notepad-Token");

        std::string expectedTokenStr;
        char action[32] = { 0 };
        bool hasAction = false;
        if (mg_strcmp(hm->method, mg_str("POST")) == 0) {
            if (auto* app = GetMyAppInstance()) {
                const auto expectedUtf8 = app->GetToken().ToUTF8();
                if (expectedUtf8.data()) {
                    expectedTokenStr.assign(expectedUtf8.data(), expectedUtf8.length());
                }
            }
            hasAction = (mg_http_get_var(&hm->query, "action", action, sizeof(action)) > 0);
        }

        HttpServerGuard::HttpRequestContext req;
        req.port = self->m_port;
        req.method = ToStringView(hm->method);
        req.uri = ToStringView(hm->uri);
        req.hasHost = (hostHeader != nullptr);
        req.host = ToStringView(hostHeader);
        req.hasOrigin = (originHeader != nullptr);
        req.origin = ToStringView(originHeader);
        req.hasToken = (tokenHeader != nullptr);
        req.token = ToStringView(tokenHeader);
        req.expectedToken = expectedTokenStr;
        req.hasAction = hasAction;
        req.serverReady = (self->m_mainFrame != nullptr && self->m_running.load());

        const HttpServerGuard::GuardDecision decision = HttpServerGuard::EvaluateRequest(req);
        if (decision.kind == HttpServerGuard::GuardDecisionKind::Reply) {
            mg_http_reply(c, decision.statusCode, decision.headers,
                "%.*s", static_cast<int>(decision.body.size()), decision.body.data());
            return;
        }
        if (decision.kind == HttpServerGuard::GuardDecisionKind::ServeIndex) {
            mg_http_reply(c, decision.statusCode, decision.headers,
                "%s", self->m_htmlContent.ToUTF8().data());
            return;
        }

        // 生成唯一 ID 并建立映射
        const uint64_t rid = self->m_sessionTable.Register(c);

        // 按值封装纯数据任务（避免裸指针队列丢弃泄漏），并按 query 长度动态分配缓冲避免 4096 截断
        NoteTask task;
        task.requestId = rid;
        task.action = wxString::FromUTF8(action);

        std::vector<char> varBuf(hm->query.len + 1, '\0');
        int urlLen = mg_http_get_var(&hm->query, "url", varBuf.data(), varBuf.size());
        if (urlLen > 0) {
            task.url = wxString::FromUTF8(varBuf.data(), static_cast<size_t>(urlLen));
        }

        std::fill(varBuf.begin(), varBuf.end(), '\0');
        int titleLen = mg_http_get_var(&hm->query, "title", varBuf.data(), varBuf.size());
        if (titleLen > 0) {
            task.title = wxString::FromUTF8(varBuf.data(), static_cast<size_t>(titleLen));
        }

        if (hm->body.len > 0) {
            task.content = wxString::FromUTF8(hm->body.buf, hm->body.len);
        }

        wxThreadEvent* evt = new wxThreadEvent(wxEVT_THREAD, EVT_HTTP_REQUEST);
        evt->SetPayload<NoteTask>(task);
        wxQueueEvent(self->m_mainFrame, evt);
        break;
    }

    case MG_EV_CLOSE:
    case MG_EV_ERROR:
    {
        // 遍历清理该连接关联的全部未完成请求，防止 Keep-Alive 多请求覆盖导致残留悬空连接指针 UAF
        self->m_sessionTable.EraseByConnection(c);
        break;
    }
    default:
        break;
    }
}