#include "pch.h"
#include "mainFrame.h"
#include "App.h"
#include "Helper.h"
#include "HttpAppendGuard.h"
#include "MongooseServer.h"
#include "MyTreeCtrl.h"
#include "WebClipperQuery.h"

#include <picojson/picojson.h>

bool MainFrame::IsNetServerRunning() const {
    return m_enableNetServer && m_server && m_server->IsRunning();
}

void MainFrame::SyncNetServerMenuCheck() {
    if (wxMenuBar* mb = GetMenuBar()) {
        mb->Check(MENU_NET_SERVER, m_enableNetServer);
    }
}

void MainFrame::PersistNetServerEnabled(bool enabled) {
    auto app = GetMyAppInstance();
    app->SetEnableNetServer(enabled);
    wxFileConfig config{ wxEmptyString, wxEmptyString, app->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };
    config.Write("Network/EnableServer", enabled);
    config.Flush();
    SyncNetServerMenuCheck();
}

void MainFrame::OpenWebClipperSetupPage(wxWindow* dialogParent) {
    wxWindow* parent = dialogParent ? dialogParent : this;
    if (!IsNetServerRunning()) {
        int answer = wxMessageBox(
            L"本地网络服务当前未启动，是否立即启动并打开配置页面？",
            L"网络服务未启动",
            wxYES_NO | wxICON_QUESTION,
            parent);
        if (answer != wxYES) {
            return;
        }
        m_enableNetServer = StartServer(true);
        PersistNetServerEnabled(m_enableNetServer);
        if (!m_enableNetServer) {
            return;
        }
    }
    int port = GetMyAppInstance()->GetPort();
    wxLaunchDefaultBrowser(wxString::Format("http://localhost:%d", port));
}

bool MainFrame::RestartServer(int fallbackPort, const wxString& fallbackToken) {
    const bool wasRunning = IsNetServerRunning();
    auto app = GetMyAppInstance();
    const int restorePort = (fallbackPort > 0) ? fallbackPort : (m_server ? m_server->GetPort() : app->GetPort());
    const wxString restoreToken = !fallbackToken.IsEmpty() ? fallbackToken : app->GetToken();

    if (wasRunning && m_server) {
        m_server->Stop();
    }

    m_enableNetServer = StartServer(true);
    if (m_enableNetServer) {
        SyncNetServerMenuCheck();
        return true;
    }

    if (wasRunning) {
        app->SetPort(restorePort);
        app->SetToken(restoreToken);
        m_enableNetServer = StartServer(false);
        if (m_enableNetServer) {
            SetStatusText(wxString::Format(L"新端口启动失败，已恢复原网络服务 (127.0.0.1:%d)", restorePort), 0);
            SyncNetServerMenuCheck();
            return false;
        }
    }

    m_enableNetServer = false;
    PersistNetServerEnabled(false);
    return false;
}

static inline picojson::value GetNoteResponseByUrl(sqlite3* db, const wxString& url, int* outStatusCode = nullptr) {
    picojson::object res_obj;
    const auto utf8Url = url.ToUTF8();
    const std::string urlStr(utf8Url.data() ? utf8Url.data() : "", utf8Url.length());
    const WebClipperNoteLookupResult lookup = QueryNoteByUrl(db, urlStr);
    if (lookup.found) {
        res_obj["status"] = picojson::value("ok");
        res_obj["title"] = picojson::value(lookup.title);
        res_obj["content"] = picojson::value(lookup.content);
        if (outStatusCode) *outStatusCode = 200;
    } else {
        res_obj["status"] = picojson::value("error");
        res_obj["content"] = picojson::value("");
        res_obj["message"] = picojson::value(lookup.message);
        if (outStatusCode) *outStatusCode = lookup.error ? 500 : 404;
    }
    return picojson::value(res_obj);
}

void MainFrame::OnHttpRequest(wxThreadEvent& event) {
    if (m_exiting || IsBeingDeleted()) return;
    NoteTask task = event.GetPayload<NoteTask>();

    sqlite3* db = GetMyAppInstance()->db;
    // 根据 action 分类处理业务逻辑
    if (task.action == L"get_by_url") {
        // 从数据库读取逻辑,跳过treectrl的操作直接读取数据库
        int statusCode = 200;
        auto resultValue = GetNoteResponseByUrl(db, task.url, &statusCode);
        std::string responseJson = resultValue.serialize();
        if (m_server) {
            m_server->SendResponse(task.requestId, responseJson, statusCode);
        }
    } else if (task.action == L"save_by_url") {
        // 写入到treectrl，调用treectrl的方法
        picojson::object res_obj;
        int statusCode = 200;
        if (!m_tree) {
            res_obj["status"] = picojson::value("error");
            res_obj["message"] = picojson::value("Tree control unavailable");
            statusCode = 503;
        } else if (m_tree->AddWebCollection(task.url, task.title, task.content)) {
            res_obj["status"] = picojson::value("success");
            statusCode = 200;
        } else {
            res_obj["status"] = picojson::value("error");
            res_obj["message"] = picojson::value("Failed to save note to database");
            statusCode = 500;
        }
        if (m_server) {
            m_server->SendResponse(task.requestId, picojson::value(res_obj).serialize(), statusCode);
        }
    } else if (task.action == L"append_to_note") {
        const int targetNoteID = m_tree ? m_tree->SwitchToWebCollectionNote() : -1;
        if (!HttpAppendGuard::CanScheduleAppend(m_tree != nullptr, targetNoteID)) {
            if (m_server) {
                m_server->SendResponse(task.requestId, "{\"status\":\"error\",\"message\":\"target note unavailable\"}", 503);
            }
            return;
        }
        //用CallAfter异步执行，按值捕获 task 和 targetNoteID 并校验窗口、编辑页及目标笔记状态
        CallAfter([this, task, targetNoteID]() {
            const HttpAppendGuard::AppendEligibilityState state{
                m_exiting,
                IsBeingDeleted(),
                m_scintilla != nullptr,
                m_simplebook != nullptr && m_simplebook->GetSelection() == ID_ScintillaPage,
                m_scintilla != nullptr && m_scintilla->GetReadOnly(),
                targetNoteID,
                m_currentNoteID,
            };
            if (HttpAppendGuard::CanAppendToActiveNote(state)) {
                m_scintilla->AppendText("\n----------------------------------------\n"
                    + task.title + "\n" + task.content
                );
                if (m_server) {
                    m_server->SendResponse(task.requestId, "{\"status\":\"success\"}", 200);
                }
            } else if (m_server) {
                const bool noteMismatch = (m_currentNoteID != targetNoteID);
                const char* errorMsg = noteMismatch
                    ? "{\"status\":\"error\",\"message\":\"target note mismatch\"}"
                    : "{\"status\":\"error\",\"message\":\"editor unavailable\"}";
                m_server->SendResponse(task.requestId, errorMsg, noteMismatch ? 409 : 503);
            }
            });
    } else {
        if (m_server) {
            m_server->SendResponse(task.requestId, "{\"status\":\"error\",\"message\":\"unknown action\"}", 400);
        }
    }
}

bool MainFrame::StartServer(bool showErrorDialog) {
    if (!m_server) {
        m_enableNetServer = false;
        return false;
    }
    wxString htmlContent;

    HINSTANCE hInst = wxGetInstance();
    HRSRC hRes = ::FindResourceW(hInst, L"IDR_HTML_INDEX", MAKEINTRESOURCEW(23));

    if (hRes) {
        HGLOBAL hData = ::LoadResource(hInst, hRes);
        if (hData) {
            DWORD size = ::SizeofResource(hInst, hRes);
            const char* pData = (const char*)::LockResource(hData);
            htmlContent = wxString::FromUTF8(pData, size);
            _wxLogMessage(L"已资源加载 index.html");
        }
    } else {
        htmlContent = L"<html><body><h1>wxNotepad2 Server (Default)</h1></body></html>";
        _wxLogMessage(L"未找到外部 index.html，使用内置默认页面");
    }

    // 替换端口并确保已生成合法的 API Token（绝不将实时 Token 注入到未认证的 HTML 页面）
    int port = GetMyAppInstance()->GetPort();
    wxString portStr = wxString::Format("%d", port);
    htmlContent.Replace("{{APP_PORT}}", portStr);
    wxString tokenStr = GetMyAppInstance()->GetToken();
    if (!IsValidNetToken(tokenStr)) {
        tokenStr = GenerateRandomToken();
        GetMyAppInstance()->SetToken(tokenStr);
    }

    if (m_server->Start(port, htmlContent)) {
        _wxLogMessage(L"服务器已启动");
        SetStatusText(wxString::Format(L"网络服务已启动 (127.0.0.1:%d)", port), 0);
        return true;
    }
    m_enableNetServer = false;
    SetStatusText(wxString::Format(L"网络服务启动失败：端口 %d 可能已被占用", port), 0);
    if (showErrorDialog) {
        wxMessageBox(wxString::Format(L"网络服务启动失败，端口 %d 可能已被其他程序占用。", port),
                     L"网络服务错误", wxOK | wxICON_ERROR, this);
    }
    return false;
}
