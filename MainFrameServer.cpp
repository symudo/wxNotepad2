#include "pch.h"
#include "mainFrame.h"
#include "App.h"
#include "AppConfigHelper.h"
#include "HttpActionContract.h"
#include "HttpAppendGuard.h"
#include "MongooseServer.h"
#include "MyTreeCtrl.h"
#include "WebClipperQuery.h"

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

static inline HttpActionContract::HttpActionResponse GetNoteResponseByUrl(sqlite3* db, const wxString& url) {
    const auto utf8Url = url.ToUTF8();
    const std::string urlStr(utf8Url.data() ? utf8Url.data() : "", utf8Url.length());
    const WebClipperNoteLookupResult lookup = QueryNoteByUrl(db, urlStr);
    return HttpActionContract::FormatGetByUrlResponse(
        lookup.found, lookup.error, lookup.title, lookup.content, lookup.message);
}

void MainFrame::OnHttpRequest(wxThreadEvent& event) {
    if (m_exiting || IsBeingDeleted()) return;
    NoteTask task = event.GetPayload<NoteTask>();

    sqlite3* db = GetMyAppInstance()->db;
    const auto actionUtf8 = task.action.ToUTF8();
    const std::string_view actionView(
        actionUtf8.data() ? actionUtf8.data() : "",
        actionUtf8.length());

    // 根据 action 分类处理业务逻辑
    switch (HttpActionContract::ParseAction(actionView)) {
    case HttpActionContract::HttpActionKind::GetByUrl: {
        // 从数据库读取逻辑,跳过treectrl的操作直接读取数据库
        const auto response = GetNoteResponseByUrl(db, task.url);
        if (m_server) {
            m_server->SendResponse(task.requestId, response.jsonBody, response.statusCode);
        }
        break;
    }
    case HttpActionContract::HttpActionKind::SaveByUrl: {
        // 写入到treectrl，调用treectrl的方法
        HttpActionContract::SaveNoteOutcome outcome = HttpActionContract::SaveNoteOutcome::DatabaseError;
        if (!m_tree) {
            outcome = HttpActionContract::SaveNoteOutcome::TreeUnavailable;
        } else if (m_tree->AddWebCollection(task.url, task.title, task.content)) {
            outcome = HttpActionContract::SaveNoteOutcome::Saved;
        }
        const auto response = HttpActionContract::FormatSaveByUrlResponse(outcome);
        if (m_server) {
            m_server->SendResponse(task.requestId, response.jsonBody, response.statusCode);
        }
        break;
    }
    case HttpActionContract::HttpActionKind::AppendToNote: {
        const int targetNoteID = m_tree ? m_tree->SwitchToWebCollectionNote() : -1;
        if (!HttpAppendGuard::CanScheduleAppend(m_tree != nullptr, targetNoteID)) {
            if (m_server) {
                const auto response = HttpActionContract::FormatAppendToNoteResponse(
                    HttpActionContract::AppendNoteOutcome::TargetNoteUnavailable);
                m_server->SendResponse(task.requestId, response.jsonBody, response.statusCode);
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
                    const auto response = HttpActionContract::FormatAppendToNoteResponse(
                        HttpActionContract::AppendNoteOutcome::Appended);
                    m_server->SendResponse(task.requestId, response.jsonBody, response.statusCode);
                }
            } else if (m_server) {
                const auto outcome = (m_currentNoteID != targetNoteID)
                    ? HttpActionContract::AppendNoteOutcome::TargetNoteMismatch
                    : HttpActionContract::AppendNoteOutcome::EditorUnavailable;
                const auto response = HttpActionContract::FormatAppendToNoteResponse(outcome);
                m_server->SendResponse(task.requestId, response.jsonBody, response.statusCode);
            }
        });
        break;
    }
    case HttpActionContract::HttpActionKind::Unknown:
    default: {
        if (m_server) {
            const auto response = HttpActionContract::FormatUnknownActionResponse();
            m_server->SendResponse(task.requestId, response.jsonBody, response.statusCode);
        }
        break;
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
