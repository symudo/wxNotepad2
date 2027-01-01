#include "pch.h"

#include "App.h"
#include "SettingDialog.h"
#include "Helper.h"
#include "NoteRevisionManager.h"
#include "wx/spinctrl.h"
#include "mainFrame.h"

bool SettingDialog::Create(wxWindow* parent, wxWindowID id, const wxString& title,
    const wxPoint& pos, const wxSize& size, long style, const wxString& name) {
    m_parent = (MainFrame*)parent;
    SetSheetStyle(wxPROPSHEET_NOTEBOOK);
    if (!wxPropertySheetDialog::Create(parent, id, title, pos, size, style, name))
        return false;

    CreateButtons(wxOK | wxCANCEL);
    if (wxWindow* okBtn = FindWindow(wxID_OK)) {
        okBtn->SetLabel(L"确定");
    }
    if (wxWindow* cancelBtn = FindWindow(wxID_CANCEL)) {
        cancelBtn->SetLabel(L"取消");
    }
    SetWindowDarkMode((HWND)GetHWND(), GetMyAppInstance()->GetDarkMode());
    //page 1
    auto page1 = new wxPanel(GetBookCtrl(), wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL);
    GetBookCtrl()->AddPage(page1, wxT("全局"));

    auto page_sizer_1 = new wxBoxSizer(wxVERTICAL);

    auto staticText2 = new wxStaticText(page1, wxID_ANY, wxT("全局热键"));
    page_sizer_1->Add(staticText2, wxSizerFlags().Border(wxALL));

    m_hotkey = new wxTextCtrl(page1, wxID_ANY, L"无", wxDefaultPosition, wxDefaultSize, wxTE_READONLY | wxBORDER_SIMPLE);
    page_sizer_1->Add(m_hotkey, wxSizerFlags().Border(wxALL));

    page_sizer_1->AddSpacer(20);

    m_MinimizeToTray = new wxCheckBox(page1, wxID_ANY, wxT("最小化时隐藏到通知区域"));
    page_sizer_1->Add(m_MinimizeToTray, wxSizerFlags().Border(wxALL));

    m_CloseToTray = new wxCheckBox(page1, wxID_ANY, wxT("关闭时隐藏到通知区域"));
    page_sizer_1->Add(m_CloseToTray, wxSizerFlags().Border(wxALL));

    page_sizer_1->AddSpacer(12);

    auto autoSaveSizer = new wxBoxSizer(wxHORIZONTAL);
    auto autoSaveLabel = new wxStaticText(page1, wxID_ANY, wxT("实时保存延迟 (毫秒，0=仅切换/退出保存)："));
    autoSaveSizer->Add(autoSaveLabel, wxSizerFlags().CenterVertical().Border(wxRIGHT, 6));
    m_AutoSaveDelaySpin = new wxSpinCtrl(page1, wxID_ANY, wxEmptyString, wxDefaultPosition,
        ConvertDialogToPixels(wxSize(60, -1)), wxSP_ARROW_KEYS, 0, 60000, 1000);
    autoSaveSizer->Add(m_AutoSaveDelaySpin, wxSizerFlags().CenterVertical());
    page_sizer_1->Add(autoSaveSizer, wxSizerFlags().Border(wxALL));

    auto revIntervalSizer = new wxBoxSizer(wxHORIZONTAL);
    auto revIntervalLabel = new wxStaticText(page1, wxID_ANY, wxT("历史快照最小间隔 (分钟)："));
    revIntervalSizer->Add(revIntervalLabel, wxSizerFlags().CenterVertical().Border(wxRIGHT, 6));
    m_RevisionIntervalSpin = new wxSpinCtrl(page1, wxID_ANY, wxEmptyString, wxDefaultPosition,
        ConvertDialogToPixels(wxSize(60, -1)), wxSP_ARROW_KEYS,
        NoteRevision::kMinSnapshotIntervalMinutes, NoteRevision::kMaxSnapshotIntervalMinutes,
        NoteRevision::kDefaultSnapshotIntervalMinutes);
    revIntervalSizer->Add(m_RevisionIntervalSpin, wxSizerFlags().CenterVertical());
    page_sizer_1->Add(revIntervalSizer, wxSizerFlags().Border(wxALL));

    auto revCountSizer = new wxBoxSizer(wxHORIZONTAL);
    auto revCountLabel = new wxStaticText(page1, wxID_ANY, wxT("单篇笔记最大保留历史版本数："));
    revCountSizer->Add(revCountLabel, wxSizerFlags().CenterVertical().Border(wxRIGHT, 6));
    m_RevisionMaxCountSpin = new wxSpinCtrl(page1, wxID_ANY, wxEmptyString, wxDefaultPosition,
        ConvertDialogToPixels(wxSize(60, -1)), wxSP_ARROW_KEYS,
        NoteRevision::kMinMaxRevisionsPerNote, NoteRevision::kMaxMaxRevisionsPerNote,
        NoteRevision::kDefaultMaxRevisionsPerNote);
    revCountSizer->Add(m_RevisionMaxCountSpin, wxSizerFlags().CenterVertical());
    page_sizer_1->Add(revCountSizer, wxSizerFlags().Border(wxALL));

    auto revDaysSizer = new wxBoxSizer(wxHORIZONTAL);
    auto revDaysLabel = new wxStaticText(page1, wxID_ANY, wxT("历史版本最长保留天数："));
    revDaysSizer->Add(revDaysLabel, wxSizerFlags().CenterVertical().Border(wxRIGHT, 6));
    m_RevisionRetentionDaysSpin = new wxSpinCtrl(page1, wxID_ANY, wxEmptyString, wxDefaultPosition,
        ConvertDialogToPixels(wxSize(60, -1)), wxSP_ARROW_KEYS,
        NoteRevision::kMinRetentionDays, NoteRevision::kMaxRetentionDays,
        NoteRevision::kDefaultRetentionDays);
    revDaysSizer->Add(m_RevisionRetentionDaysSpin, wxSizerFlags().CenterVertical());
    page_sizer_1->Add(revDaysSizer, wxSizerFlags().Border(wxALL));

    page1->SetSizerAndFit(page_sizer_1);
    //page 2
    auto page2 = new wxPanel(GetBookCtrl(), wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL);
    GetBookCtrl()->AddPage(page2, wxT("外观"));

    auto flex_grid_sizer2 = new wxFlexGridSizer(2, 0, 10);

    auto staticTextTheme = new wxStaticText(page2, wxID_ANY, wxT("外观主题模式"));
    flex_grid_sizer2->Add(staticTextTheme, wxSizerFlags().CenterVertical().Border(wxALL));

    m_themeModeChoice = new wxChoice(page2, wxID_ANY);
    m_themeModeChoice->Append(wxT("跟随系统"));
    m_themeModeChoice->Append(wxT("浅色模式"));
    m_themeModeChoice->Append(wxT("深色模式"));
    flex_grid_sizer2->Add(m_themeModeChoice, wxSizerFlags().Border(wxALL));

    auto staticText3 = new wxStaticText(page2, wxID_ANY, wxT("正常模式主题色"));
    flex_grid_sizer2->Add(staticText3, wxSizerFlags().CenterVertical().Border(wxALL));

    m_DefaultThemeColor = new wxColourPickerCtrl(page2, wxID_ANY, *wxBLACK, wxDefaultPosition,
        ConvertDialogToPixels(wxSize(50, 10)));
    flex_grid_sizer2->Add(m_DefaultThemeColor, wxSizerFlags().Border(wxALL));

    auto staticText4 = new wxStaticText(page2, wxID_ANY, wxT("黑暗模式主题色"));
    flex_grid_sizer2->Add(staticText4, wxSizerFlags().CenterVertical().Border(wxALL));

    m_DarkModeThemeColor = new wxColourPickerCtrl(page2, wxID_ANY, *wxBLACK, wxDefaultPosition,
        ConvertDialogToPixels(wxSize(50, 10)));
    flex_grid_sizer2->Add(m_DarkModeThemeColor, wxSizerFlags().Border(wxALL));

    auto staticText5 = new wxStaticText(page2, wxID_ANY, wxT("工具栏图标大小"));
    flex_grid_sizer2->Add(staticText5, wxSizerFlags().CenterVertical().Border(wxALL));

    m_toolbarIconSize = new wxSlider(page2, wxID_ANY, 32, 16, 256, wxDefaultPosition,
        ConvertDialogToPixels(wxSize(100, -1)), wxSL_HORIZONTAL | wxSL_LABELS);
    m_toolbarIconSize->SetValue(32);
    m_toolbarIconSize->SetLineSize(16);
    m_toolbarIconSize->SetMinSize(ConvertDialogToPixels(wxSize(200, -1)));
    flex_grid_sizer2->Add(m_toolbarIconSize, wxSizerFlags().Border(wxALL, 0));

    auto staticText6 = new wxStaticText(page2, wxID_ANY, wxT("树节点图标大小"));
    flex_grid_sizer2->Add(staticText6, wxSizerFlags().CenterVertical().Border(wxALL));

    m_treeIconSize = new wxSlider(page2, wxID_ANY, 32, 16, 256, wxDefaultPosition,
        ConvertDialogToPixels(wxSize(100, -1)), wxSL_HORIZONTAL | wxSL_LABELS);
    m_treeIconSize->SetValue(32);
    m_treeIconSize->SetLineSize(16);
    m_treeIconSize->SetMinSize(ConvertDialogToPixels(wxSize(200, -1)));
    flex_grid_sizer2->Add(m_treeIconSize, wxSizerFlags().Border(wxALL, 0));

    auto staticText7 = new wxStaticText(page2, wxID_ANY, wxT("笔记字体样式"));
    flex_grid_sizer2->Add(staticText7, wxSizerFlags().CenterVertical().Border(wxALL));

    m_stcFont = new wxFontPickerCtrl(page2, wxID_ANY, wxNullFont, wxDefaultPosition, wxDefaultSize,
        wxFNTP_FONTDESC_AS_LABEL | wxFNTP_USEFONT_FOR_LABEL);
    flex_grid_sizer2->Add(m_stcFont, wxSizerFlags().Border(wxALL));

    auto staticTextCustomColor = new wxStaticText(page2, wxID_ANY, wxT("自定义笔记颜色"));
    flex_grid_sizer2->Add(staticTextCustomColor, wxSizerFlags().CenterVertical().Border(wxALL));

    m_useCustomEditorColors = new wxCheckBox(page2, wxID_ANY, wxT("启用自定义字体和背景颜色"));
    flex_grid_sizer2->Add(m_useCustomEditorColors, wxSizerFlags().CenterVertical().Border(wxALL));

    auto staticText8 = new wxStaticText(page2, wxID_ANY, wxT("笔记字体颜色"));
    flex_grid_sizer2->Add(staticText8, wxSizerFlags().CenterVertical().Border(wxALL));

    m_stcFGcolor = new wxColourPickerCtrl(page2, wxID_ANY, *wxBLACK);
    m_stcFGcolor->SetMinSize(ConvertDialogToPixels(wxSize(50, 10)));
    flex_grid_sizer2->Add(m_stcFGcolor, wxSizerFlags().Border(wxALL));

    auto staticText9 = new wxStaticText(page2, wxID_ANY, wxT("笔记背景颜色"));
    flex_grid_sizer2->Add(staticText9, wxSizerFlags().CenterVertical().Border(wxALL));

    m_stcBGcolor = new wxColourPickerCtrl(page2, wxID_ANY, *wxBLACK);
    m_stcBGcolor->SetMinSize(ConvertDialogToPixels(wxSize(50, 10)));
    flex_grid_sizer2->Add(m_stcBGcolor, wxSizerFlags().Border(wxALL));

    m_hideNavbar = new wxCheckBox(page2, wxID_ANY, wxT("隐藏工具栏大纲跳转栏"));
    flex_grid_sizer2->Add(m_hideNavbar, wxSizerFlags().Border(wxALL));
    page2->SetSizerAndFit(flex_grid_sizer2);
    //page 3
    auto page3 = new wxPanel(GetBookCtrl(), wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL);
    GetBookCtrl()->AddPage(page3, wxT("功能"));

    auto box_sizer = new wxBoxSizer(wxVERTICAL);

    auto static_box = new wxStaticBoxSizer(wxVERTICAL, page3, wxT("自定义链接或命令"));

    auto box_sizer2 = new wxBoxSizer(wxVERTICAL);

    auto staticText10 = new wxStaticText(static_box->GetStaticBox(), wxID_ANY,
        wxT("参数中出现的第一个\'%s\'将被替换为选中的字符串；\n如果不存在\'%s\'或未选中文字，将不会执行替换;\n尽量使用正斜杠\'/\'，对于反斜杠需要转义\'\\\\\'。"));
    staticText10->Wrap(1);
    box_sizer2->Add(staticText10, wxSizerFlags().Border(wxALL));

    auto flex_grid_sizer = new wxFlexGridSizer(static_cast<int>(kCustomLinkCount + 1), 4, 0, 0);

    flex_grid_sizer->AddSpacer(0);

    auto staticText17 = new wxStaticText(static_box->GetStaticBox(), wxID_ANY, wxT("名称"));
    flex_grid_sizer->Add(staticText17, wxSizerFlags().Border(wxALL));

    auto staticText18 = new wxStaticText(static_box->GetStaticBox(), wxID_ANY, wxT("类型"));
    flex_grid_sizer->Add(staticText18, wxSizerFlags().Border(wxALL));

    auto staticText19 = new wxStaticText(static_box->GetStaticBox(), wxID_ANY, wxT("参数"));
    flex_grid_sizer->Add(staticText19, wxSizerFlags().Border(wxALL));

    for (size_t i = 0; i < kCustomLinkCount; ++i) {
        auto indexLabel = new wxStaticText(
            static_box->GetStaticBox(),
            wxID_ANY,
            wxString::Format("%d.", static_cast<int>(i + 1)),
            wxDefaultPosition,
            i == 0 ? ConvertDialogToPixels(wxSize(5, -1)) : wxDefaultSize);
        flex_grid_sizer->Add(indexLabel, wxSizerFlags().CenterVertical().Border(wxALL));

        auto& row = m_linkControls[i];
        row.name = new wxTextCtrl(static_box->GetStaticBox(), wxID_ANY, wxEmptyString, wxDefaultPosition,
            ConvertDialogToPixels(wxSize(30, -1)));
        flex_grid_sizer->Add(row.name, wxSizerFlags().CenterVertical().Border(wxALL));

        row.type = new wxChoice(static_box->GetStaticBox(), wxID_ANY);
        row.type->Append(wxT("不使用"));
        row.type->Append(wxT("超链接"));
        row.type->Append(wxT("命令"));
        flex_grid_sizer->Add(row.type, wxSizerFlags().CenterVertical().Border(wxALL));

        row.content = new wxTextCtrl(static_box->GetStaticBox(), wxID_ANY, wxEmptyString);
        row.content->SetMinSize(ConvertDialogToPixels(wxSize(165, -1)));
        flex_grid_sizer->Add(row.content, wxSizerFlags().CenterVertical().Border(wxALL));
    }

    box_sizer2->Add(flex_grid_sizer, wxSizerFlags().Border(wxALL));

    static_box->Add(box_sizer2, wxSizerFlags().Expand().Border(wxALL));

    box_sizer->Add(static_box, wxSizerFlags().Expand().Border(wxALL, 0));

    box_sizer->AddSpacer(30);

    m_ClipboardGetMoreInfo = new wxCheckBox(page3, wxID_ANY,
        wxT("监听剪贴板时收集来源窗口名称和时间信息"));
    box_sizer->Add(m_ClipboardGetMoreInfo, wxSizerFlags().Border(wxALL));

    auto staticText15 = new wxStaticText(page3, wxID_ANY,
        wxT("监听剪贴板时排除的关键词(\';\'隔开) "));
    box_sizer->Add(staticText15, wxSizerFlags().Border(wxALL));

    m_ClipboardBlackList = new wxTextCtrl(page3, wxID_ANY, wxEmptyString, wxDefaultPosition,
        ConvertDialogToPixels(wxSize(248, -1)));
    box_sizer->Add(m_ClipboardBlackList, wxSizerFlags().Border(wxALL));

    auto box_sizer9 = new wxBoxSizer(wxHORIZONTAL);

    auto staticText16 = new wxStaticText(page3, wxID_ANY, wxT("预览图片尺寸限制 "));
    box_sizer9->Add(staticText16, wxSizerFlags().Center().Border(wxALL));

    m_ImagePreviewMaxSize = new wxTextCtrl(page3, wxID_ANY, wxEmptyString);
    m_ImagePreviewMaxSize->SetValidator(wxIntegerValidator<unsigned int>(&ImagePreviewMaxSize));
    wxStaticCast(m_ImagePreviewMaxSize->GetValidator(), wxIntegerValidator<unsigned int>)->SetMin(50);
    m_ImagePreviewMaxSize->SetMinSize(ConvertDialogToPixels(wxSize(30, -1)));
    box_sizer9->Add(m_ImagePreviewMaxSize, wxSizerFlags().Center().Border(wxALL, 0));

    box_sizer->Add(box_sizer9, wxSizerFlags().Border(wxALL, 0));

    auto box_sizer3 = new wxBoxSizer(wxHORIZONTAL);

    auto staticText21 = new wxStaticText(page3, wxID_ANY,
        wxT("最近笔记最大条目限制"));
    box_sizer3->Add(staticText21, wxSizerFlags().Center().Border(wxALL));

    m_RecentItemMaxValue = new wxTextCtrl(page3, wxID_ANY, wxEmptyString);
    m_RecentItemMaxValue->SetValidator(wxIntegerValidator<unsigned int>(&RecentItemMaxValue));
    wxStaticCast(m_RecentItemMaxValue->GetValidator(), wxIntegerValidator<unsigned int>)->SetMin(5);
    m_RecentItemMaxValue->SetMinSize(ConvertDialogToPixels(wxSize(30, -1)));
    box_sizer3->Add(m_RecentItemMaxValue, wxSizerFlags().Center().Border(wxALL, 0));

    box_sizer->Add(box_sizer3, wxSizerFlags().Border(wxALL, 0));
    page3->SetSizerAndFit(box_sizer);
    //page 4
    auto page4 = new wxPanel(GetBookCtrl(), wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL);
    GetBookCtrl()->AddPage(page4, wxT("网络"));
    auto box_sizer4 = new wxBoxSizer(wxVERTICAL);
    auto box_sizer5 = new wxBoxSizer(wxHORIZONTAL);
    auto m_staticText = new wxStaticText(page4, wxID_ANY, L"自定义端口号");
    box_sizer5->Add(m_staticText, wxSizerFlags().Center().Border(wxALL));
    m_portSpin = new wxSpinCtrl(page4, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1024, 65535, 8080);
    box_sizer5->Add(m_portSpin, wxSizerFlags().Center().Border(wxALL, 0));
    box_sizer4->Add(box_sizer5, wxSizerFlags().Border(wxALL));
    auto box_sizer6 = new wxBoxSizer(wxHORIZONTAL);
    auto  m_staticText2 = new wxStaticText(page4, wxID_ANY, wxT("自定义Token"));
    box_sizer6->Add(m_staticText2, wxSizerFlags().Center().Border(wxALL));
    m_token = new wxTextCtrl(page4, wxID_ANY, wxEmptyString, wxDefaultPosition,
        ConvertDialogToPixels(wxSize(160, -1)));
    m_token->SetMaxLength(64);
    box_sizer6->Add(m_token, wxSizerFlags(1).Center().Border(wxALL));
    m_copyTokenBtn = new wxButton(page4, wxID_ANY, wxT("复制 Token"));
    box_sizer6->Add(m_copyTokenBtn, wxSizerFlags().Center().Border(wxALL, 3));
    m_generateTokenBtn = new wxButton(page4, wxID_ANY, wxT("生成 Token"));
    box_sizer6->Add(m_generateTokenBtn, wxSizerFlags().Center().Border(wxALL, 3));
    box_sizer4->Add(box_sizer6, wxSizerFlags().Expand().Border(wxALL));
    auto box_sizer7 = new wxBoxSizer(wxHORIZONTAL);
    m_netApply = new wxButton(page4, wxID_ANY, wxT("应用设置"));
    box_sizer7->Add(m_netApply, wxSizerFlags().Center().Border(wxALL));
    m_openSetupPageBtn = new wxButton(page4, wxID_ANY, wxT("打开配置页面"));
    box_sizer7->Add(m_openSetupPageBtn, wxSizerFlags().Center().Border(wxALL));
    box_sizer4->Add(box_sizer7, wxSizerFlags().Border(wxALL));
    auto m_staticText3 = new wxStaticText(page4, wxID_ANY,
        wxT("修改后请点击应用设置，并在配置页面中重新安装或更新油猴脚本"));
    box_sizer4->Add(m_staticText3, wxSizerFlags().Border(wxLEFT | wxRIGHT | wxBOTTOM, 8));
    page4->SetSizerAndFit(box_sizer4);
    //page 4 end
    SetMinSize(ConvertDialogToPixels(wxSize(260, 200)));
    Fit();
    LayoutDialog(wxBOTH);
    ApplyDialogTheme(this, GetMyAppInstance()->GetDarkMode());
    //自定义部分
    //读取配置文件设置originData，并设置控件状态
    LoadConfig();
    SetControlState();

    Bind(wxEVT_BUTTON, &SettingDialog::OnOK, this, wxID_OK);
    m_hotkey->Bind(wxEVT_KEY_DOWN, &SettingDialog::OnHotkeyPressed, this);

    m_stcFGcolor->Bind(wxEVT_COLOURPICKER_CHANGED, &SettingDialog::OnEditorColorChanged, this);
    m_stcBGcolor->Bind(wxEVT_COLOURPICKER_CHANGED, &SettingDialog::OnEditorColorChanged, this);

    m_netApply->Bind(wxEVT_BUTTON, &SettingDialog::OnNetApply, this);
    m_copyTokenBtn->Bind(wxEVT_BUTTON, &SettingDialog::OnCopyToken, this);
    m_generateTokenBtn->Bind(wxEVT_BUTTON, &SettingDialog::OnGenerateToken, this);
    m_openSetupPageBtn->Bind(wxEVT_BUTTON, &SettingDialog::OnOpenSetupPage, this);
    m_token->Bind(wxEVT_TEXT, [this](wxCommandEvent& e) {
        if (m_copyTokenBtn) {
            m_copyTokenBtn->SetLabel(wxT("复制 Token"));
        }
        e.Skip();
    });
    return true;
}

void SettingDialog::LoadConfig() {
    auto App = GetMyAppInstance();
    wxFileConfig config{ wxEmptyString,wxEmptyString,App->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };

    originData.dm_ClipboardGetMoreInfo = config.ReadBool("Scintilla/ClipboardGetMoreInfo", false);
    originData.dm_CloseToTray = config.ReadBool("MainWindow/CloseToTray", true);
    originData.dm_MinimizeToTray = config.ReadBool("MainWindow/MinimizeToTray", true);
    long themeMode = config.ReadLong("MainWindow/ThemeMode", -1);
    if (themeMode >= 0 && themeMode <= 2) {
        originData.dm_themeMode = static_cast<int>(themeMode);
    } else {
        bool legacyDark = config.ReadBool("MainWindow/DarkMode", false);
        originData.dm_themeMode = legacyDark ? 2 : 0;
    }
    originData.dm_darkmode = (originData.dm_themeMode == 2) ||
        (originData.dm_themeMode == 0 && IsWindowsSystemDarkMode());
    originData.dm_hideNavbar = config.ReadBool("Toolbar/HideNavbar", false);
    wxString tempColor;
    config.Read("MainWindow/DefaultThemeColor", &tempColor, "#1F1F1F");
    if (!originData.dm_DefaultThemeColor.Set(tempColor)) {
        originData.dm_DefaultThemeColor = wxColour(0x1F, 0x1F, 0x1F);
    }
    config.Read("MainWindow/DarkModeThemeColor", &tempColor, "#B0B0B0");
    if (!originData.dm_DarkModeThemeColor.Set(tempColor)) {
        originData.dm_DarkModeThemeColor = wxColour(0xB0, 0xB0, 0xB0);
    }
    const EditorColorConfig editorColors = ReadEditorColorsFromConfig(originData.dm_darkmode);
    originData.dm_useCustomEditorColors = editorColors.useCustom;
    originData.dm_stcFGcolor = editorColors.foreground;
    originData.dm_stcBGcolor = editorColors.background;
    originData.dm_toolbarIconSize = config.ReadLong("Toolbar/IconSize", 32);
    if (originData.dm_toolbarIconSize < 16 || originData.dm_toolbarIconSize>256)originData.dm_toolbarIconSize = 32;
    originData.dm_treeIconSize = config.ReadLong("Tree/IconSize", 64);
    if (originData.dm_treeIconSize < 16 || originData.dm_treeIconSize>256)originData.dm_treeIconSize = 64;
    originData.dm_ImagePreviewMaxSize = config.ReadLong("Scintilla/ImagePreviewMaxSize", 500);
    if (originData.dm_ImagePreviewMaxSize < 50)originData.dm_ImagePreviewMaxSize = 50;
    originData.dm_RecentItemMaxValue = config.ReadLong("Tree/RecentMaxCount", 10);
    if (originData.dm_RecentItemMaxValue < 5)originData.dm_RecentItemMaxValue = 5;
    originData.dm_autoSaveDelayMs = NormalizeAutoSaveDelayMs(config.ReadLong("Scintilla/AutoSaveDelayMs", 1000));
    originData.dm_revisionIntervalMinutes = NoteRevision::NormalizeRevisionIntervalMinutes(
        config.ReadLong("History/SnapshotIntervalMinutes", NoteRevision::kDefaultSnapshotIntervalMinutes));
    originData.dm_revisionMaxCount = NoteRevision::NormalizeRevisionMaxCount(
        config.ReadLong("History/MaxRevisionsPerNote", NoteRevision::kDefaultMaxRevisionsPerNote));
    originData.dm_revisionRetentionDays = NoteRevision::NormalizeRevisionRetentionDays(
        config.ReadLong("History/RetentionDays", NoteRevision::kDefaultRetentionDays));
    config.Read("Scintilla/ClipboardBlackList", &originData.dm_ClipboardBlackList);
    config.Read("MainWindow/GlobalHotkey", &originData.dm_hotkey, L"Ctrl+Shift+F1");
    if (originData.dm_hotkey.IsEmpty() || originData.dm_hotkey.CmpNoCase(L"None") == 0) {
        originData.dm_hotkey = L"无";
    }
    originData.dm_stcFont = ReadFontFromConfig();
    static_assert(SettingDialog::kCustomLinkCount == ::kCustomLinkCount);
    wxString linkValue;
    for (size_t i = 0; i < kCustomLinkCount; ++i) {
        if (!config.Read(wxString::Format("Scintilla/Link%d", static_cast<int>(i + 1)), &linkValue)) {
            continue;
        }
        const CustomLinkConfig parsed = ParseCustomLinkConfig(linkValue);
        originData.dm_link[i] = parsed.id;
        originData.dm_linkName[i] = parsed.name;
        originData.dm_linkContent[i] = parsed.content;
    }
    originData.dm_port = config.ReadLong("Network/Port", 8080);
    originData.dm_token = config.Read("Network/APIToken", App->GetToken());
    if (!IsValidNetToken(originData.dm_token)) {
        originData.dm_token = App->GetToken();
    }
}

void SettingDialog::SaveConfig() const {
    auto App = GetMyAppInstance();
    wxFileConfig config{ wxEmptyString,wxEmptyString,App->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };

    config.Write("Scintilla/ClipboardGetMoreInfo", changedData.dm_ClipboardGetMoreInfo);
    config.Write("MainWindow/CloseToTray", changedData.dm_CloseToTray);
    config.Write("MainWindow/MinimizeToTray", changedData.dm_MinimizeToTray);
    config.Write("MainWindow/ThemeMode", changedData.dm_themeMode);
    config.Write("MainWindow/DarkMode", changedData.dm_darkmode);
    config.Write("Toolbar/HideNavbar", changedData.dm_hideNavbar);
    config.Write("MainWindow/DefaultThemeColor", changedData.dm_DefaultThemeColor.GetAsString(wxC2S_HTML_SYNTAX));
    config.Write("MainWindow/DarkModeThemeColor", changedData.dm_DarkModeThemeColor.GetAsString(wxC2S_HTML_SYNTAX));
    config.Write("Scintilla/Colours/UseCustom", changedData.dm_useCustomEditorColors);
    config.Write("Scintilla/Colours/Foreground", changedData.dm_stcFGcolor.GetAsString(wxC2S_HTML_SYNTAX));
    config.Write("Scintilla/Colours/Background", changedData.dm_stcBGcolor.GetAsString(wxC2S_HTML_SYNTAX));
    config.Write("Toolbar/IconSize", changedData.dm_toolbarIconSize);
    config.Write("Tree/IconSize", changedData.dm_treeIconSize);
    config.Write("Scintilla/ImagePreviewMaxSize", changedData.dm_ImagePreviewMaxSize);
    config.Write("Tree/RecentMaxCount", changedData.dm_RecentItemMaxValue);
    config.Write("Scintilla/AutoSaveDelayMs", changedData.dm_autoSaveDelayMs);
    config.Write("History/SnapshotIntervalMinutes", changedData.dm_revisionIntervalMinutes);
    config.Write("History/MaxRevisionsPerNote", changedData.dm_revisionMaxCount);
    config.Write("History/RetentionDays", changedData.dm_revisionRetentionDays);
    config.Write("Scintilla/ClipboardBlackList", changedData.dm_ClipboardBlackList);
    config.Write("MainWindow/GlobalHotkey", changedData.dm_hotkey);
    config.Write("Scintilla/Font/PointSize", changedData.dm_stcFont.GetPointSize());
    config.Write("Scintilla/Font/FaceName", changedData.dm_stcFont.GetFaceName());
    config.Write("Network/Port", changedData.dm_port);
    config.Write("Network/APIToken", changedData.dm_token);
    GetMyAppInstance()->SetPort(changedData.dm_port);
    GetMyAppInstance()->SetToken(changedData.dm_token);

    for (size_t i = 0; i < kCustomLinkCount; ++i) {
        config.Write(
            wxString::Format("Scintilla/Link%d", static_cast<int>(i + 1)),
            wxString::Format("%d;%s;%s", changedData.dm_link[i], changedData.dm_linkName[i], changedData.dm_linkContent[i]));
    }
    config.Flush();
    // 同步刷新全局 wxConfigBase 缓存，确保运行期热切换主题时立即读取最新的主题色配置，同时保持未脏状态避免退出时覆写配置
    delete wxConfigBase::Set(new wxFileConfig(wxEmptyString, wxEmptyString, App->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE));
}

void SettingDialog::SetControlState() {
    m_ClipboardGetMoreInfo->SetValue(originData.dm_ClipboardGetMoreInfo);
    m_CloseToTray->SetValue(originData.dm_CloseToTray);
    m_MinimizeToTray->SetValue(originData.dm_MinimizeToTray);
    m_themeModeChoice->SetSelection(originData.dm_themeMode);
    m_hideNavbar->SetValue(originData.dm_hideNavbar);
    m_DefaultThemeColor->SetColour(originData.dm_DefaultThemeColor);
    m_DarkModeThemeColor->SetColour(originData.dm_DarkModeThemeColor);
    m_useCustomEditorColors->SetValue(originData.dm_useCustomEditorColors);
    m_stcBGcolor->SetColour(originData.dm_stcBGcolor);
    m_stcFGcolor->SetColour(originData.dm_stcFGcolor);
    m_stcFont->SetSelectedFont(originData.dm_stcFont);
    m_toolbarIconSize->SetValue(originData.dm_toolbarIconSize);
    m_treeIconSize->SetValue(originData.dm_treeIconSize);
    m_ClipboardBlackList->SetValue(originData.dm_ClipboardBlackList);
    ImagePreviewMaxSize = originData.dm_ImagePreviewMaxSize;
    RecentItemMaxValue = originData.dm_RecentItemMaxValue;
    m_AutoSaveDelaySpin->SetValue(originData.dm_autoSaveDelayMs);
    m_RevisionIntervalSpin->SetValue(originData.dm_revisionIntervalMinutes);
    m_RevisionMaxCountSpin->SetValue(originData.dm_revisionMaxCount);
    m_RevisionRetentionDaysSpin->SetValue(originData.dm_revisionRetentionDays);
    m_hotkey->SetValue(originData.dm_hotkey);
    for (size_t i = 0; i < kCustomLinkCount; ++i) {
        m_linkControls[i].type->SetSelection(originData.dm_link[i]);
        m_linkControls[i].content->SetValue(originData.dm_linkContent[i]);
        m_linkControls[i].name->SetValue(originData.dm_linkName[i]);
    }
    m_portSpin->SetValue(originData.dm_port);
    m_token->SetValue(originData.dm_token);
}

void SettingDialog::GetControlState() {
    changedData.dm_ClipboardGetMoreInfo = m_ClipboardGetMoreInfo->GetValue();
    changedData.dm_CloseToTray = m_CloseToTray->GetValue();
    changedData.dm_MinimizeToTray = m_MinimizeToTray->GetValue();
    changedData.dm_themeMode = m_themeModeChoice->GetSelection();
    if (changedData.dm_themeMode < 0 || changedData.dm_themeMode > 2) {
        changedData.dm_themeMode = 0;
    }
    changedData.dm_darkmode = (changedData.dm_themeMode == 2) ||
        (changedData.dm_themeMode == 0 && IsWindowsSystemDarkMode());
    changedData.dm_hideNavbar = m_hideNavbar->GetValue();
    changedData.dm_DefaultThemeColor = m_DefaultThemeColor->GetColour();
    changedData.dm_DarkModeThemeColor = m_DarkModeThemeColor->GetColour();
    changedData.dm_useCustomEditorColors = m_useCustomEditorColors->GetValue();
    changedData.dm_stcBGcolor = m_stcBGcolor->GetColour();
    changedData.dm_stcFGcolor = m_stcFGcolor->GetColour();
    changedData.dm_stcFont = m_stcFont->GetSelectedFont();
    changedData.dm_toolbarIconSize = m_toolbarIconSize->GetValue();
    changedData.dm_treeIconSize = m_treeIconSize->GetValue();
    changedData.dm_ClipboardBlackList = m_ClipboardBlackList->GetValue();

    changedData.dm_ImagePreviewMaxSize = ImagePreviewMaxSize;
    changedData.dm_RecentItemMaxValue = RecentItemMaxValue;
    changedData.dm_autoSaveDelayMs = NormalizeAutoSaveDelayMs(m_AutoSaveDelaySpin->GetValue());
    changedData.dm_revisionIntervalMinutes = NoteRevision::NormalizeRevisionIntervalMinutes(m_RevisionIntervalSpin->GetValue());
    changedData.dm_revisionMaxCount = NoteRevision::NormalizeRevisionMaxCount(m_RevisionMaxCountSpin->GetValue());
    changedData.dm_revisionRetentionDays = NoteRevision::NormalizeRevisionRetentionDays(m_RevisionRetentionDaysSpin->GetValue());
    changedData.dm_hotkey = m_hotkey->GetValue();
    for (size_t i = 0; i < kCustomLinkCount; ++i) {
        int linkType = m_linkControls[i].type->GetSelection();
        changedData.dm_link[i] = (linkType == 1 || linkType == 2) ? linkType : 0;
        changedData.dm_linkContent[i] = m_linkControls[i].content->GetValue();
        changedData.dm_linkName[i] = m_linkControls[i].name->GetValue();
    }

    changedData.dm_port = m_portSpin->GetValue();
    changedData.dm_token = m_token->GetValue();
}

void SettingDialog::OnOK(wxCommandEvent& event) {
    // 主动同步并校验数字输入框，任一非法即阻止关闭对话框
    for (wxTextCtrl* ctrl : { m_ImagePreviewMaxSize, m_RecentItemMaxValue }) {
        if (ctrl) {
            if (wxValidator* validator = ctrl->GetValidator()) {
                if (!validator->Validate(this)) {
                    ctrl->SetFocus();
                    return;
                }
                validator->TransferFromWindow();
            }
        }
    }
    wxString tokenVal = m_token ? m_token->GetValue() : wxString();
    if (!IsValidNetToken(tokenVal)) {
        wxMessageBox(L"自定义 Token 不能为空，且仅允许英文字母、数字、下划线(_)与短横线(-)，长度不超过 128 位。",
            L"参数错误", wxOK | wxICON_WARNING, this);
        if (m_token) m_token->SetFocus();
        return;
    }
    GetControlState();
    if (changedData != originData) {
        SaveConfig();
    }
    EndModal(wxID_OK);
}

void SettingDialog::OnHotkeyPressed(wxKeyEvent& event) {
    int keycode = event.GetKeyCode();
    int modifiers = event.GetModifiers();

    // 放行 Tab 切焦点与 Esc 取消对话框
    if (modifiers == wxMOD_NONE && (keycode == WXK_TAB || keycode == WXK_ESCAPE)) {
        event.Skip();
        return;
    }

    // Backspace/Delete 显式清空热键
    if (modifiers == wxMOD_NONE && (keycode == WXK_BACK || keycode == WXK_DELETE)) {
        m_hotkey->SetValue(L"无");
        event.Skip(false);
        return;
    }

    // 忽略纯修饰键（含左右 Win 键与锁定键），不覆写原热键
    if (keycode == WXK_CONTROL || keycode == WXK_ALT || keycode == WXK_SHIFT ||
        keycode == WXK_RAW_CONTROL || keycode == WXK_WINDOWS_LEFT || keycode == WXK_WINDOWS_RIGHT ||
        keycode == WXK_WINDOWS_MENU || keycode == WXK_CAPITAL || keycode == WXK_NUMLOCK || keycode == WXK_SCROLL) {
        event.Skip(false);
        return;
    }

    // 仅允许带修饰键的组合或 F1~F12 功能键，防止无修饰单键劫持系统输入
    bool isFunctionKey = (keycode >= WXK_F1 && keycode <= WXK_F12);
    if (modifiers == wxMOD_NONE && !isFunctionKey) {
        event.Skip(false);
        return;
    }

    wxAcceleratorEntry accelEntry(modifiers, keycode, wxID_ANY);
    wxString hotkeyString = accelEntry.ToString();
    if (!hotkeyString.IsEmpty()) {
        m_hotkey->SetValue(hotkeyString);
    }
    event.Skip(false);
}

bool SettingDialog::ApplyNetworkSettings(bool openBrowser) {
    auto App = GetMyAppInstance();
    int newPort = m_portSpin ? m_portSpin->GetValue() : App->GetPort();
    wxString newToken = m_token ? m_token->GetValue() : wxString();
    if (!IsValidNetToken(newToken)) {
        wxMessageBox(L"自定义 Token 不能为空，且仅允许英文字母、数字、下划线(_)与短横线(-)，长度不超过 128 位。",
            L"参数错误", wxOK | wxICON_WARNING, this);
        if (m_token) m_token->SetFocus();
        return false;
    }

    int oldPort = App->GetPort();
    wxString oldToken = App->GetToken();
    App->SetPort(newPort);
    App->SetToken(newToken);

    if (!m_parent || !m_parent->RestartServer(oldPort, oldToken)) {
        App->SetPort(oldPort);
        App->SetToken(oldToken);
        return false;
    }

    changedData.dm_port = newPort;
    changedData.dm_token = newToken;
    originData.dm_port = newPort;
    originData.dm_token = newToken;
    wxFileConfig config{ wxEmptyString,wxEmptyString,App->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };
    config.Write("Network/Port", changedData.dm_port);
    config.Write("Network/APIToken", changedData.dm_token);
    config.Write("Network/EnableServer", true);
    config.Flush();
    App->SetEnableNetServer(true);

    if (openBrowser) {
        wxLaunchDefaultBrowser(wxString::Format("http://localhost:%d", changedData.dm_port));
    }
    return true;
}

void SettingDialog::OnNetApply(wxCommandEvent& event) {
    ApplyNetworkSettings(true);
    event.Skip(false);
}

void SettingDialog::OnCopyToken(wxCommandEvent& event) {
    wxString token = m_token ? m_token->GetValue() : wxString();
    if (token.IsEmpty()) {
        wxMessageBox(L"当前 Token 为空，无法复制。", L"提示", wxOK | wxICON_INFORMATION, this);
        event.Skip(false);
        return;
    }
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(new wxTextDataObject(token));
        wxTheClipboard->Close();
        if (m_copyTokenBtn) {
            m_copyTokenBtn->SetLabel(wxT("已复制"));
        }
        if (m_parent) {
            m_parent->SetStatusText(L"API Token 已复制到剪贴板", 0);
        }
    } else {
        wxMessageBox(L"无法打开剪贴板，请手动复制 Token。", L"剪贴板错误", wxOK | wxICON_WARNING, this);
    }
    event.Skip(false);
}

void SettingDialog::OnGenerateToken(wxCommandEvent& event) {
    if (m_token) {
        m_token->SetValue(GenerateRandomToken());
        m_token->SetFocus();
        m_token->SelectAll();
    }
    event.Skip(false);
}

void SettingDialog::OnOpenSetupPage(wxCommandEvent& event) {
    if (!m_parent) {
        event.Skip(false);
        return;
    }
    auto App = GetMyAppInstance();
    int uiPort = m_portSpin ? m_portSpin->GetValue() : App->GetPort();
    wxString uiToken = m_token ? m_token->GetValue() : App->GetToken();
    if (uiPort != App->GetPort() || uiToken != App->GetToken()) {
        int answer = wxMessageBox(
            L"端口或自定义 Token 已修改但尚未应用。是否先应用新配置并打开配置页面？",
            L"存在未应用的网络设置",
            wxYES_NO | wxICON_QUESTION,
            this);
        if (answer == wxYES) {
            ApplyNetworkSettings(true);
        }
        event.Skip(false);
        return;
    }
    m_parent->OpenWebClipperSetupPage(this);
    event.Skip(false);
}

void SettingDialog::OnEditorColorChanged(wxColourPickerEvent& event) {
    if (m_useCustomEditorColors && !m_useCustomEditorColors->GetValue()) {
        m_useCustomEditorColors->SetValue(true);
    }
    event.Skip();
}
