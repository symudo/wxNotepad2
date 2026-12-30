#pragma once
#include "mongoose.h"
#include <thread>
#include <atomic>
#include <cstdint>
#include <future>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <functional>
class MainFrame;
struct NoteTask{
    uint64_t requestId;  
    wxString action;
    wxString url;
    wxString title;
    wxString content;
};

struct NoteResponse{
    uint64_t requestId;
    std::string jsonData;
};

class MongooseServer{
public:
    MongooseServer(MainFrame* mainFrame);
    ~MongooseServer();

    void SendResponse(uint64_t requestId, const std::string& json);
    bool Start(int port, const wxString& html);
    void Stop();
    bool IsRunning() const{ return m_running; }

private:
    void Run(std::string address, std::promise<bool> startPromise);
    uint64_t m_nextRequestId = 1;
    std::unordered_map<uint64_t, struct mg_connection*> m_sessions; // ID -> 连接映射
    std::mutex m_sessionMutex;                                 // 保护映射表

    std::vector<NoteResponse> m_responseQueue;                 // 待发送响应队列
    std::mutex m_responseMutex;

    static constexpr uintptr_t kInvalidWakeSocket = ~static_cast<uintptr_t>(0);
    std::mutex m_wakeMutex;
    uintptr_t m_wakeSendSock = kInvalidWakeSocket;
    uint16_t m_wakePort = 0;                                   // 网络字节序
    std::atomic<bool> m_wakeupPending{ false };
    void WakePoll(bool force = false);
    void CloseWakeupSocket();
    static void WakeupEventHandler(struct mg_connection* c, int ev, void* ev_data);

    static void EventHandler(struct mg_connection* c, int ev, void* ev_data);
    bool IsAllowedOrigin(std::string_view origin) const;
    int m_port = 8080;
    wxString m_htmlContent;
    struct mg_mgr m_mgr{};
    std::thread m_thread;
    std::atomic<bool> m_running{ false };
    std::function<void(const std::string&)> m_onMessage;
    MainFrame* m_mainFrame;
    std::string m_host_127;
    std::string m_host_local;
    std::string m_origin_127;
    std::string m_origin_local;
};