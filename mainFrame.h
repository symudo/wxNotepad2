#pragma once
#ifndef _MAINFRAME_H_
#define _MAINFRAME_H_

#include "wx/wxprec.h" 
#ifndef WX_PRECOMP
#include "wx/wx.h" 
#endif
#include "wx/splitter.h"  
#include "wx/simplebook.h"  
#include <wx/webrequest.h>
#include "MySTC.h"
#include "NoteReadHelper.h"
#include "NoteRevisionManager.h"

class MyTreeCtrl;
class MyCardViewPanel;
class ShowNoteContentEvent;
class wxTreeEvent;
class MyTrayIcon;
class TagDialog;
class FontStylePanel;
class FindReplaceBar;
class BacklinksPanel;
class wxWebRequestEvent;
//class MyStatBar;
struct OutlineItem {
    wxString text;
    int position;
};
class MongooseServer;
class MainFrame : public wxFrame {
public:
    MainFrame(const wxString& title);
    ~MainFrame();
    void OnExit();
    void OnRestart();
    void switchToCardViewPanel();
    void switchToScintillaCtrl();
    bool SaveNoteContent(int noteID, bool forceRevision = false);
    void ScheduleAutoSave();
    void FlushAutoSave(bool forceRevision = false);
    void FlushPendingAccessTime();
    void CancelPendingAccessTime(int noteID);
    void ResetAutoSaveSession();
    bool SaveCurrentNoteIfModified(bool forceRevision = false);
    bool IsExiting() const { return m_exiting; }
    int GetCurrentNoteID() const { return m_currentNoteID; }
    int GetCurrentPathID() const { return m_currentPathID; }
    void NavigateToNoteLink(const wxString& rawLink);
    bool NavigateToNoteById(int pathId);
    void RefreshBacklinks();
    int GetCurrentSimplebookPageID() { return m_simplebook->GetSelection(); }
    void SyncFindBarReadOnlyState();
    void FreezeSplitter()const { m_splitter->Freeze(); }
    void ThawSplitter()const { m_splitter->Thaw(); }
    bool RestartServer(int fallbackPort = -1, const wxString& fallbackToken = wxEmptyString);
    bool IsNetServerRunning() const;
    void OpenWebClipperSetupPage(wxWindow* dialogParent = nullptr);

    MySTC* m_scintilla;
    MyCardViewPanel* m_cardViewPanel;
    MyTreeCtrl* m_tree;

    bool m_showRecent;
    bool m_showTags;
    bool m_autoLineBreak;
    bool m_showMatchesIndicator;
    bool m_outlineNeedUpdate = true;
    int m_recentMaxCount = 10;

    enum menuID {
        //主窗口菜单和工具栏按钮
        //---总是有效
        ID_Quit = wxID_EXIT,
        ID_About = wxID_ABOUT,
        //文件和编辑
        ID_Restart = wxID_HIGHEST + 1,
        MENU_NEW_FOLDER,
        MENU_NEW_NOTE,
        MENU_NEW_NOTE_FROM_CLIPBOARD,
        MENU_SAVE_NOTE,
        MENU_DELETE_ITEM,
        MENU_IMPORT_FOLDER,
        MENU_IMPORT_NOTE,
        MENU_FIND_SQL,
        // 导航菜单
        MENU_PREV_VIEW,
        MENU_NEXT_VIEW,
        MENU_EXPAND_ALL,
        MENU_COLLAPSE_ALL,
        MENU_EMPTY_RECYCLE_BIN,
        MENU_FUZZY_QUICK_SWITCH,
        MENU_QUICK_SWITCH,
        MENU_DELETE_HOTKEY,
        // 工具菜单
        MENU_OPEN_SETUP_PAGE,
        MENU_GLOBAL_SETTINGS,
        MENU_EDIT_CONFIGFILE,
        MENU_CHECK_UPDATE,
        MENU_HELP_TOPICS,

        //---bool值控制
        MENU_SHOW_TAGS,
        MENU_SHOW_RECENT,
        MENU_ALWAYS_TOP,
        MENU_NET_SERVER,
        MENU_TOGGLE_TREE,
        //---仅笔记节点（不包括回收站的），编辑菜单和sci显示设置
        MENU_UNDO,
        MENU_REDO,
        MENU_RESTORE,
        MENU_NOTE_HISTORY,
        MENU_SELECTALL,
        MENU_CUT,
        MENU_COPY,
        MENU_PASTE,
        MENU_COPY_ALL,
        MENU_REPLACE_PASTE,
        MENU_COPY_AS_TXT,
        MENU_COPY_AS_MD,
        MENU_COPY_WIKILINK,
        MENU_COPY_NOTE_URI,
        MENU_CHANGE_ENCODING,
        MENU_ENCODING_BASE,
        MENU_ENCODING_TOP = MENU_ENCODING_BASE + 100,
        MENU_SEARCH_REPLACE,
        MENU_INSERT_DATE_TIME1,
        MENU_INSERT_DATE_TIME2,
        MENU_INSERT_DATE_TIME3,
        MENU_INSERT_SERIALS,
        MENU_INSERT_SERIALS_1,
        MENU_INSERT_SERIALS_2,
        MENU_INSERT_SERIALS_3,
        MENU_INSERT_SERIALS_4,
        // MENU_INSERT_SYMBOL,
        MENU_LINE_UP,
        MENU_LINE_DOWN,
        MENU_LINE,
        MENU_INSERT,
        MENU_REMOVE_EMPTYLINE,
        MENU_COLLAPSE_EMPTYLINE,
        MENU_TRIM_LINES,
        MENU_JOIN_LINES,
        MENU_LINE_DUPLICATE,
        MENU_LINE_DELETE,
        MENU_APPEND_CLIPBOARD,
        MENU_EDIT_TAGS,
        MENU_AUTO_LINEBREAK,
        MENU_SHOW_MATCHES_INDICATOR,
        MENU_SHOW_SYMBOL,
        MENU_SHOW_WHITESPACE,
        MENU_SHOW_EOL,
        MENU_SET_STYLE,
        TOOLBAR_SET_STYLE,
        MENU_SET_STYLE_DEFAULT,
        MENU_SET_STYLE_BOLD,
        MENU_SET_STYLE_ITALICGREY,
        MENU_SET_STYLE_RED,
        MENU_SET_STYLE_BLUE,
        MENU_SET_STYLE_YELLOW_BG,
        MENU_SET_STYLE_PINK_BG,
        MENU_SET_STYLE_LIGHTBLUE_BG,
        MENU_SET_STYLE_TITLE,
        MENU_SET_STYLE_LEVEL1,
        MENU_SET_STYLE_LEVEL2,

        //笔记、文件夹、标签
        MENU_RENAME_ITEM,
        //MENU_PROPERTIES,
        //笔记和文件夹（不包括回收站的）
        MENU_ASSIGN_HOTKEY,
        MENU_MOVE_TO_RECYCLE_BIN,
        MENU_RESTORE_FROM_TRASH,
        MENU_EXPORT_ITEM,

        //非updateui管理
        //控件
        ID_Notebook,
        ID_Scintilla,
        ID_TreeCtrl,
        ID_CardViewPanel,
        ID_Choice,
        //Tree菜单项
        MENU_NEW_TAG,
        MENU_HIDE_TAGS,
        MENU_HIDE_RECENT,
        MENU_HIDE_SEARCH,
        //MENU_ADD_EXTENSION_LIST,
        //MENU_ADD_EXTENSION_ALARM,
        //MENU_ADD_EXTENSION_LINK,
        //MENU_DELETE_EXTENSION,
        MENU_ICON_CHANGE_STYLE_RESTORE,
        MENU_ICON_CHANGE_STYLE_BASE,
        MENU_ICON_CHANGE_STYLE_TOP = MENU_ICON_CHANGE_STYLE_BASE + 20,
        MENU_ICON_CHANGE_COLOR_BASE,
        MENU_ICON_CHANGE_COLOR_TOP = MENU_ICON_CHANGE_COLOR_BASE + 10,
        MENU_REMOVE_TAG,
        MENU_CUSTOM_LINK_BASE,
        MENU_CUSTOM_LINK_TOP = MENU_CUSTOM_LINK_BASE + 10,

        //tray菜单
        MENU_TRAY_RESTORE,
        MENU_TRAY_EXIT,
        //MENU_TRAY_NEWNOTE_AND_CLIPBOARD,

        //快捷键
        ID_HOTKEY_SETNAME,
        ID_HOTKEY_FOCUSTREE,
        ID_HOTKEY_FOCUSEDITOR,
        ID_TIMER_AUTOSAVE,
        ID_TIMER_ACCESS_TIME,
        //快速切换菜单，由OnUpdateQuickSwitchMenu管理
        MENU_QUICK_SWITCH_BASE = wxID_HIGHEST + 200, // 快速切换子菜单的基ID
        MENU_DELETE_HOTKEY_BASE = wxID_HIGHEST + 250,
        MENU_ASSIGN_HOTKEY_BASE = wxID_HIGHEST + 300,

    };
    enum simplebookPageID {
        ID_CardViewPage = 0,
        ID_ScintillaPage,
    };

    void ApplyTheme(bool isDark, bool isStartup = false);
    void ApplyToolBarTheme(bool isDark);
    void UpdateToolBarIcons();
    void ShowPreRendered();
    void SetPendingSearchJump(const wxString& query, int pathId = -1);

private:
    wxSplitterWindow* m_splitter;
    wxSimplebook* m_simplebook;
    wxPanel* m_editorPage = nullptr;
    wxPanel* m_trashBanner = nullptr;
    wxStaticText* m_trashBannerLabel = nullptr;
    wxButton* m_trashRestoreBtn = nullptr;
    FindReplaceBar* m_findBar = nullptr;
    BacklinksPanel* m_backlinksPanel = nullptr;
    MyTrayIcon* m_trayIcon = nullptr;
    wxArrayString* m_ClipboardBlackList = nullptr;
    wxChoice* m_Choice = nullptr;
    wxStaticText* m_labelNav = nullptr;
    wxStatusBar* m_statusBar = nullptr;
    FontStylePanel* m_stylePopup = nullptr;
    std::vector<OutlineItem> m_outlineList;
    wxString m_lastGlobalSearchText;
    wxString m_pendingSearchQuery;
    int m_pendingSearchPathId = -1;
    int m_quickSwitchMenuIds[9] = { 0 };
    bool m_EnableClipboardToSTC = false;
    bool m_closeToTray;
    bool m_minimizeToTray;
    bool m_ClipboardGetMoreInfo;
    bool m_PinToTop = false;
    bool m_enableNetServer = false;
    bool m_treeVisible = true;
    bool m_exiting = false;
    int m_savedSplitterPos = 400;
    int m_currentNoteID = -1;
    int m_currentPathID = -1;
    int m_autoSaveDelayMs = 1000;
    NoteRevision::RevisionConfig m_revisionConfig;
    wxTimer m_autoSaveTimer;
    wxTimer m_accessTimeTimer;
    NoteReadHelper::AccessTimeDebouncer m_accessTimeDebouncer;
    wxWebRequest m_updateRequest;
    HWND m_hMainFrame;
    MongooseServer* m_server;

    virtual bool MSWHandleMessage(WXLRESULT* result, WXUINT message, WXWPARAM wParam, WXLPARAM lParam) override;
    void RegisterGlobalHotkey();
    void UnregisterGlobalHotKey();
    void OnClipboardUpdate();
    void EnableClipboardListener(bool enable);
    void SetClipboardBlackList();

    void CreatMenuBar();
    void CreateMyToolBar();
    void InitUI();
    void InitBind();
    void UpdateTrashBanner(bool show);
    bool StartServer(bool showErrorDialog = true);
    void PersistNetServerEnabled(bool enabled);
    void SyncNetServerMenuCheck();

    void OnQuit(wxCommandEvent& event);
    bool PersistStateBeforeExit(bool closeDialogs = true);
    void OnAbout(wxCommandEvent& event);
    void OnClose(wxCloseEvent& event);
    void OnSaveNote(wxCommandEvent& event);
    void OnCopyAll(wxCommandEvent& event);
    void OnReplacePaste(wxCommandEvent& event);
    void OnCopyAsFile(const wxString& ext);
    void OnCopyNoteLink(bool asWikiLink);
    void OnNewNoteFromClipboard(wxCommandEvent& event);
    void OnToggleTree(wxCommandEvent& event);
    void TouchNoteAccessTime(int noteID);
    void ScheduleTouchNoteAccessTime(int noteID);
    void OnAccessTimeTimer(wxTimerEvent& event);
    void OnAutoSaveTimer(wxTimerEvent& event);
    void OnActivate(wxActivateEvent& event);
    void OnShowNoteContent(ShowNoteContentEvent& event);
    void OnNoteHistory(wxCommandEvent& event);
    void OnEditTags(wxCommandEvent& event);
    void OnGlobalSettings(wxCommandEvent& event);
    void OnCheckUpdate(wxCommandEvent& event);
    void OnCheckUpdateResponse(wxWebRequestEvent& evt);

    void OnUpdateEditorMenu(wxUpdateUIEvent& event);//编辑器菜单
    void OnUpdateQuickSwitchMenu(wxUpdateUIEvent& event);//特殊：快速切换菜单
    void OnUpdateItemMenu(wxUpdateUIEvent& event);//未分类的菜单项
    void OnUpdateBoolMenu(wxUpdateUIEvent& event);//由bool值确定的，且其他方法会更改bool值的
    void OnToolbarStyleButtonClicked(wxCommandEvent& event);
    void OnSearchAndReplace(wxCommandEvent& event);
    void OnFindSql(wxCommandEvent& event);
    void OnFuzzyQuickSwitch(wxCommandEvent& event);
    void OnCharHook(wxKeyEvent& event);
    void RefreshOutlineChoice();
    void OnFocusChoice(wxMouseEvent& event);
    void OnChoiceSetFocus(wxFocusEvent& event);
    void OnOutlineSelect(wxCommandEvent& event);
    void SyncSystemThemeIfNeeded();
    void OnSysColorChange2(wxSysColourChangedEvent& event);//解决黑暗模式时主题切换时toolbar恢复白色背景的bug
    void OnHttpRequest(wxThreadEvent& event);
    void OnRepairEncoding(wxCommandEvent& event);
};

class FontStylePanel : public wxPopupTransientWindow {
public:
    FontStylePanel(MainFrame* parent, wxSize size);
    void ApplyTheme(bool isDark, bool updateBitmaps = true);
private:
    wxBitmapBundle BuildStyleBundle(int index, bool isDark) const;
    wxSize iconSize;
    wxSize m_svgSize;
    MainFrame* m_parent;
    wxPanel* m_mainPanel = nullptr;
    wxBitmapButton* m_buttons[11] = { nullptr };
};
#endif 

