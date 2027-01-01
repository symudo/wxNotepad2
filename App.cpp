#include "pch.h"
#include "App.h"
#include "MainFrame.h" 
#include "SQLdefs.h"
#include "NoteLinkDb.h"
#include "SqliteGuard.h"
#include "SqliteTransactionGuard.h"
#include "wx/cmdline.h"
#include "AppConfigHelper.h"
#include "Win32ThemeHelper.h"
#include "WxStringHelper.h"
#include "Fts5CharTokenizer.h"
#include "SVG_ICON.h"
#include "wx/imagwebp.h"
#include <wx/file.h>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <mutex>
#include <sstream>

namespace wxNotepadLog {
    namespace {
        constexpr wxULongLong_t kMaxErrorLogSizeBytes = 1024ULL * 1024ULL; // 1 MB 轮转上限
        std::mutex g_errorLogMutex;
        wxString g_errorLogPath;
        bool g_errorLogReady = false;
    }

    void InitErrorLog(const wxString& userDataDir) {
        std::lock_guard<std::mutex> lock(g_errorLogMutex);
        if (userDataDir.IsEmpty()) {
            g_errorLogPath.Clear();
            g_errorLogReady = false;
            return;
        }
        g_errorLogPath = userDataDir + wxFileName::GetPathSeparator() + L"wxNotePad_error.log";
        g_errorLogReady = true;
    }

    void ShutdownErrorLog() {
        std::lock_guard<std::mutex> lock(g_errorLogMutex);
        g_errorLogReady = false;
    }

    wxString GetErrorLogPath() {
        std::lock_guard<std::mutex> lock(g_errorLogMutex);
        return g_errorLogPath;
    }

    void WriteErrorEntry(const wxString& message) {
        std::lock_guard<std::mutex> lock(g_errorLogMutex);
        if (!g_errorLogReady || g_errorLogPath.IsEmpty()) {
            return;
        }

        // 抑制 wxFile / wxRenameFile 内部日志弹窗，避免底层写日志失败递归触发模态框
        wxLogNull noLog;

        wxULongLong fileSize = wxFileName::GetSize(g_errorLogPath);
        if (fileSize != wxInvalidSize && fileSize.GetValue() >= kMaxErrorLogSizeBytes) {
            wxString backupPath = g_errorLogPath + L".1";
            if (wxFileName::FileExists(backupPath)) {
                wxRemoveFile(backupPath);
            }
            wxRenameFile(g_errorLogPath, backupPath, true);
        }

        auto now = std::chrono::system_clock::now();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
        std::time_t tt = std::chrono::system_clock::to_time_t(now);
        std::tm localTm{};
#ifdef _WIN32
        localtime_s(&localTm, &tt);
#else
        localtime_r(&tt, &localTm);
#endif
        std::ostringstream ts;
        ts << std::put_time(&localTm, "%Y-%m-%d %H:%M:%S")
           << '.' << std::setfill('0') << std::setw(3) << ms.count();

        wxString sanitized = message;
        sanitized.Replace(L"\r\n", L" ");
        sanitized.Replace(L"\n", L" ");
        sanitized.Replace(L"\r", L" ");

        wxString line = wxString::Format(L"[%s] [ERROR] %s\n", wxString::FromUTF8(ts.str().c_str()), sanitized);
        wxScopedCharBuffer utf8 = line.ToUTF8();
        if (utf8.data() && utf8.length() > 0) {
            wxFile logFile;
            if (logFile.Open(g_errorLogPath, wxFile::write_append)) {
                logFile.Write(utf8.data(), utf8.length());
                logFile.Close();
            }
        }
    }
}

static void ShowStartupErrorDialog(const wxString& stage, const wxString& targetPath, const wxString& detail) {
    wxString errDetail = detail.IsEmpty() ? wxString(L"未知错误") : detail;
    _wxLogError(L"启动失败 [%s] 路径: %s | 错误: %s", stage, targetPath, errDetail);
    wxString msg = wxString::Format(
        L"wxNotePad2 启动失败。\n\n失败阶段：%s\n目标路径：%s\n错误详情：%s\n\n请检查目录权限、磁盘空间，或确认数据库文件未被其他程序独占且未损坏。",
        stage, targetPath, errDetail
    );
    wxMessageBox(msg, L"启动失败 - wxNotePad2", wxOK | wxICON_ERROR);
}

wxIMPLEMENT_APP(MyApp);

void MyApp::UpdateThemeColor() {
    wxConfigBase* config = wxConfigBase::Get();
    wxString final_color;
    if (m_DarkMode) {
        wxTheApp->SetAppearance(wxApp::Appearance::Dark);
        wxString full_color_str = config ? config->Read("MainWindow/DarkModeThemeColor", "#B0B0B0") : wxString("#B0B0B0");
        final_color = ValidateAndExtractColor(full_color_str, "B0B0B0");
    } else {
        wxTheApp->SetAppearance(wxApp::Appearance::Light);
        wxString full_color_str = config ? config->Read("MainWindow/DefaultThemeColor", "#1F1F1F") : wxString("#1F1F1F");
        final_color = ValidateAndExtractColor(full_color_str, "1F1F1F");
    }
    wxScopedCharBuffer asciiBuf = final_color.ToAscii();
    const char* src = (asciiBuf.data() && asciiBuf.length() == 6) ? asciiBuf.data() : (m_DarkMode ? "B0B0B0" : "1F1F1F");
    memcpy(themeColor, src, 6);
    themeColor[6] = '\0';
}

bool MyApp::OnInit() {
    if (!wxApp::OnInit())
        return false;

    // 若由重启拉起，先等待旧进程完全退出并释放 SQLite 锁、全局热键与单实例互斥量，避免新旧进程并发竞态
    if (m_waitParentPid > 0) {
        HANDLE hOldProc = ::OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(m_waitParentPid));
        if (hOldProc) {
            ::WaitForSingleObject(hOldProc, 5000);
            ::CloseHandle(hOldProc);
        }
        m_waitParentPid = 0;
    }

    //单实例限制
    m_singleInstanceChecker = new wxSingleInstanceChecker(L"wxNotePad2");
    if (m_singleInstanceChecker->IsAnotherRunning()) {
        HWND hWnd = FindWindow(NULL, L"wxNotePad2");
        if (hWnd == NULL) {
            struct FindCtx {
                DWORD selfPid;
                HWND found;
            } ctx{ ::GetCurrentProcessId(), NULL };
            ::EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
                auto* p = reinterpret_cast<FindCtx*>(lParam);
                DWORD pid = 0;
                ::GetWindowThreadProcessId(hwnd, &pid);
                if (pid == p->selfPid) return TRUE;
                wchar_t title[256] = { 0 };
                if (::GetWindowTextW(hwnd, title, 256) > 0 && wcsncmp(title, L"wxNotePad2", 10) == 0) {
                    p->found = hwnd;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&ctx));
            hWnd = ctx.found;
        }
        if (hWnd != NULL) {
            ::SendMessage(hWnd, WM_RESTORE_FRAME, 0, 0);
        }
        delete m_singleInstanceChecker;
        m_singleInstanceChecker = nullptr;
        return false;
    }

    //配置相关
    wxFileName CurrentExePath(wxStandardPaths::Get().GetExecutablePath());
    auto CurrentAppDir = CurrentExePath.GetPath();
    wxString localConfigPath = CurrentAppDir + wxFileName::GetPathSeparator() + L"wxNotePad.ini";
    wxFileName localConfigFile(localConfigPath);
    wxString UserDataDir;
    if (localConfigFile.FileExists()) {
        UserDataDir = CurrentAppDir;
        ConfigFilePath = localConfigPath;
    } else {
        //在Roaming目录下创建目录
        UserDataDir = wxStandardPaths::Get().GetUserConfigDir() + wxFileName::GetPathSeparator() + L"wxNotePad";
        ConfigFilePath = UserDataDir + wxFileName::GetPathSeparator() + L"wxNotePad.ini";

        if (!wxFileName::DirExists(UserDataDir)) {
            if (!wxFileName::Mkdir(UserDataDir, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL)) {
                ShowStartupErrorDialog(L"创建用户数据目录", UserDataDir, wxSysErrorMsg());
                return false;
            }
        }
    }

    // 初始化 Release 轮转错误日志（位于用户数据目录）
    wxNotepadLog::InitErrorLog(UserDataDir);

    if (!m_useExternalDB) {
        DBFilePath = UserDataDir + wxFileName::GetPathSeparator() + L"wxNotePad.db";
    } else {
        wxFileName fn(DBFilePath);
        PortableImagesFold = fn.GetPath() + wxFileName::GetPathSeparator() + L"wxNotePadFiles";
    }

    wxConfigBase::Set(new wxFileConfig(wxEmptyString, wxEmptyString, ConfigFilePath, wxEmptyString, wxCONFIG_USE_LOCAL_FILE));

    //数据库初始化
    wxScopedCharBuffer dbPathBuffer = DBFilePath.ToUTF8();

    int rc = sqlite3_open_v2(dbPathBuffer.data(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL);
    if (rc != SQLITE_OK) {
        wxString errDetail = db ? wxString::FromUTF8(sqlite3_errmsg(db)) : wxString::FromUTF8(sqlite3_errstr(rc));
        if (db) {
            sqlite3_close(db);
            db = nullptr;
        }
        ShowStartupErrorDialog(L"打开数据库文件", DBFilePath, wxString::Format(L"%s (错误码 %d)", errDetail, rc));
        return false;
    }
    // 设置 5 秒锁等待超时，避免短暂文件/WAL 锁冲突导致 SQLITE_BUSY 直接退出
    sqlite3_busy_timeout(db, 5000);
    rc = sqlite3_db_config(db, SQLITE_DBCONFIG_ENABLE_LOAD_EXTENSION, 1, NULL);
    if (rc != SQLITE_OK) {
        wxString errDetail = wxString::FromUTF8(sqlite3_errmsg(db));
        sqlite3_close(db);
        db = nullptr;
        ShowStartupErrorDialog(L"启用数据库扩展支持", DBFilePath, wxString::Format(L"%s (错误码 %d)", errDetail, rc));
        return false;
    }
    char* zErrMsg = 0;
    rc = register_char_tokenizer(db, &zErrMsg);
    if (rc != SQLITE_OK) {
        wxString errDetail = wxString::FromUTF8(zErrMsg ? zErrMsg : sqlite3_errmsg(db));
        sqlite3_free(zErrMsg);
        sqlite3_close(db);
        db = nullptr;
        ShowStartupErrorDialog(L"注册全文搜索分词器", DBFilePath, wxString::Format(L"%s (错误码 %d)", errDetail, rc));
        return false;
    }
    rc = sqlite3_exec(db, "PRAGMA foreign_keys = ON;", NULL, NULL, NULL);//启用了约束和级联删除功能
    if (rc != SQLITE_OK) {
        wxString errDetail = wxString::FromUTF8(sqlite3_errmsg(db));
        sqlite3_close(db);
        db = nullptr;
        ShowStartupErrorDialog(L"启用数据库外键约束", DBFilePath, wxString::Format(L"%s (错误码 %d)", errDetail, rc));
        return false;
    }
    // 启用 WAL 模式与内存性能优化
    sqlite3_exec(db, "PRAGMA journal_mode = WAL;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA synchronous = NORMAL;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA cache_size = -16384;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA temp_store = MEMORY;", NULL, NULL, NULL);

    char* err_msg = 0;
    const char* sql_batch =
        "BEGIN TRANSACTION;"
        SQLITE_CREATE_TABLE_PATHS
        SQLITE_CREATE_TABLE_NOTES
        SQLITE_CREATE_TABLE_NOTE_REVISIONS
        SQLITE_CREATE_TABLE_TAGS
        SQLITE_CREATE_TABLE_PATHS_TAGS
        SQLITE_CREATE_VIRTUAL_TABLE_NOTES_FTS
        SQLITE_CREATE_TRIGGER_NOTES_AI
        SQLITE_CREATE_TRIGGER_NOTES_AU
        SQLITE_CREATE_TRIGGER_NOTES_AD
        "COMMIT;"
        ;
    rc = sqlite3_exec(db, sql_batch, 0, 0, &err_msg);
    if (rc != SQLITE_OK) {
        wxString errDetail = wxString::FromUTF8(err_msg ? err_msg : sqlite3_errmsg(db));
        sqlite3_free(err_msg);
        sqlite3_close(db);
        db = nullptr;
        ShowStartupErrorDialog(L"初始化数据库表结构", DBFilePath, wxString::Format(L"%s (错误码 %d)", errDetail, rc));
        return false;
    }
    //临时增加字段（在后继版本中合并到sql_batch中）
    sqlite3_exec(db, "ALTER TABLE NOTES ADD COLUMN URL TEXT; ", 0, 0, 0);
    sqlite3_exec(db, "CREATE INDEX IF NOT EXISTS IDX_NOTES_URL ON NOTES(URL);", 0, 0, 0);
    char* idx_err_msg = nullptr;
    rc = sqlite3_exec(db, SQLITE_CREATE_CORE_INDEXES, 0, 0, &idx_err_msg);
    if (rc != SQLITE_OK) {
        const char* errText = idx_err_msg ? idx_err_msg : sqlite3_errmsg(db);
        fprintf(stderr, "Failed to create core indexes: %s\n", errText);
        _wxLogError("Failed to create core indexes: %s", errText);
    }
    sqlite3_free(idx_err_msg);

    if (!NoteLinkDb::EnsureNoteLinksSchemaAndBackfill(db)) {
        const char* errText = sqlite3_errmsg(db);
        fprintf(stderr, "Failed to initialize NOTE_LINKS table: %s\n", errText ? errText : "unknown error");
        _wxLogError("Failed to initialize NOTE_LINKS table: %s", errText ? errText : "unknown error");
    }

    // 平滑迁移旧版全列 TRIGGER_NOTES_AU 与错误删除触发器 TRIGGER_NOTES_AD
    {
        bool needUpgradeAu = false;
        bool needUpgradeAd = false;
        {
            SqliteStmt trgStmt(db, "SELECT name, sql FROM sqlite_master WHERE type='trigger' AND name IN ('TRIGGER_NOTES_AU', 'TRIGGER_NOTES_AD');");
            if (trgStmt.ok()) {
                while (trgStmt.step() == SQLITE_ROW) {
                    const unsigned char* nameTxt = sqlite3_column_text(trgStmt.get(), 0);
                    const unsigned char* sqlTxt = sqlite3_column_text(trgStmt.get(), 1);
                    if (!nameTxt || !sqlTxt) continue;
                    std::string name(reinterpret_cast<const char*>(nameTxt));
                    std::string sql(reinterpret_cast<const char*>(sqlTxt));
                    if (name == "TRIGGER_NOTES_AU" && sql.find("OF CONTENT") == std::string::npos) {
                        needUpgradeAu = true;
                    } else if (name == "TRIGGER_NOTES_AD" && sql.find("DELETE FROM NOTES_FTS") != std::string::npos) {
                        needUpgradeAd = true;
                    }
                }
            }
        }
        if (needUpgradeAu) {
            SqliteTransactionGuard tx(db);
            if (!tx.IsActive()) {
                fprintf(stderr, "Failed to begin TRIGGER_NOTES_AU upgrade transaction: %s\n", tx.LastErrorMessage().c_str());
                _wxLogError("Failed to begin TRIGGER_NOTES_AU upgrade transaction: %s", tx.LastErrorMessage().c_str());
            } else {
                char* trgErr = nullptr;
                int trgRc = sqlite3_exec(db, "DROP TRIGGER IF EXISTS TRIGGER_NOTES_AU; " SQLITE_CREATE_TRIGGER_NOTES_AU, nullptr, nullptr, &trgErr);
                if (trgRc != SQLITE_OK) {
                    const char* errText = trgErr ? trgErr : sqlite3_errmsg(db);
                    fprintf(stderr, "Failed to upgrade TRIGGER_NOTES_AU: %s\n", errText);
                    _wxLogError("Failed to upgrade TRIGGER_NOTES_AU: %s", errText);
                    sqlite3_free(trgErr);
                } else if (!tx.Commit()) {
                    fprintf(stderr, "Failed to commit TRIGGER_NOTES_AU upgrade: %s\n", tx.LastErrorMessage().c_str());
                    _wxLogError("Failed to commit TRIGGER_NOTES_AU upgrade: %s", tx.LastErrorMessage().c_str());
                }
            }
        }
        if (needUpgradeAd) {
            // 修复删除触发器并重建 FTS5，彻底清除历史残留的已删除笔记幽灵索引
            SqliteTransactionGuard tx(db);
            if (!tx.IsActive()) {
                fprintf(stderr, "Failed to begin TRIGGER_NOTES_AD upgrade transaction: %s\n", tx.LastErrorMessage().c_str());
                _wxLogError("Failed to begin TRIGGER_NOTES_AD upgrade transaction: %s", tx.LastErrorMessage().c_str());
            } else {
                char* trgErr = nullptr;
                int trgRc = sqlite3_exec(db, "DROP TRIGGER IF EXISTS TRIGGER_NOTES_AD; " SQLITE_CREATE_TRIGGER_NOTES_AD " INSERT INTO NOTES_FTS(NOTES_FTS) VALUES('rebuild');", nullptr, nullptr, &trgErr);
                if (trgRc != SQLITE_OK) {
                    const char* errText = trgErr ? trgErr : sqlite3_errmsg(db);
                    fprintf(stderr, "Failed to upgrade TRIGGER_NOTES_AD: %s\n", errText);
                    _wxLogError("Failed to upgrade TRIGGER_NOTES_AD: %s", errText);
                    sqlite3_free(trgErr);
                } else if (!tx.Commit()) {
                    fprintf(stderr, "Failed to commit TRIGGER_NOTES_AD upgrade: %s\n", tx.LastErrorMessage().c_str());
                    _wxLogError("Failed to commit TRIGGER_NOTES_AD upgrade: %s", tx.LastErrorMessage().c_str());
                }
            }
        }
    }

    sqlite3_free(err_msg);
    err_msg = nullptr;
    //数据库初始化结束
    //注册图像处理器
    wxImage::AddHandler(new wxPNGHandler);
    wxImage::AddHandler(new wxJPEGHandler);
    wxImage::AddHandler(new wxWEBPHandler);
    // 黑暗模式与外观支持
    wxConfigBase* config = wxConfigBase::Get();
    long modeVal = config->ReadLong("MainWindow/ThemeMode", -1);
    if (modeVal >= 0 && modeVal <= 2) {
        m_themeMode = static_cast<ThemeMode>(modeVal);
    } else {
        bool legacyDark = config->ReadBool("MainWindow/DarkMode", false);
        m_themeMode = legacyDark ? ThemeMode::Dark : ThemeMode::System;
    }
    m_DarkMode = (m_themeMode == ThemeMode::Dark) ||
                 (m_themeMode == ThemeMode::System && IsWindowsSystemDarkMode());
    UpdateThemeColor();

    m_port = config->ReadLong("Network/Port", 8080);
    m_enableNetServer = config->ReadBool("Network/EnableServer", false);
    g_apiToken = config->Read("Network/APIToken", wxEmptyString);
    if (g_apiToken.IsEmpty() || g_apiToken == L"default_token" || !IsValidNetToken(g_apiToken)) {
        g_apiToken = GenerateRandomToken();
        config->Write("Network/APIToken", g_apiToken);
        config->Flush();
    }

    MainFrame* frame;
    if (m_useExternalDB) {
        frame = new MainFrame("wxNotePad2 - " + DBFilePath);
    } else {
        frame = new MainFrame("wxNotePad2");
    }

    //frame->InitUI();
    frame->ShowPreRendered();

    return true;
}

int MyApp::OnExit() {
    if (db != NULL) {
        sqlite3_close_v2(db);
        db = NULL;
    }
    delete m_singleInstanceChecker;
    wxNotepadLog::ShutdownErrorLog();

    return wxApp::OnExit();
}

void MyApp::OnInitCmdLine(wxCmdLineParser& parser) {
    wxApp::OnInitCmdLine(parser);
    parser.AddSwitch("o", "open", L"手动选择数据库文件");
    parser.AddOption("d", "db", L"直接指定wxNotePad.db路径", wxCMD_LINE_VAL_STRING);
    parser.AddOption("", "wait-pid", L"重启时等待旧进程退出", wxCMD_LINE_VAL_NUMBER);

}

bool MyApp::OnCmdLineParsed(wxCmdLineParser& parser) {
    if (!wxApp::OnCmdLineParsed(parser))return false;
    long waitPid = 0;
    if (parser.Found("wait-pid", &waitPid) && waitPid > 0) {
        m_waitParentPid = static_cast<unsigned long>(waitPid);
    }
    wxString providedPath;
    if (parser.Found("d", &providedPath)) {
        wxFileName fn(providedPath);
        fn.MakeAbsolute();
        if (fn.GetFullName().Lower() == wxString("wxnotepad.db")) {
            if (fn.IsDirWritable() || wxFileName::DirExists(fn.GetPath())) {
                DBFilePath = fn.GetFullPath();
                m_useExternalDB = true;
            } else {
                wxMessageBox(L"无法在指定路径创建或打开数据库：\n" + providedPath, L"错误", wxOK | wxICON_ERROR);
                return false;
            }
        } else {
            wxMessageBox(L"错误的文件名，请指定\"wxNotePad.db\"文件", L"错误", wxOK | wxICON_ERROR);
            return false;
        }
    } else if (parser.Found("o")) {
        wxFileDialog openFileDialog(nullptr, L"选择数据库文件", "", "", L"wxNotePad数据库|wxNotePad.db", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (openFileDialog.ShowModal() == wxID_OK) {
            DBFilePath = openFileDialog.GetPath();
            m_useExternalDB = true;
        } else {
            return false;
        }
    }
    return true;
}

void MyApp::DelSingleInstanceChecker() {
    if (m_singleInstanceChecker) {
        delete m_singleInstanceChecker;
        m_singleInstanceChecker = nullptr;
    }
}

void MyApp::EnsureSingleInstanceChecker() {
    if (!m_singleInstanceChecker) {
        m_singleInstanceChecker = new wxSingleInstanceChecker(L"wxNotePad2");
    }
}

const wxString MyApp::GetOriginalArgs() const {
    // 若通过 -o 手动选择了外部数据库，重启时直接改传 -d "<DBFilePath>"，避免反复弹窗重选
    if (m_useExternalDB && !DBFilePath.IsEmpty()) {
        return wxString::Format(L" -d \"%s\"", DBFilePath);
    }
    wxString args;
    for (int i = 1; i < wxTheApp->argc; i++) {
        wxString arg = wxTheApp->argv[i];
        // 过滤内部重启交接参数，防止多次连续重启导致参数重复累积或解析报错
        if (arg == L"--wait-pid") {
            ++i;
            continue;
        }
        if (arg.StartsWith(L"--wait-pid=")) {
            continue;
        }
        if (arg.Contains(L" ")) {
            args += wxString::Format(L" \"%s\"", arg);
        } else {
            args += L" " + arg;
        }
    }
    return args;
}
