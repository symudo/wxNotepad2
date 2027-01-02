#include "pch.h"
#include "mainFrame.h"
#include "App.h"
#include "BacklinksPanel.h"
#include "CardMenuActionHelper.h"
#include "Dialogs.h"
#include "FindReplaceBar.h"
#include "FontStylePanel.h"
#include "SettingDialog.h"
#include "AppConfigHelper.h"
#include "ExportPathHelper.h"
#include "HelperCore.h"
#include "ThemeColours.h"
#include "Win32ClipboardHelper.h"
#include "Win32HotkeyHelper.h"
#include "Win32ThemeHelper.h"
#include "WxStringHelper.h"
#include "MongooseServer.h"
#include "MyCardViewPanel.h"
#include "MyTreeCtrl.h"
#include "SVG_ICON.h"
#include "Tray.h"
#include "events.h"

#include <algorithm>
#include <commctrl.h>

void MainFrame::CreatMenuBar() {
    // 文件菜单
    wxMenu* fileMenu = new wxMenu;
    fileMenu->Append(MENU_NEW_FOLDER, L"新建文件夹(&F)\tCtrl-Shift-N");
    fileMenu->Append(MENU_NEW_NOTE, L"新建笔记(&N)\tCtrl-N");
    fileMenu->Append(MENU_NEW_NOTE_FROM_CLIPBOARD, L"从剪贴板新建笔记(&C)\tCtrl-Alt-N", L"将剪贴板中的文本直接存为新笔记");
    fileMenu->Append(MENU_SAVE_NOTE, L"保存(&S)\tCtrl-S");
    fileMenu->AppendSeparator();
    fileMenu->Append(MENU_RENAME_ITEM, L"重命名(&R)\tF2");
    // fileMenu->Append(MENU_PROPERTIES, L"属性\tAlt-Enter");
    fileMenu->AppendSeparator();
    fileMenu->Append(MENU_MOVE_TO_RECYCLE_BIN, L"移动到回收站(&D)");
    fileMenu->Append(MENU_RESTORE_FROM_TRASH, L"从回收站还原(&U)", L"将回收站中的选中项还原到根目录");
    fileMenu->Append(MENU_EXPORT_ITEM, L"导出(&E)...", L"导出当前文件夹或笔记");
    fileMenu->Append(MENU_IMPORT_FOLDER, L"导入文件夹(&I)...");
    fileMenu->Append(MENU_IMPORT_NOTE, L"导入笔记(&M)...");
    fileMenu->AppendSeparator();
    fileMenu->Append(ID_Restart, L"重启(&T)");
    fileMenu->Append(ID_Quit, L"退出(&X)\tAlt-F4");

    // 编辑菜单
    wxMenu* editMenu = new wxMenu;
    editMenu->Append(MENU_UNDO, L"撤销(&U)\tCtrl-Z");
    editMenu->Append(MENU_REDO, L"恢复(&R)\tCtrl-Y");
    editMenu->Append(MENU_RESTORE, L"还原初始内容(&A)", L"还原当前笔记的初始内容");
    editMenu->Append(MENU_NOTE_HISTORY, L"历史版本(&H)...", L"查看、预览并恢复当前笔记的历史版本");
    editMenu->AppendSeparator();
    editMenu->Append(MENU_SELECTALL, L"全选(&S)\tCtrl-A");
    editMenu->Append(MENU_CUT, L"剪切(&T)\tCtrl-X");
    editMenu->Append(MENU_COPY, L"复制(&C)\tCtrl-C");
    editMenu->Append(MENU_PASTE, L"粘贴(&P)\tCtrl-V");
    editMenu->Append(MENU_COPY_ALL, L"复制全文(&W)\tCtrl-Shift-C", L"一键复制当前笔记的全部内容");
    editMenu->Append(MENU_REPLACE_PASTE, L"覆盖粘贴(&O)\tCtrl-Shift-V", L"清空当前笔记并替换为剪贴板内容");
    editMenu->Append(MENU_COPY_AS_TXT, L"复制为 TXT 文件(&K)\tCtrl-Shift-T", L"将当前笔记生成为临时 .txt 文件并复制到剪贴板");
    editMenu->Append(MENU_COPY_AS_MD, L"复制为 MD 文件(&M)\tCtrl-Shift-M", L"将当前笔记生成为临时 .md 文件并复制到剪贴板");
    editMenu->Append(MENU_COPY_WIKILINK, L"复制双链 ([[标题]])", L"复制当前笔记的 [[标题]] 双链到剪贴板");
    editMenu->Append(MENU_COPY_NOTE_URI, L"复制笔记链接 (note://ID)", L"复制当前笔记的 note://ID 链接到剪贴板");
    editMenu->AppendSeparator();
    wxMenu* encodingMenu = new wxMenu;
    // --- Unicode 系列 ---
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_UTF8, L"UTF-8");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_UTF16LE, L"UTF-16 LE");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_UTF16BE, L"UTF-16 BE");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_UTF32LE, L"UTF-32 LE");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_UTF32BE, L"UTF-32 BE");

    // --- 中日韩 (CJK) 系列 ---
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP936, L"GBK / Windows-936");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP950, L"Big5 / Windows-950");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP932, L"Shift-JIS / Windows-932");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_EUC_JP, L"EUC-JP");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP949, L"EUC-KR / Windows-949");

    // --- Windows (CP) 系列 ---
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1250, L"Windows-1250 (Central European)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1251, L"Windows-1251 (Cyrillic)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1252, L"Windows-1252 (Western)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1253, L"Windows-1253 (Greek)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1254, L"Windows-1254 (Turkish)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1255, L"Windows-1255 (Hebrew)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1256, L"Windows-1256 (Arabic)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1257, L"Windows-1257 (Baltic)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP1258, L"Windows-1258 (Vietnamese)");

    // --- ISO-8859 系列 ---
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_1, L"ISO-8859-1 (Latin-1)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_2, L"ISO-8859-2 (Latin-2)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_5, L"ISO-8859-5 (Cyrillic)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_7, L"ISO-8859-7 (Greek)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_9, L"ISO-8859-9 (Turkish)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_11, L"ISO-8859-11 (Thai)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_ISO8859_15, L"ISO-8859-15 (Latin-9)");

    // --- 其他常用 ---
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP437, L"IBM-CP437 (OEM United States)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_CP850, L"IBM-CP850 (OEM Multilingual Latin-1)");
    encodingMenu->Append(MENU_ENCODING_BASE + wxFONTENCODING_KOI8, L"KOI8-R (Russian)");

    wxMenuItem* encodingMenuItem = new wxMenuItem(editMenu, MENU_CHANGE_ENCODING, L"修复编码(&A)", L"如果导入文本乱码，并且原始编码已知", wxITEM_NORMAL, encodingMenu);
    editMenu->Append(encodingMenuItem);

    editMenu->AppendSeparator();
    editMenu->Append(MENU_APPEND_CLIPBOARD, L"监听剪贴板(&L)", L"剪贴板内容将被自动追加到当前笔记中", wxITEM_CHECK)->Check(m_EnableClipboardToSTC);
    editMenu->Append(MENU_SEARCH_REPLACE, L"查找和替换...(&F)\tCtrl-F");
    editMenu->Append(MENU_FIND_SQL, L"查找所有...(&E)\tCtrl-Shift-F", L"在所有笔记中查找");
    editMenu->AppendSeparator();
    wxMenu* lineMenu = new wxMenu;
    lineMenu->Append(MENU_LINE_UP, L"上移当前行(&M)\tCtrl-Shift-Up");
    lineMenu->Append(MENU_LINE_DOWN, L"下移当前行(&O)\tCtrl-Shift-Down");
    lineMenu->AppendSeparator();
    lineMenu->Append(MENU_REMOVE_EMPTYLINE, L"删除空行(&D)");
    lineMenu->Append(MENU_COLLAPSE_EMPTYLINE, L"合并连续空行(&K)");
    lineMenu->Append(MENU_TRIM_LINES, L"去除每行首尾空白(&T)");
    lineMenu->Append(MENU_JOIN_LINES, L"合并为单行(&J)");
    lineMenu->AppendSeparator();
    lineMenu->Append(MENU_LINE_DUPLICATE, L"复制当前行(&C)\tCtrl-D");
    lineMenu->Append(MENU_LINE_DELETE, L"删除当前行(&E)\tCtrl-L");
    wxMenuItem* lineMneuItem = new wxMenuItem(editMenu, MENU_LINE, L"行操作(&I)", "", wxITEM_NORMAL, lineMenu);
    editMenu->Append(lineMneuItem);
    // 插入子菜单
    wxMenu* insertMenu = new wxMenu;
    insertMenu->Append(MENU_INSERT_DATE_TIME1, L"日期和时间(短格式)(&D)", L"如：20/5/04 0:14");
    insertMenu->Append(MENU_INSERT_DATE_TIME2, L"日期和时间(长格式)(&A)\tCtrl-F5", L"如：2020-5-04 0:14");
    insertMenu->Append(MENU_INSERT_DATE_TIME3, L"日期和时间(中文日期)(&T)\tCtrl-Shift-F5", L"如：2020年5月04日 0:14");
    insertMenu->AppendSeparator();
    insertMenu->Append(wxID_ANY, L"插入序号", L"在列编辑模式下插入序号")->Enable(false);
    insertMenu->Append(MENU_INSERT_SERIALS, L"1.2.3.");
    insertMenu->Append(MENU_INSERT_SERIALS_1, L"一.二.三.");
    insertMenu->Append(MENU_INSERT_SERIALS_2, L"①②③");
    insertMenu->Append(MENU_INSERT_SERIALS_3, L"I.II.III.");
    insertMenu->Append(MENU_INSERT_SERIALS_4, L"a.b.c.");
    //insertMenu->Append(MENU_INSERT_SYMBOL, L"符号");

    wxMenuItem* insertMenuItem = new wxMenuItem(editMenu, MENU_INSERT, L"插入(&N)", "", wxITEM_NORMAL, insertMenu);
    editMenu->AppendSeparator();
    editMenu->Append(MENU_EDIT_TAGS, L"编辑标签(&D)...", L"查看和编辑标签");
    editMenu->Append(insertMenuItem);
    editMenu->AppendSeparator();

    wxMenu* styleMenu = new wxMenu;
    styleMenu->Append(MENU_SET_STYLE_DEFAULT, L"清除格式(&C)\tCtrl-`", L"恢复默认格式");
    styleMenu->Append(MENU_SET_STYLE_TITLE, L"标题(&T)\tCtrl-1", L"");
    styleMenu->Append(MENU_SET_STYLE_LEVEL1, L"大纲级别一(&O)\tCtrl-2", L"");
    styleMenu->Append(MENU_SET_STYLE_LEVEL2, L"大纲级别二(&U)\tCtrl-3", L"");
    styleMenu->Append(MENU_SET_STYLE_BOLD, L"粗体(&B)\tCtrl-4", L"");
    styleMenu->Append(MENU_SET_STYLE_ITALICGREY, L"不醒目标记(&N)\tCtrl-5", L"灰色斜体");
    styleMenu->Append(MENU_SET_STYLE_RED, L"红色(&R)\tCtrl-6", L"");
    styleMenu->Append(MENU_SET_STYLE_BLUE, L"蓝色(&L)\tCtrl-7", L"");
    styleMenu->Append(MENU_SET_STYLE_YELLOW_BG, L"黄色背景(&Y)\tCtrl-8", L"");
    styleMenu->Append(MENU_SET_STYLE_PINK_BG, L"洋红色背景(&P)\tCtrl-9", L"");
    styleMenu->Append(MENU_SET_STYLE_LIGHTBLUE_BG, L"浅蓝色背景(&S)\tCtrl-0", L"");
    wxMenuItem* styleMenuItem = new wxMenuItem(editMenu, MENU_SET_STYLE, L"样式(&Y)", "", wxITEM_NORMAL, styleMenu);
    editMenu->Append(styleMenuItem);
    // 导航菜单
    wxMenu* navMenu = new wxMenu;
    navMenu->Append(MENU_TOGGLE_TREE, L"显示目录树(&B)\tCtrl-B", L"折叠或展开左侧目录树面板", wxITEM_CHECK)->Check(m_treeVisible);
    navMenu->Append(MENU_PREV_VIEW, L"上一视图(&L)\tAlt-Left");
    navMenu->Append(MENU_NEXT_VIEW, L"下一视图(&X)\tAlt-Right");
    navMenu->Append(MENU_EXPAND_ALL, L"展开所有(&E)\tCtrl-Shift-E");
    navMenu->Append(MENU_COLLAPSE_ALL, L"折叠所有(&C)\tCtrl-Alt-C");
    navMenu->AppendSeparator();
    navMenu->Append(MENU_FUZZY_QUICK_SWITCH, L"快速跳转笔记(&O)\tCtrl-O", L"模糊搜索并快速跳转到任意笔记");

    // 快速切换功能
    wxMenu* quickSwitchMenu = new wxMenu;
    wxMenu* deleteHotkeyMenu = new wxMenu;
    wxMenu* assignHotkeyMenu = new wxMenu;
    for (int i = 0; i < 9; ++i) {
        quickSwitchMenu->Append(MENU_QUICK_SWITCH_BASE + i, wxString::Format(L"快速切换 %d\tAlt-%d", i + 1, i + 1));
        deleteHotkeyMenu->Append(MENU_DELETE_HOTKEY_BASE + i, wxString::Format(L"删除热键 %d", i + 1));
        assignHotkeyMenu->Append(MENU_ASSIGN_HOTKEY_BASE + i, wxString::Format(L" %d", i + 1));
        // 直接按 Alt+1..9 快捷键触发时可能未经过 OnUpdateQuickSwitchMenu，必须显式校验节点有效性
        Bind(wxEVT_MENU, [this, i](wxCommandEvent&) {
            int targetId = this->m_quickSwitchMenuIds[i];
            if (targetId <= 0 || !this->m_tree) return;
            auto it = this->m_tree->m_idToItem.find(targetId);
            if (it != this->m_tree->m_idToItem.end() && it->second.IsOk()) {
                this->m_tree->SelectItem(it->second);
            }
            }, MENU_QUICK_SWITCH_BASE + i);
        Bind(wxEVT_MENU, [this, i](wxCommandEvent&) {
            wxTreeItemId selectedItem = this->m_tree->GetSelection();
            if (selectedItem.IsOk()) {
                MyTreeItemData* data = static_cast<MyTreeItemData*>(this->m_tree->GetItemData(selectedItem));
                if (data && data->GetID() > 0) {
                    this->m_quickSwitchMenuIds[i] = data->GetID();
                }
            }
            }, MENU_ASSIGN_HOTKEY_BASE + i);
        Bind(wxEVT_MENU, [this, i](wxCommandEvent&) {this->m_quickSwitchMenuIds[i] = 0; }, MENU_DELETE_HOTKEY_BASE + i);
    }
    wxMenuItem* quckSwitchItem = new wxMenuItem(navMenu, MENU_QUICK_SWITCH, L"快速切换(&F)", L"快速切换到已分配热键的节点", wxITEM_NORMAL, quickSwitchMenu);
    wxMenuItem* assignHotkeyItem = new wxMenuItem(navMenu, MENU_ASSIGN_HOTKEY, L"分配热键(&A)", L"为当前所选节点分配一个热键", wxITEM_NORMAL, assignHotkeyMenu);
    wxMenuItem* deleteHotkeyItem = new wxMenuItem(navMenu, MENU_DELETE_HOTKEY, L"删除热键(&D)", L"删除已设置的热键", wxITEM_NORMAL, deleteHotkeyMenu);
    navMenu->Append(quckSwitchItem);
    navMenu->Append(assignHotkeyItem);
    navMenu->Append(deleteHotkeyItem);
    navMenu->AppendSeparator();
    navMenu->Append(MENU_SHOW_TAGS, L"显示标签(&N)", "", wxITEM_CHECK)->Check(m_showTags);
    navMenu->Append(MENU_SHOW_RECENT, L"显示最近(&R)", "", wxITEM_CHECK)->Check(m_showRecent);
    navMenu->AppendSeparator();
    navMenu->Append(MENU_EMPTY_RECYCLE_BIN, L"清空回收站(&M)");

    // 选项菜单
    wxMenu* toolsMenu = new wxMenu;
    toolsMenu->Append(MENU_AUTO_LINEBREAK, L"自动换行(&A)", "", wxITEM_CHECK)->Check(m_autoLineBreak);
    toolsMenu->Append(MENU_SHOW_MATCHES_INDICATOR, L"高亮选中匹配(&H)", L"在编辑器中高亮与选中匹配的文本，禁用此功能可以提高性能", wxITEM_CHECK)->Check(m_showMatchesIndicator);
    wxMenu* symbolMenu = new wxMenu;
    symbolMenu->Append(MENU_SHOW_WHITESPACE, L"显示空格和制表符(&S)", "", wxITEM_CHECK)->Check(false);
    symbolMenu->Append(MENU_SHOW_EOL, L"显示换行符(&H)", "", wxITEM_CHECK)->Check(false);
    wxMenuItem* symbolMenuItem = new wxMenuItem(toolsMenu, MENU_SHOW_SYMBOL, L"显示符号(&S)", "", wxITEM_NORMAL, symbolMenu);
    toolsMenu->Append(symbolMenuItem);

    toolsMenu->AppendSeparator();
    toolsMenu->Append(MENU_ALWAYS_TOP, L"切换总在最前(&P)", "", wxITEM_CHECK)->Check(m_PinToTop);
    toolsMenu->Append(MENU_NET_SERVER, L"启用网络功能(&N)", L"启用网络监听", wxITEM_CHECK)->Check(m_enableNetServer);
    toolsMenu->Append(MENU_OPEN_SETUP_PAGE, L"打开网页剪藏配置页(&W)", L"在默认浏览器中打开本地网页剪藏配置页面");
    toolsMenu->AppendSeparator();
    toolsMenu->Append(MENU_GLOBAL_SETTINGS, L"全局设置(&G)...");
    toolsMenu->Append(MENU_EDIT_CONFIGFILE, L"编辑配置文件(&E)");
    //toolsMenu->Append(MENU_WINDOW_SNAP, L"窗口吸附", "", wxITEM_CHECK);
    //toolsMenu->Append(MENU_TOOLBAR_DISPLAY, L"工具栏显示", "", wxITEM_CHECK);
    //toolsMenu->AppendSeparator();
    //toolsMenu->Append(MENU_SETTINGS, L"设置...");

    // 帮助菜单
    wxMenu* helpMenu = new wxMenu;
    helpMenu->Append(MENU_HELP_TOPICS, L"帮助主题(&H)\tF1");
    helpMenu->Append(MENU_CHECK_UPDATE, L"检查更新(&U)...");
    helpMenu->Append(ID_About, L"关于(&A)...");

    // 创建菜单栏
    wxMenuBar* menuBar = new wxMenuBar;
    menuBar->Append(fileMenu, L"文件(&F)");
    menuBar->Append(editMenu, L"编辑(&E)");
    menuBar->Append(navMenu, L"导航(&N)");
    menuBar->Append(toolsMenu, L"设置(&S)");
    menuBar->Append(helpMenu, L"帮助(&H)");

    SetMenuBar(menuBar);
}

void MainFrame::CreateMyToolBar() {
    wxConfigBase* config = wxConfigBase::Get();
    auto ToolbariconSize = config->ReadLong("Toolbar/IconSize", 32);
    if (ToolbariconSize < 16 || ToolbariconSize>256)ToolbariconSize = 32;
    auto Size_i = wxSize(ToolbariconSize, ToolbariconSize);

    wxToolBar* toolBar = CreateToolBar();
    wxBitmapBundle bundle;
    const char* color = GetMyAppInstance()->GetThemeColor();
    char buff[4096];

    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_toggle_sidebar, color, 73), Size_i);
    toolBar->AddTool(MENU_TOGGLE_TREE, L"显示目录树", bundle, L"折叠/展开左侧目录树 (Ctrl+B)", wxITEM_CHECK);
    toolBar->ToggleTool(MENU_TOGGLE_TREE, m_treeVisible);
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_new_note, color, 73), Size_i);
    toolBar->AddTool(MENU_NEW_NOTE, L"新建笔记", bundle, L"新建笔记");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_new_folder, color, 73), Size_i);
    toolBar->AddTool(MENU_NEW_FOLDER, L"新建文件夹", bundle, L"新建文件夹");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_tag, color, 73), Size_i);
    toolBar->AddTool(MENU_EDIT_TAGS, L"编辑标签...", bundle, L"查看和编辑标签");
    toolBar->AddSeparator();
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_clipboard_watch, color, 73), Size_i);
    toolBar->AddTool(MENU_APPEND_CLIPBOARD, L"监听剪贴板", bundle, L"自动将剪贴板新内容追加到当前笔记", wxITEM_CHECK);
    toolBar->ToggleTool(MENU_APPEND_CLIPBOARD, m_EnableClipboardToSTC);
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_font_style, color, 73), Size_i);
    toolBar->AddTool(TOOLBAR_SET_STYLE, L"设置样式", bundle, L"设置选中文本样式");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_undo, color, 73), Size_i);
    toolBar->AddTool(MENU_UNDO, L"撤销", bundle, L"撤销");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_redo, color, 73), Size_i);
    toolBar->AddTool(MENU_REDO, L"重做", bundle, L"重做");
    //bundle = wxBitmapBundle::FromSVG(icon_restore_note, Size_i);
    //toolBar->AddTool(MENU_RESTORE, L"还原初始内容", bundle, L"还原初始内容");
    toolBar->AddSeparator();
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_last_view, color, 73), Size_i);
    toolBar->AddTool(MENU_PREV_VIEW, L"上一视图", bundle, L"上一视图 (Alt+Left)");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_next_view, color, 73), Size_i);
    toolBar->AddTool(MENU_NEXT_VIEW, L"下一视图", bundle, L"下一视图 (Alt+Right)");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_pin, color, 73), Size_i);
    toolBar->AddTool(MENU_ALWAYS_TOP, L"总在最前", bundle, L"总在最前", wxITEM_CHECK);

    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_search, color, 73), Size_i);
    toolBar->AddTool(MENU_SEARCH_REPLACE, L"查找替换", bundle, L"查找和替换");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_database_search, color, 73), Size_i);
    toolBar->AddTool(MENU_FIND_SQL, L"查找所有", bundle, L"在所有笔记中查找");
    toolBar->AddSeparator();
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_copy_all, color, 73), Size_i);
    toolBar->AddTool(MENU_COPY_ALL, L"复制全文", bundle, L"一键复制当前笔记全文 (Ctrl+Shift+C)");
    bundle = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_replace_paste, color, 73), Size_i);
    toolBar->AddTool(MENU_REPLACE_PASTE, L"覆盖粘贴", bundle, L"清空当前笔记并替换为剪贴板内容 (Ctrl+Shift+V)");


    bool hideNavbar = config->ReadBool("Toolbar/HideNavbar", false);
    if (!hideNavbar) {
        toolBar->AddStretchableSpace();
        m_labelNav = new wxStaticText(toolBar, wxID_ANY, L"跳转到: ");
        toolBar->AddControl(m_labelNav);
        m_Choice = new wxChoice(toolBar, ID_Choice, wxDefaultPosition, wxSize(FromDIP(240), -1), wxArrayString());
        toolBar->AddControl(m_Choice);
    }

    toolBar->Realize(); // 确保工具栏被正确创建和显示
}

MainFrame::MainFrame(const wxString& title) : wxFrame(NULL, wxID_ANY, title) {
#if (defined(_DEBUG) || defined(DEBUG)) && !defined(NDEBUG)
    wxLogWindow* logWindow = new wxLogWindow(this, "Log", true, false);
    wxLog::SetActiveTarget(logWindow);
#endif

    wxConfigBase* config = wxConfigBase::Get();
    m_closeToTray = config->ReadBool("MainWindow/CloseToTray", true);
    m_minimizeToTray = config->ReadBool("MainWindow/MinimizeToTray", true);
    m_showRecent = config->ReadBool("Tree/ShowRecent", true);
    m_showTags = config->ReadBool("Tree/ShowTags", true);
    m_ClipboardGetMoreInfo = config->ReadBool("Scintilla/ClipboardGetMoreInfo", false);
    m_autoLineBreak = config->ReadBool("Scintilla/AutoLineBreak", true);
    m_showMatchesIndicator = config->ReadBool("Scintilla/ShowMatchesIndicator", true);
    m_recentMaxCount = config->ReadLong("Tree/RecentMaxCount", 10);
    if (m_recentMaxCount < 5)m_recentMaxCount = 5;
    m_autoSaveDelayMs = NormalizeAutoSaveDelayMs(config->ReadLong("Scintilla/AutoSaveDelayMs", 1000));
    m_revisionConfig.snapshotIntervalMinutes = NoteRevision::NormalizeRevisionIntervalMinutes(
        config->ReadLong("History/SnapshotIntervalMinutes", NoteRevision::kDefaultSnapshotIntervalMinutes));
    m_revisionConfig.maxRevisionsPerNote = NoteRevision::NormalizeRevisionMaxCount(
        config->ReadLong("History/MaxRevisionsPerNote", NoteRevision::kDefaultMaxRevisionsPerNote));
    m_revisionConfig.retentionDays = NoteRevision::NormalizeRevisionRetentionDays(
        config->ReadLong("History/RetentionDays", NoteRevision::kDefaultRetentionDays));
    for (int i = 0; i < 9; ++i) {
        m_quickSwitchMenuIds[i] = config->ReadLong("Shortcuts/Shortcut" + std::to_string(i + 1), 0);
    }
    //剪贴板监听黑名单
    SetClipboardBlackList();

    wxIconBundle appIcons = LoadAppIconBundle();
    if (!appIcons.IsEmpty()) {
        SetIcons(appIcons);
    }
    // 设置窗口大小和位置（校验目标矩形是否落在任一当前显示器可见区域内，避免拔掉副屏后窗口落到屏外）
    int x = config->ReadLong("MainWindow/X", 100);
    int y = config->ReadLong("MainWindow/Y", 100);
    int width = config->ReadLong("MainWindow/Width", 800);
    int height = config->ReadLong("MainWindow/Height", 600);
    if (width < 200) width = 800;
    if (height < 150) height = 600;
    RECT savedRect{ x, y, x + width, y + height };
    if (::MonitorFromRect(&savedRect, MONITOR_DEFAULTTONULL) != nullptr) {
        SetSize(x, y, width, height);
    } else {
        SetSize(width, height);
        Centre();
    }

    InitUI();
    InitBind();
    m_hMainFrame = (HWND)this->GetHandle();
    // 窗口显示前预先套用主框架与容器主题（跳过已由子控件构造期完成的图标光栅化与样式刷新）
    ApplyTheme(GetMyAppInstance()->GetDarkMode(), true);
    // 选中上次节点（事件将在 ShowPreRendered 的 DWM Cloak 保护下且完成最终布局后同步消费，避免大文件二次换行重排）
    m_tree->SelectItem(m_tree->GetCurrentItem());

    m_autoSaveTimer.SetOwner(this, ID_TIMER_AUTOSAVE);
    m_accessTimeTimer.SetOwner(this, ID_TIMER_ACCESS_TIME);
    RegisterGlobalHotkey();
    //快捷键
    wxAcceleratorEntry entry[5];
    entry[0].Set(wxACCEL_NORMAL, WXK_F10, ID_HOTKEY_SETNAME);
    entry[1].Set(wxACCEL_NORMAL, WXK_F3, ID_HOTKEY_FOCUSTREE);
    entry[2].Set(wxACCEL_NORMAL, WXK_F4, ID_HOTKEY_FOCUSEDITOR);
    entry[3].Set(wxACCEL_CTRL, static_cast<int>('O'), MENU_FUZZY_QUICK_SWITCH);
    entry[4].Set(wxACCEL_CTRL, static_cast<int>('P'), MENU_FUZZY_QUICK_SWITCH);
    wxAcceleratorTable accel(5, entry);
    SetAcceleratorTable(accel);
    m_server = new MongooseServer(this);
    CleanupClipboardTempFiles(3, 600);

    if (GetMyAppInstance()->GetEnableNetServer()) {
        m_enableNetServer = StartServer(false);
        if (wxMenuBar* mb = GetMenuBar()) {
            mb->Check(MENU_NET_SERVER, m_enableNetServer);
        }
    }
}

MainFrame::~MainFrame() {
    m_exiting = true;
    m_autoSaveTimer.Stop();
    m_accessTimeTimer.Stop();
    if (m_updateRequest.IsOk()) {
        m_updateRequest.Cancel();
        m_updateRequest = wxWebRequest();
    }
    UnregisterGlobalHotKey();
    // 析构期直接移除 Win32 剪贴板监听，避免访问正在销毁的状态栏/工具栏
    if (m_EnableClipboardToSTC && m_hMainFrame) {
        ::RemoveClipboardFormatListener(m_hMainFrame);
        m_EnableClipboardToSTC = false;
    }
    if (m_server) {
        delete m_server;
        m_server = nullptr;
    }
    delete m_trayIcon;
    delete m_ClipboardBlackList;
    delete m_stylePopup;
}

// 初始化UI元素
void MainFrame::InitUI() {
    wxConfigBase* config = wxConfigBase::Get();

    // --- 拆分窗口 ---
    m_splitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
    m_splitter->SetMinimumPaneSize(FromDIP(40)); // 设置最小窗格大小

    // 左侧：树形控件
    m_tree = new MyTreeCtrl(m_splitter, this, ID_TreeCtrl, wxDefaultPosition, wxDefaultSize,
        wxTR_HIDE_ROOT | wxTR_EDIT_LABELS | wxTR_HAS_BUTTONS | wxTR_LINES_AT_ROOT | wxTR_TWIST_BUTTONS);
    m_tree->InitFunctions();
    // 右侧：Simplebook
    m_simplebook = new wxSimplebook(m_splitter, ID_Notebook);
    m_editorPage = new wxPanel(m_simplebook, wxID_ANY);
    m_trashBanner = new wxPanel(m_editorPage, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_SIMPLE);
    m_trashBannerLabel = new wxStaticText(m_trashBanner, wxID_ANY, L"此笔记位于回收站中（只读），还原后即可编辑。");
    m_trashRestoreBtn = new wxButton(m_trashBanner, wxID_ANY, L"还原笔记", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    wxBoxSizer* trashBannerSizer = new wxBoxSizer(wxHORIZONTAL);
    trashBannerSizer->Add(m_trashBannerLabel, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, FromDIP(6));
    trashBannerSizer->Add(m_trashRestoreBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(4));
    m_trashBanner->SetSizer(trashBannerSizer);
    m_trashBanner->Hide();

    m_scintilla = new MySTC(m_editorPage, this, ID_Scintilla);
    m_findBar = new FindReplaceBar(m_editorPage, m_scintilla);
    m_findBar->Hide();
    m_backlinksPanel = new BacklinksPanel(m_editorPage, [this](int pathId) {
        NavigateToNoteById(pathId);
    });
    m_backlinksPanel->SetExpanded(config->ReadBool("Scintilla/BacklinksExpanded", true));
    wxBoxSizer* editorSizer = new wxBoxSizer(wxVERTICAL);
    editorSizer->Add(m_trashBanner, 0, wxEXPAND);
    editorSizer->Add(m_findBar, 0, wxEXPAND);
    editorSizer->Add(m_scintilla, 1, wxEXPAND);
    editorSizer->Add(m_backlinksPanel, 0, wxEXPAND);
    m_editorPage->SetSizer(editorSizer);

    m_cardViewPanel = new MyCardViewPanel(m_simplebook, ID_CardViewPanel);
    m_simplebook->AddPage(m_cardViewPanel, L"列表视图");
    m_simplebook->AddPage(m_editorPage, L"笔记编辑");

    // 设置拆分窗口的左右视图
    int width_splitter = config->ReadLong("MainWindow/Width_Splitter", 400);
    if (width_splitter < FromDIP(40)) width_splitter = FromDIP(240);
    m_savedSplitterPos = width_splitter;
    m_splitter->SplitVertically(m_tree, m_simplebook, width_splitter);

    // 设置主窗口的布局为拆分窗口
    wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(m_splitter, 1, wxEXPAND | wxALL, 0);
    SetSizer(sizer);
    sizer->Layout();

    CreatMenuBar();
    CreateMyToolBar();
    //m_statusBar = new MyStatBar(this);
    m_statusBar = new wxStatusBar(this);
    m_statusBar->SetFieldsCount(3);
    int widths[3] = { -2, -1,-1 };
    m_statusBar->SetStatusWidths(3, widths);
    SetStatusBar(m_statusBar);
    m_trayIcon = new MyTrayIcon(this);

}

void MainFrame::InitBind() {
    //控件事件
    Bind(EVT_SHOW_NOTE_CONTENT, &MainFrame::OnShowNoteContent, this);
    Bind(EVT_CARD_LEFT_DCLICK, &MyTreeCtrl::OnMyCardViewPanelDClick, m_tree);
    Bind(EVT_CARD_CONTEXT_MENU, &MyTreeCtrl::OnMyCardViewPanelContextMenu, m_tree);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnNewTag, m_tree, MENU_NEW_TAG);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnHideSearch, m_tree, MENU_HIDE_SEARCH);
    m_tree->InitBind();
    //工具栏控件事件
    if (m_Choice) {
        m_Choice->Bind(wxEVT_ENTER_WINDOW, &MainFrame::OnFocusChoice, this);
        m_Choice->Bind(wxEVT_SET_FOCUS, &MainFrame::OnChoiceSetFocus, this);
        m_Choice->Bind(wxEVT_LEFT_DOWN, &MainFrame::OnFocusChoice, this);
        m_Choice->Bind(wxEVT_CHOICE, &MainFrame::OnOutlineSelect, this);
    }
    Bind(wxEVT_TOOL, &MainFrame::OnToolbarStyleButtonClicked, this, TOOLBAR_SET_STYLE);
    //窗口事件
    Bind(wxEVT_CLOSE_WINDOW, &MainFrame::OnClose, this);
    Bind(wxEVT_ICONIZE, [this](wxIconizeEvent&) {if (IsIconized() && m_minimizeToTray) { if (m_tree) { m_tree->CommitPendingLabelEdit(); } FlushAutoSave(); FlushPendingAccessTime(); Hide(); }; });
    Bind(wxEVT_ACTIVATE, &MainFrame::OnActivate, this);
    Bind(wxEVT_TIMER, &MainFrame::OnAutoSaveTimer, this, ID_TIMER_AUTOSAVE);
    Bind(wxEVT_TIMER, &MainFrame::OnAccessTimeTimer, this, ID_TIMER_ACCESS_TIME);
    Bind(wxEVT_QUERY_END_SESSION, [this](wxCloseEvent& event) {
        PersistStateBeforeExit(false);
        event.Skip();
    });
    Bind(wxEVT_END_SESSION, [this](wxCloseEvent&) { OnExit(); });
    // 检查更新回调（只绑定一次，避免重复弹窗）
    Bind(wxEVT_WEBREQUEST_STATE, &MainFrame::OnCheckUpdateResponse, this);

    //文件菜单
    Bind(wxEVT_MENU, &MyTreeCtrl::OnNewFolder, m_tree, MENU_NEW_FOLDER);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnNewNote, m_tree, MENU_NEW_NOTE);
    Bind(wxEVT_MENU, &MainFrame::OnNewNoteFromClipboard, this, MENU_NEW_NOTE_FROM_CLIPBOARD);
    Bind(wxEVT_MENU, &MainFrame::OnSaveNote, this, MENU_SAVE_NOTE);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnRenameItem, m_tree, MENU_RENAME_ITEM);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnExportItem, m_tree, MENU_EXPORT_ITEM);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnImportFolder, m_tree, MENU_IMPORT_FOLDER);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnImportNote, m_tree, MENU_IMPORT_NOTE);
    //Bind(wxEVT_MENU, &MyTreeCtrl::OnProperties, this, MENU_PROPERTIES);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnRemoveToTrash, m_tree, MENU_MOVE_TO_RECYCLE_BIN);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnRestoreFromTrash, m_tree, MENU_RESTORE_FROM_TRASH);
    if (m_trashRestoreBtn) {
        m_trashRestoreBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent& evt) {
            if (m_tree) {
                m_tree->OnRestoreFromTrash(evt);
            }
        });
    }
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {OnRestart(); }, ID_Restart);
    Bind(wxEVT_MENU, &MainFrame::OnQuit, this, ID_Quit);

    //编辑菜单
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {if (!m_scintilla->CanUndo()) return; m_scintilla->Undo(); }, MENU_UNDO);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {if (!m_scintilla->CanRedo()) return; m_scintilla->Redo(); }, MENU_REDO);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_tree->RestoreNoteContent(); }, MENU_RESTORE);
    Bind(wxEVT_MENU, &MainFrame::OnNoteHistory, this, MENU_NOTE_HISTORY);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->SelectAll(); }, MENU_SELECTALL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {if (!m_scintilla->CanCut()) { m_scintilla->LineCut(); return; } m_scintilla->Cut(); }, MENU_CUT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->CopyAllowLine(); }, MENU_COPY);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {if (!m_scintilla->CanPaste()) return; m_scintilla->Paste(); }, MENU_PASTE);
    Bind(wxEVT_MENU, &MainFrame::OnCopyAll, this, MENU_COPY_ALL);
    Bind(wxEVT_MENU, &MainFrame::OnReplacePaste, this, MENU_REPLACE_PASTE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnCopyAsFile(L"txt"); }, MENU_COPY_AS_TXT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnCopyAsFile(L"md"); }, MENU_COPY_AS_MD);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnCopyNoteLink(true); }, MENU_COPY_WIKILINK);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnCopyNoteLink(false); }, MENU_COPY_NOTE_URI);
    Bind(wxEVT_MOVE, [this](wxMoveEvent& event) {
        if (m_scintilla) {
            m_scintilla->HideWikiLinkPopup();
        }
        event.Skip();
    });
    Bind(wxEVT_ICONIZE, [this](wxIconizeEvent& event) {
        if (m_scintilla) {
            m_scintilla->HideWikiLinkPopup();
        }
        event.Skip();
    });
    Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& event) {
        if (!event.GetActive() && m_scintilla) {
            m_scintilla->HideWikiLinkPopup();
        }
        event.Skip();
    });
    Bind(wxEVT_MENU, &MainFrame::OnRepairEncoding, this, MENU_ENCODING_BASE, MENU_ENCODING_TOP);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {EnableClipboardListener(!m_EnableClipboardToSTC); }, MENU_APPEND_CLIPBOARD);
    Bind(wxEVT_MENU, &MainFrame::OnSearchAndReplace, this, MENU_SEARCH_REPLACE);
    Bind(wxEVT_MENU, &MainFrame::OnFindSql, this, MENU_FIND_SQL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->RemoveEmptyLines(); }, MENU_REMOVE_EMPTYLINE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->CollapseEmptyLines(); }, MENU_COLLAPSE_EMPTYLINE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->TrimLines(); }, MENU_TRIM_LINES);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->JoinLines(); }, MENU_JOIN_LINES);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->SwitchLine(true); }, MENU_LINE_UP);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->SwitchLine(false); }, MENU_LINE_DOWN);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { if (m_scintilla && !m_scintilla->GetReadOnly()) m_scintilla->LineDuplicate(); }, MENU_LINE_DUPLICATE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { if (m_scintilla && !m_scintilla->GetReadOnly()) m_scintilla->LineDelete(); }, MENU_LINE_DELETE);
    Bind(wxEVT_MENU, [this](wxCommandEvent& event) {m_scintilla->InsertDateTime(event.GetId() - MENU_INSERT_DATE_TIME1 + 1); }, MENU_INSERT_DATE_TIME1, MENU_INSERT_DATE_TIME3);
    Bind(wxEVT_MENU, [this](wxCommandEvent& event) {
        wxArrayString serials;
        switch (event.GetId()) {
        case MENU_INSERT_SERIALS:
            serials = { L"1.",L"2.",L"3.",L"4.",L"5.",L"6.",L"7.",L"8.",L"9.",L"10.",L"11.",L"12.",L"13.",L"14.",L"15.",L"16.",L"17.",L"18.",L"19.",L"20." }; break;
        case MENU_INSERT_SERIALS_1:
            serials = { L"一.",L"二.",L"三.",L"四.",L"五.",L"六.",L"七.",L"八.",L"九.",L"十.",L"十一.",L"十二.",L"十三.",L"十四.",L"十五.",L"十六.",L"十七.",L"十八.",L"十九.",L"二十." }; break;
        case MENU_INSERT_SERIALS_2:
            serials = { L"①",L"②",L"③",L"④",L"⑤",L"⑥",L"⑦",L"⑧",L"⑨",L"⑩" }; break;
        case MENU_INSERT_SERIALS_3:
            serials = { L"I.", L"II.", L"III.", L"IV.", L"V.", L"VI.", L"VII.", L"VIII.", L"IX.", L"X.", L"XI.", L"XII.", L"XIII.", L"XIV.", L"XV.", L"XVI.", L"XVII.", L"XVIII.", L"XIX.", L"XX." }; break;
        case MENU_INSERT_SERIALS_4:
            serials = { L"a.",L"b.",L"c.",L"d.",L"e.",L"f.",L"g.",L"h.",L"i.",L"j.",L"k.",L"l.",L"m.",L"n.",L"o.",L"p.",L"q.",L"r.",L"s.",L"t.",L"u.",L"v.",L"w.",L"x.",L"y.",L"z." }; break;
        }
        m_scintilla->InsertSerials(serials);
        }, MENU_INSERT_SERIALS, MENU_INSERT_SERIALS_4);
    Bind(wxEVT_MENU, [this](wxCommandEvent& event) {m_scintilla->SetStyleForSelected(event); }, MENU_SET_STYLE_DEFAULT, MENU_SET_STYLE_LEVEL2);
    Bind(wxEVT_MENU, &MainFrame::OnEditTags, this, MENU_EDIT_TAGS);
    //导航菜单
    Bind(wxEVT_MENU, &MainFrame::OnToggleTree, this, MENU_TOGGLE_TREE);
    Bind(wxEVT_MENU, &MainFrame::OnFuzzyQuickSwitch, this, MENU_FUZZY_QUICK_SWITCH);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { if (m_tree) m_tree->SelectPrevItem(); }, MENU_PREV_VIEW);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { if (m_tree) m_tree->SelectNextItem(); }, MENU_NEXT_VIEW);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_tree->ExpandAll(); }, MENU_EXPAND_ALL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_tree->CollapseAll(); }, MENU_COLLAPSE_ALL);
    Bind(wxEVT_MENU, [this](wxCommandEvent& event) {if (m_showTags) { m_tree->OnHideTags(event); } else { m_tree->OnShowTags(event); }}, MENU_SHOW_TAGS);
    Bind(wxEVT_MENU, [this](wxCommandEvent& event) {if (m_showRecent) { m_tree->OnHideRecent(event); } else { m_tree->OnShowRecent(event); }}, MENU_SHOW_RECENT);
    Bind(wxEVT_MENU, &MyTreeCtrl::OnEmptyRecycleBin, m_tree, MENU_EMPTY_RECYCLE_BIN);

    //工具菜单
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {SetWindowStyleFlag(GetWindowStyleFlag() ^ wxSTAY_ON_TOP); m_PinToTop = !m_PinToTop; }, MENU_ALWAYS_TOP);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->SetWrapMode(2 * !m_autoLineBreak); m_autoLineBreak = !m_autoLineBreak; }, MENU_AUTO_LINEBREAK);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_showMatchesIndicator = !m_showMatchesIndicator; }, MENU_SHOW_MATCHES_INDICATOR);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->SetViewWhiteSpace(m_scintilla->GetViewWhiteSpace() ^ 1); }, MENU_SHOW_WHITESPACE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_scintilla->SetViewEOL(!m_scintilla->GetViewEOL()); }, MENU_SHOW_EOL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (!m_enableNetServer) {
            m_enableNetServer = StartServer(true);
        } else {
            m_enableNetServer = false;
            if (m_server) {
                m_server->Stop();
            }
            SetStatusText(L"网络服务已停止", 0);
        }
        PersistNetServerEnabled(m_enableNetServer);
        }, MENU_NET_SERVER);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        OpenWebClipperSetupPage(this);
        }, MENU_OPEN_SETUP_PAGE);
    Bind(wxEVT_MENU, &MainFrame::OnGlobalSettings, this, MENU_GLOBAL_SETTINGS);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {auto app = GetMyAppInstance(); wxLaunchDefaultApplication(app->GetConfigFilePath()); }, MENU_EDIT_CONFIGFILE);
    //帮助菜单
    Bind(wxEVT_MENU, &MainFrame::OnAbout, this, ID_About);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        wxFileName exePath(wxStandardPaths::Get().GetExecutablePath());
        wxString helpPath = exePath.GetPath() + wxFileName::GetPathSeparator() + L"wxNotepad2帮助.md";
        wxLaunchDefaultApplication(helpPath);
    }, MENU_HELP_TOPICS);
    Bind(wxEVT_MENU, &MainFrame::OnCheckUpdate, this, MENU_CHECK_UPDATE);
    //UpdateUI事件
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& event) {
        event.Enable(m_tree && m_tree->CanSelectPrevItem());
    }, MENU_PREV_VIEW);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& event) {
        event.Enable(m_tree && m_tree->CanSelectNextItem());
    }, MENU_NEXT_VIEW);
    Bind(wxEVT_UPDATE_UI, &MainFrame::OnUpdateQuickSwitchMenu, this, MENU_QUICK_SWITCH_BASE, MENU_ASSIGN_HOTKEY_BASE + 50);
    Bind(wxEVT_UPDATE_UI, &MainFrame::OnUpdateEditorMenu, this, MENU_UNDO, MENU_SET_STYLE_LEVEL2);//仅笔记节点（不包括回收站的），编辑菜单和sci显示设置
    Bind(wxEVT_UPDATE_UI, &MainFrame::OnUpdateItemMenu, this, MENU_RENAME_ITEM, MENU_EXPORT_ITEM);//笔记和文件夹（不包括回收站的）
    Bind(wxEVT_UPDATE_UI, &MainFrame::OnUpdateBoolMenu, this, MENU_SHOW_TAGS, MENU_TOGGLE_TREE);
    //快捷键
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (m_simplebook->GetSelection() != ID_ScintillaPage) return;
        wxString name = SanitizeName(m_scintilla->GetSelectedText());
        if (name.IsEmpty()) return;
        m_tree->RenameCurrentItem(name);
        }, ID_HOTKEY_SETNAME);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {m_tree->SetFocus(); }, ID_HOTKEY_FOCUSTREE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { if (m_simplebook->GetSelection() != ID_ScintillaPage) return; m_scintilla->SetFocus(); }, ID_HOTKEY_FOCUSEDITOR);

    Bind(wxEVT_CHAR_HOOK, &MainFrame::OnCharHook, this);
    //网络请求
    Bind(wxEVT_THREAD, &MainFrame::OnHttpRequest, this, EVT_HTTP_REQUEST);
}

void MainFrame::UpdateTrashBanner(bool show) {
    if (!m_trashBanner) return;
    if (m_trashBanner->IsShown() != show) {
        m_trashBanner->Show(show);
        if (m_editorPage) {
            m_editorPage->Layout();
        }
    }
}

void MainFrame::switchToCardViewPanel() {
    ResetAutoSaveSession();
    UpdateTrashBanner(false);
    if (m_findBar) {
        m_findBar->InvalidateCache();
        if (m_findBar->IsShown()) {
            m_findBar->Hide();
            if (m_editorPage) m_editorPage->Layout();
        }
    }
    if (m_scintilla) {
        m_scintilla->HideWikiLinkPopup();
    }
    if (m_backlinksPanel) {
        m_backlinksPanel->ClearBacklinks();
    }
    m_cardViewPanel->ClearView();
    m_simplebook->SetSelection(ID_CardViewPage);
    wxString tmp = " ";
    SetStatusText(tmp, 1);
    SetStatusText(tmp, 2);
    if (m_Choice)m_Choice->Disable();
}

void MainFrame::switchToScintillaCtrl() {
    m_simplebook->SetSelection(ID_ScintillaPage);
    if (m_Choice)m_Choice->Enable();
}

bool MainFrame::PersistStateBeforeExit(bool closeDialogs) {
    if (m_tree) {
        m_tree->CommitPendingLabelEdit();
    }
    FlushAutoSave(true);
    FlushPendingAccessTime();
    ResetAutoSaveSession();
    // 快照遍历并按模态/非模态区分关闭所有对话框，避免活链表迭代器失效与非模态 EndModal 断言
    bool hadModalDialog = false;
    if (closeDialogs) {
        std::vector<wxDialog*> dialogsToClose;
        for (wxWindow* win : wxTopLevelWindows) {
            wxDialog* dlg = wxDynamicCast(win, wxDialog);
            if (dlg && dlg != static_cast<wxWindow*>(this) && dlg->IsShown()) {
                dialogsToClose.push_back(dlg);
            }
        }
        for (wxDialog* dlg : dialogsToClose) {
            if (!dlg->IsShown()) continue;
            _wxLogMessage(L"主窗口关闭时强制关闭对话框: %s", dlg->GetTitle());
            if (dlg->IsModal()) {
                hadModalDialog = true;
                dlg->EndModal(wxID_CANCEL);
            } else {
                dlg->Close(true);
            }
        }
    }

    //使用临时config，避免覆盖程序运行过程中的对配置的手动修改
    auto App = GetMyAppInstance();
    wxFileConfig config{ wxEmptyString,wxEmptyString,App->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };

    // 最小化时 Windows 会返回 (-32000, -32000) 坐标，必须跳过保存以防下次启动窗口飞出屏幕外
    if (!IsIconized()) {
        wxPoint pos = GetPosition();
        wxSize size = GetSize();
        if (pos.x > -10000 && pos.y > -10000 && size.x >= 200 && size.y >= 150) {
            config.Write("MainWindow/X", pos.x);
            config.Write("MainWindow/Y", pos.y);
            config.Write("MainWindow/Width", size.x);
            config.Write("MainWindow/Height", size.y);
        }
    }
    int splitterWidth = m_treeVisible ? m_splitter->GetSashPosition() : m_savedSplitterPos;
    config.Write("MainWindow/Width_Splitter", splitterWidth);
    config.Write("Tree/ShowTags", m_showTags);
    config.Write("Tree/ShowRecent", m_showRecent);
    config.Write("Scintilla/AutoLineBreak", m_autoLineBreak);
    config.Write("Scintilla/ShowMatchesIndicator", m_showMatchesIndicator);
    if (m_backlinksPanel) {
        config.Write("Scintilla/BacklinksExpanded", m_backlinksPanel->IsExpanded());
    }
    for (int i = 0; i < 9; i++) {
        config.Write("Shortcuts/Shortcut" + std::to_string(i + 1), m_quickSwitchMenuIds[i]);
    }
    config.Flush(); // 确保数据写入文件
    return hadModalDialog;
}

void MainFrame::OnExit() {
    if (m_exiting) return;
    m_exiting = true;
    bool hadModalDialog = PersistStateBeforeExit(true);
    if (hadModalDialog) {
        // 等待嵌套的 ShowModal 调用栈安全返回后再销毁主窗口，避免返回后访问已析构 this
        CallAfter([this]() {
            if (!IsBeingDeleted()) {
                Destroy();
            }
        });
    } else {
        Destroy();
    }
}

void MainFrame::OnRestart() {
    if (m_exiting) return;
    m_exiting = true;
    // 先落盘未保存笔记与配置、停止服务并释放热键，避免新旧进程资源冲突
    PersistStateBeforeExit(true);
    if (m_server) {
        m_server->Stop();
    }
    UnregisterGlobalHotKey();

    wxString exeFile = wxStandardPaths::Get().GetExecutablePath();
    std::wstring appPath = exeFile.ToStdWstring();
    std::wstring cmdLine = wxString::Format(L"\"%s\"%s --wait-pid %lu",
        exeFile,
        GetMyAppInstance()->GetOriginalArgs(),
        static_cast<unsigned long>(::GetCurrentProcessId())).ToStdWstring();
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    GetMyAppInstance()->DelSingleInstanceChecker();

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    // 使用原生 CreateProcessW 且 bInheritHandles=FALSE，确保新进程绝不继承旧进程的数据库/互斥量句柄
    if (::CreateProcessW(appPath.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        ::CloseHandle(pi.hProcess);
        ::CloseHandle(pi.hThread);
        Destroy();
    } else {
        m_exiting = false;
        GetMyAppInstance()->EnsureSingleInstanceChecker();
        RegisterGlobalHotkey();
        _wxLogError(L"重启失败");
        wxMessageBox(L"启动新实例失败，请手动重新打开软件。", L"重启失败", wxOK | wxICON_ERROR, this);
    }
}

void MainFrame::OnUpdateEditorMenu(wxUpdateUIEvent& event) {
    if (!m_simplebook || !m_scintilla) {
        event.Enable(false);
        return;
    }
    int id = event.GetId();
    bool isScintillaPage = (m_simplebook->GetSelection() == ID_ScintillaPage);
    if (!isScintillaPage) {
        bool targetIsNote = false;
        bool targetIsLocked = false;
        if (m_tree) {
            wxTreeItemId target = m_tree->GetMenuActionTarget();
            if (target.IsOk()) {
                int type = m_tree->GetTreeItemType(target);
                auto* data = static_cast<MyTreeItemData*>(m_tree->GetItemData(target));
                if (data) {
                    targetIsNote = CardMenuActionHelper::IsNoteActionTarget(
                        type,
                        data->IsFolder(),
                        data->GetID(),
                        data->GetNoteID(),
                        MyTreeCtrl::FolderItemID,
                        MyTreeCtrl::WebCollectionItemID);
                    targetIsLocked = CardMenuActionHelper::IsLockedNoteStateIcon(data->GetStateIcon());
                }
            }
        }
        event.Enable(CardMenuActionHelper::ShouldEnableEditorMenuOffScintilla(
            id,
            MENU_COPY_AS_TXT,
            MENU_COPY_AS_MD,
            MENU_COPY_WIKILINK,
            MENU_COPY_NOTE_URI,
            MENU_EDIT_TAGS,
            targetIsNote,
            targetIsLocked));
        return;
    }
    if (m_scintilla->GetReadOnly()) {
        bool allowedInReadOnly = (id == MENU_NOTE_HISTORY || id == MENU_SELECTALL || id == MENU_COPY || id == MENU_COPY_ALL ||
                                  id == MENU_COPY_AS_TXT || id == MENU_COPY_AS_MD ||
                                  id == MENU_COPY_WIKILINK || id == MENU_COPY_NOTE_URI ||
                                  id == MENU_SEARCH_REPLACE ||
                                  id == MENU_AUTO_LINEBREAK || id == MENU_SHOW_MATCHES_INDICATOR ||
                                  id == MENU_SHOW_SYMBOL || id == MENU_SHOW_WHITESPACE || id == MENU_SHOW_EOL);
        if (id == MENU_APPEND_CLIPBOARD) {
            event.Check(m_EnableClipboardToSTC);
        }
        event.Enable(allowedInReadOnly);
        return;
    }
    if (id == MENU_UNDO) {
        event.Enable(m_scintilla->CanUndo());
    } else if (id == MENU_REDO) {
        event.Enable(m_scintilla->CanRedo());
    } else if (id == MENU_APPEND_CLIPBOARD) {
        event.Enable(true);
        event.Check(m_EnableClipboardToSTC);
    } else {
        event.Enable(true);
    }
}

void MainFrame::OnUpdateQuickSwitchMenu(wxUpdateUIEvent& event) {
    if (!m_tree || !GetMenuBar())return;

    wxMenuBar* menuBar = GetMenuBar();
    int navIdx = menuBar->FindMenu(L"导航");
    if (navIdx == wxNOT_FOUND) return;
    wxMenu* navMenu = menuBar->GetMenu(navIdx);
    if (!navMenu)return;

    wxMenuItem* quickSwitchItem, * deleteHotkeyItem, * assignHotkeyItem;
    for (int i = 0; i < 9; ++i) {
        quickSwitchItem = navMenu->FindItem(MENU_QUICK_SWITCH_BASE + i);
        deleteHotkeyItem = navMenu->FindItem(MENU_DELETE_HOTKEY_BASE + i);
        assignHotkeyItem = navMenu->FindItem(MENU_ASSIGN_HOTKEY_BASE + i);
        if (!quickSwitchItem || !deleteHotkeyItem || !assignHotkeyItem) continue;

        //判断节点有效性，有效则设置显示名称，无效则设置不可用
        if (m_quickSwitchMenuIds[i] > 0 && this->m_tree->m_idToItem.count(m_quickSwitchMenuIds[i]) > 0) {
            wxString name = this->m_tree->GetItemText(this->m_tree->m_idToItem[m_quickSwitchMenuIds[i]]);
            quickSwitchItem->SetItemLabel(name + wxString::Format("\tAlt-%d", i + 1));
            quickSwitchItem->Enable(true);
            deleteHotkeyItem->SetItemLabel(wxString::Format("%d.", i + 1) + name);
            deleteHotkeyItem->Enable(true);
            assignHotkeyItem->SetItemLabel(wxString::Format("%d.", i + 1) + name);

        } else {
            wxString name{ L"未分配" };
            quickSwitchItem->SetItemLabel(name + wxString::Format("\tAlt-%d", i + 1));
            quickSwitchItem->Enable(false);
            deleteHotkeyItem->SetItemLabel(wxString::Format("%d.", i + 1) + name);
            deleteHotkeyItem->Enable(false);
            assignHotkeyItem->SetItemLabel(wxString::Format("%d.", i + 1) + name);
        }
    }
}

void MainFrame::OnUpdateItemMenu(wxUpdateUIEvent& event) {
    if (!m_tree) {
        event.Enable(false);
        return;
    }
    wxTreeItemId target = m_tree->GetMenuActionTarget();
    int type = target.IsOk() ? m_tree->GetTreeItemType(target) : MyTreeCtrl::ErrorTypeID;
    int id = event.GetId();
    event.Enable(CardMenuActionHelper::ShouldEnableItemMenuAction(
        id,
        type,
        MENU_RENAME_ITEM,
        MENU_EXPORT_ITEM,
        MENU_RESTORE_FROM_TRASH,
        MyTreeCtrl::FolderItemID,
        MyTreeCtrl::WebCollectionItemID,
        MyTreeCtrl::TagItemID,
        MyTreeCtrl::TrashItemID,
        MyTreeCtrl::FolderRootID,
        MyTreeCtrl::WebCollectionRootID));
}

void MainFrame::OnUpdateBoolMenu(wxUpdateUIEvent& event) {
    switch (event.GetId()) {
    case MENU_SHOW_TAGS:
        event.Check(m_showTags);
        break;
    case MENU_SHOW_RECENT:
        event.Check(m_showRecent);
        break;
    case MENU_ALWAYS_TOP:
        event.Check(m_PinToTop);
        break;
    case MENU_NET_SERVER:
        event.Check(m_enableNetServer);
        break;
    case MENU_TOGGLE_TREE:
        event.Check(m_treeVisible);
        break;
    default:
        event.Skip();
    }
}

void MainFrame::OnToolbarStyleButtonClicked(wxCommandEvent& event) {
    auto toolbar = GetToolBar();
    if (!toolbar)return;
    if (!m_stylePopup) {
        auto size = toolbar->GetToolSize();
        m_stylePopup = new FontStylePanel(this, size);
    }

    int i = toolbar->GetToolPos(event.GetId());
    if (i == wxNOT_FOUND)return;
    RECT winRect;
    wxPoint screenPos;
    HWND hToolbar = (HWND)toolbar->GetHWND();
    if (::SendMessage(hToolbar, TB_GETITEMRECT, (WPARAM)i, (LPARAM)&winRect)) {
        wxPoint clientPos(winRect.left, winRect.bottom);
        screenPos = toolbar->ClientToScreen(clientPos);
    }
    m_stylePopup->Position(screenPos, wxSize(0, 0));
    m_stylePopup->Popup();
}

void MainFrame::SyncFindBarReadOnlyState() {
    if (m_findBar) {
        m_findBar->SyncReadOnlyState();
    }
}

void MainFrame::OnSearchAndReplace(wxCommandEvent& event) {
    if (!m_scintilla || !m_findBar || m_simplebook->GetSelection() != ID_ScintillaPage) return;
    wxString selectedText = m_scintilla->GetSelectedText();
    m_findBar->Open(selectedText);
}

void MainFrame::OnFindSql(wxCommandEvent& event) {
    wxString initialText = m_lastGlobalSearchText;
    if (m_scintilla && m_simplebook->GetSelection() == ID_ScintillaPage) {
        wxString sel = m_scintilla->GetSelectedText();
        if (!sel.IsEmpty() && sel.Find('\n') == wxNOT_FOUND && sel.Find('\r') == wxNOT_FOUND) {
            initialText = sel;
        }
    }
    GlobalSearchDialog dlg(this, initialText);
    if (dlg.ShowModal() == wxID_OK && !m_exiting && !IsBeingDeleted()) {
        wxString findText = dlg.GetSearchText();
        if (!findText.IsEmpty()) {
            m_lastGlobalSearchText = findText;
            m_tree->ExecuteGlobalSearch(findText);
        }
    }
}

void MainFrame::OnFuzzyQuickSwitch(wxCommandEvent&) {
    if (m_exiting || IsBeingDeleted() || !m_tree) {
        return;
    }
    m_tree->CommitPendingLabelEdit();
    int recentLimit = std::max(m_recentMaxCount, 50);
    auto entries = m_tree->CollectQuickSwitchEntries(recentLimit);
    QuickSwitchDialog dlg(this, std::move(entries));
    if (dlg.ShowModal() == wxID_OK && !m_exiting && !IsBeingDeleted()) {
        int selectedId = dlg.GetSelectedPathId();
        if (selectedId > 0 && m_tree && m_tree->SelectNoteById(selectedId)) {
            CallAfter([this]() {
                if (m_exiting || IsBeingDeleted()) {
                    return;
                }
                if (m_scintilla && m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage) {
                    m_scintilla->SetFocus();
                }
            });
        }
    }
}

static bool IsWindowOrDescendant(wxWindow* win, const wxWindow* ancestor) {
    if (!win || !ancestor) return false;
    for (wxWindow* cur = win; cur != nullptr; cur = cur->GetParent()) {
        if (cur == ancestor) return true;
    }
    return false;
}

void MainFrame::OnCharHook(wxKeyEvent& event) {
    int key = event.GetKeyCode();
    if (key == WXK_ESCAPE && m_findBar && m_findBar->IsShown()) {
        m_findBar->CloseBar();
        return;
    }
    if (key == WXK_F3 && m_findBar && m_findBar->IsShown() &&
        m_simplebook && m_simplebook->GetSelection() == ID_ScintillaPage) {
        const int mods = event.GetModifiers();
        if (mods == wxMOD_NONE || mods == wxMOD_SHIFT) {
            wxWindow* focused = wxWindow::FindFocus();
            if (IsWindowOrDescendant(focused, m_findBar) || IsWindowOrDescendant(focused, m_scintilla)) {
                m_findBar->FindNext(mods != wxMOD_SHIFT);
                return;
            }
        }
    }
    event.Skip();
}

void MainFrame::RefreshOutlineChoice() {
    if (!m_Choice) return;
    if (!m_outlineNeedUpdate) return;
    m_Choice->Clear();
    if (!m_simplebook || m_simplebook->GetSelection() != ID_ScintillaPage) {
        m_outlineList.clear();
        return;
    }
    if (!m_scintilla) return;
    m_scintilla->GetOutlineStyle(m_outlineList);
    for (const auto& item : m_outlineList) {
        m_Choice->Append(item.text, reinterpret_cast<void*>(static_cast<intptr_t>(item.position)));
    }
}

void MainFrame::OnFocusChoice(wxMouseEvent& event) {
    _wxLogMessage(L"OnMouseEnterChoice");
    RefreshOutlineChoice();
    event.Skip();
}

void MainFrame::OnChoiceSetFocus(wxFocusEvent& event) {
    RefreshOutlineChoice();
    event.Skip();
}

void MainFrame::OnOutlineSelect(wxCommandEvent& event) {
    if (!m_Choice)return;
    if (m_simplebook->GetSelection() != ID_ScintillaPage)return;
    int selection = event.GetSelection();
    if (selection == wxNOT_FOUND)return;
    void* clientData = m_Choice->GetClientData(selection);
    int position = static_cast<int>(reinterpret_cast<intptr_t>(clientData));
    m_scintilla->GotoPos(position);
    m_scintilla->SetFocus();
}

void MainFrame::ShowPreRendered() {
    HWND hwnd = m_hMainFrame ? m_hMainFrame : (HWND)GetHWND();
    BOOL cloaked = FALSE;
    if (hwnd) {
        BOOL cloakVal = TRUE;
        // 启用 DWM Cloak（DWMWA_CLOAK = 13），隐藏未画完的中间帧
        if (SUCCEEDED(::DwmSetWindowAttribute(hwnd, 13, &cloakVal, sizeof(cloakVal)))) {
            cloaked = TRUE;
        }
    }

    Show(true);
    Layout();
    // 在窗口已确立最终尺寸且仍受 DWM Cloak 保护时同步加载首屏内容，避免大文件因尺寸变化触发二次自动换行
    GetEventHandler()->ProcessPendingEvents();
    if (m_cardViewPanel) {
        m_cardViewPanel->GetEventHandler()->ProcessPendingEvents();
    }
    if (hwnd) {
        ::SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        ::RedrawWindow(hwnd, NULL, NULL,
                       RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME | RDW_UPDATENOW);
        if (cloaked) {
            BOOL uncloakVal = FALSE;
            ::DwmSetWindowAttribute(hwnd, 13, &uncloakVal, sizeof(uncloakVal));
        }
    }
    Raise();
}

void MainFrame::OnQuit(wxCommandEvent& WXUNUSED(event)) {
    OnExit();
}

void MainFrame::OnAbout(wxCommandEvent& WXUNUSED(event)) {
    AboutDialog diag(this);
    diag.ShowModal();
}

void MainFrame::OnClose(wxCloseEvent& event) {
    if (m_closeToTray) {
        if (m_tree) {
            m_tree->CommitPendingLabelEdit();
        }
        FlushAutoSave(true);
        FlushPendingAccessTime();
        Hide();
        event.Veto();
    } else {
        OnExit();
    }
}

void MainFrame::OnToggleTree(wxCommandEvent& WXUNUSED(event)) {
    if (!m_splitter || !m_tree || !m_simplebook) return;
    if (m_treeVisible) {
        int pos = m_splitter->GetSashPosition();
        if (pos >= FromDIP(40)) {
            m_savedSplitterPos = pos;
        }
        m_splitter->Unsplit(m_tree);
        m_treeVisible = false;
        if (m_scintilla && m_simplebook->GetSelection() == ID_ScintillaPage) {
            m_scintilla->SetFocus();
        }
    } else {
        int restorePos = (m_savedSplitterPos >= FromDIP(40)) ? m_savedSplitterPos : FromDIP(240);
        m_splitter->SplitVertically(m_tree, m_simplebook, restorePos);
        m_treeVisible = true;
    }
    if (wxToolBar* tb = GetToolBar()) {
        tb->ToggleTool(MENU_TOGGLE_TREE, m_treeVisible);
    }
}

void MainFrame::SetPendingSearchJump(const wxString& query, int pathId) {
    m_pendingSearchQuery = query;
    m_pendingSearchPathId = pathId;
}
