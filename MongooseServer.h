#pragma once
#include <mongoose.h>
#include "HttpServerGuard.h"
#include <thread>
#include <atomic>
#include <future>
#include <string>
#include <string_view>
#include <vector>
#include <mutex>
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
    int statusCode = 200;
};

class MongooseServer{
public:
    MongooseServer(MainFrame* mainFrame);
    ~MongooseServer();

    void SendResponse(uint64_t requestId, const std::string& json, int statusCode = 200);
    bool Start(int port, const wxString& html);
    void Stop();
    bool IsRunning() const{ return m_running; }
    int GetPort() const{ return m_port; }

private:
    void Run(std::string address, std::promise<bool> startPromise);
    HttpServerGuard::SessionTable<struct mg_connection*> m_sessionTable; // ID -> 连接映射

    std::vector<NoteResponse> m_responseQueue;                 // 待发送响应队列
    std::mutex m_responseMutex;
    std::mutex m_wakeupMutex;
    bool m_wakeupEnabled = false;
    unsigned long m_listenerConnId = 0;
    void WakePollLoop();
    static void EventHandler(struct mg_connection* c, int ev, void* ev_data);
    int m_port = 8080;
    wxString m_htmlContent;
    struct mg_mgr m_mgr{};
    std::thread m_thread;
    std::atomic<bool> m_running{ false };
    MainFrame* m_mainFrame;
};