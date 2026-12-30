#include "pch.h"

#include "MyCardViewPanel.h"
#include "events.h"
#include "mainFrame.h"
#include "MyTreeCtrl.h"
#include "App.h"
#include "Helper.h"
#include "SVG_ICON.h"

namespace {
class ScopedFreeze {
public:
    explicit ScopedFreeze(wxWindow* window) : m_window(window) {
        if (m_window) {
            m_window->Freeze();
        }
    }
    ~ScopedFreeze() {
        if (m_window) {
            m_window->Thaw();
        }
    }
    ScopedFreeze(const ScopedFreeze&) = delete;
    ScopedFreeze& operator=(const ScopedFreeze&) = delete;
private:
    wxWindow* m_window = nullptr;
};
} // namespace

MyCard::MyCard(wxWindow* parent, const CardData& data, wxWindowID id)
    : wxPanel(parent, id, wxDefaultPosition, wxDefaultSize, wxBORDER_SIMPLE | wxFULL_REPAINT_ON_RESIZE),
    Id(data.id), noteId(data.noteId), m_treeItemId(data.treeItemId), m_rawContentPreview(data.contentPreview){
    SetDoubleBuffered(true);

    wxColour bgColor;       // 主面板背景
    wxColour titleBgColor;  // 标题栏背景 
    wxColour primaryTextColor; // 标题、主要内容文字色
    wxColour secondaryTextColor; // 日期、信息等次要文字色

    if (GetMyAppInstance()->GetDarkMode()){
        bgColor = DARK_BG_BASE;
        titleBgColor = DARK_BG_ACCENT_GREEN;
        primaryTextColor = DARK_TEXT_PRIMARY;
        secondaryTextColor = DARK_TEXT_SECONDARY;
    } else{
        bgColor = *wxWHITE;
        titleBgColor = LIGHT_BG_ACCENT_GREEN;
        primaryTextColor = *wxBLACK;
        secondaryTextColor = *wxBLACK;
    }
    const auto& icon_note = static_cast<MyCardViewPanel*>(parent)->m_noteIcon;
    const auto& icon_folder = static_cast<MyCardViewPanel*>(parent)->m_folderIcon;
    SetBackgroundColour(bgColor);

    // 标题栏
    wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);
    wxPanel* titleBar = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    titleBar->SetBackgroundColour(titleBgColor);

    wxBoxSizer* titleSizer = new wxBoxSizer(wxHORIZONTAL);

    m_iconBitmap = new wxStaticBitmap(titleBar, wxID_ANY, data.type == 0 ? icon_folder : icon_note);
    titleSizer->Add(m_iconBitmap, 0, wxALIGN_CENTER_VERTICAL | wxALL, 2);

    m_titleText = new wxStaticText(titleBar, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    m_titleText->SetLabelText(data.name);
    m_titleText->SetForegroundColour(primaryTextColor);
    wxFont titleFont = GetFont();
    titleFont.SetPointSize(titleFont.GetPointSize() + 5);
    titleFont.SetWeight(wxFONTWEIGHT_BOLD);
    m_titleText->SetFont(titleFont);

    // 确保 StaticText 继承 titleBar 的背景色（尤其在 Windows 上经常需要）
    m_titleText->SetBackgroundColour(titleBgColor);

    titleSizer->Add(m_titleText, 0, wxALIGN_CENTER_VERTICAL | wxALL, 0);
    titleSizer->AddSpacer(FromDIP(40));
    m_infoText = new wxStaticText(titleBar, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    m_infoText->SetLabelText(data.info);
    m_infoText->SetForegroundColour(secondaryTextColor);
    m_infoText->SetBackgroundColour(titleBgColor); // 继承背景色
    titleSizer->Add(m_infoText, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxLEFT, // 垂直居中
        5);

    m_dateText = new wxStaticText(titleBar, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    m_dateText->SetLabelText(data.date);
    m_dateText->SetForegroundColour(secondaryTextColor);
    m_dateText->SetBackgroundColour(titleBgColor); // 继承背景色
    titleSizer->Add(m_dateText, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxLEFT, 5);
    if (data.type == 0){
        m_dateText->Hide();
    }

    titleBar->SetSizerAndFit(titleSizer);
    titleBar->Layout();
    mainSizer->Add(titleBar, 0, wxEXPAND);

    //内容预览文本
    m_contentPreviewText = new wxStaticText(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END | wxALIGN_LEFT);
    m_contentPreviewText->SetLabelText(m_rawContentPreview);
    m_contentPreviewText->SetForegroundColour(primaryTextColor);
    wxFont contentFont = GetFont();
    m_contentPreviewText->SetFont(contentFont);
    mainSizer->Add(m_contentPreviewText, 1, wxEXPAND | wxALL, 5);

    // 确保内容预览文本继承 MyCard 的背景色
    m_contentPreviewText->SetBackgroundColour(bgColor);

    SetSizerAndFit(mainSizer);
    Layout();

    // 绑定事件
    auto bindEvents = [this](wxWindow* window){ window->Bind(wxEVT_LEFT_DCLICK, &MyCard::OnLeftDClick, this); };
    bindEvents(this);
    bindEvents(titleBar);
    bindEvents(m_iconBitmap);
    bindEvents(m_titleText);
    bindEvents(m_infoText);
    bindEvents(m_dateText);
    bindEvents(m_contentPreviewText);
}

void MyCard::UpdateContentWrap(int newParentWidth){
    if (!m_contentPreviewText || !GetSizer()){
        return;
    }

    // 使用传入的父窗口宽度来计算换行宽度
    // 假设 MyCard 自身占据 MyCardViewPanel 的完整宽度，但有两侧 FromDIP(5) 的边距
    int cardWidth = newParentWidth - FromDIP(5) * 2;

    // 减去 m_contentPreviewText 在 MyCard 内部的边距 (wxALL, 5 * 2)
    int border = FromDIP(5);
    int wrapWidth = cardWidth - (2 * border);

    if (wrapWidth <= 0 || wrapWidth == m_lastWrapWidth){
        return;
    }

    m_lastWrapWidth = wrapWidth;
    m_contentPreviewText->SetLabelText(m_rawContentPreview);
    m_contentPreviewText->Wrap(wrapWidth);

    // 重新布局 MyCard 自身 Sizer 以适应新的换行高度
    GetSizer()->Layout();
}

void MyCard::OnLeftDClick(wxMouseEvent& event){
    event.StopPropagation();
    wxCommandEvent customEvent(EVT_CARD_LEFT_DCLICK, GetId());
    customEvent.SetInt(Id);
    wxPostEvent(wxGetTopLevelParent(this), customEvent);
    //event.Skip();
}

MyCardViewPanel::MyCardViewPanel(wxWindow* parent, wxWindowID id)
    : wxScrolledWindow(parent, id, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxHSCROLL | wxFULL_REPAINT_ON_RESIZE),
    m_mainSizer(new wxBoxSizer(wxVERTICAL)),
    m_cardsSizer(new wxBoxSizer(wxVERTICAL)),
    m_emptyMessageText(nullptr){

    SetDoubleBuffered(true);
    SetScrollRate(0, 20);
    SetSizer(m_mainSizer);
    bool isDark = GetMyAppInstance()->GetDarkMode();
    SetBackgroundColour(isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);

    m_emptyMessageText = new wxStaticText(this, wxID_ANY, L"这里空空如也", wxDefaultPosition, wxDefaultSize, wxALIGN_CENTER_HORIZONTAL);
    wxFont font = m_emptyMessageText->GetFont();
    font.SetStyle(wxFONTSTYLE_ITALIC);
    m_emptyMessageText->SetFont(font);
    m_emptyMessageText->SetForegroundColour(isDark ? ThemeColours::DarkTextSecondary : wxColour(128, 128, 128));

    m_topPaginationBar = CreatePaginationBar();
    m_bottomPaginationBar = CreatePaginationBar();
    ApplyPaginationBarTheme(m_topPaginationBar, isDark);
    ApplyPaginationBarTheme(m_bottomPaginationBar, isDark);

    m_mainSizer->Add(m_emptyMessageText, 0, wxALIGN_CENTER_HORIZONTAL | wxALL, 10);
    m_mainSizer->Hide(m_emptyMessageText);

    m_mainSizer->Add(m_topPaginationBar.panel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));
    m_mainSizer->Hide(m_topPaginationBar.panel);

    m_mainSizer->Add(m_cardsSizer, 0, wxEXPAND);

    m_mainSizer->Add(m_bottomPaginationBar.panel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(5));
    m_mainSizer->Hide(m_bottomPaginationBar.panel);

    Bind(EVT_SHOW_NODE_CONTENT, &MyCardViewPanel::OnShowFolderContent, this);
    Bind(wxEVT_SIZE, &MyCardViewPanel::OnSize2, this);
    // SetFocus();
}

MyCardViewPanel::~MyCardViewPanel(){
    for (MyCard* card : m_cardList){
        if (card) card->Destroy();
    }
    m_cardList.clear();
}

MyCardViewPanel::PaginationBar MyCardViewPanel::CreatePaginationBar(){
    PaginationBar bar;
    bar.panel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    wxBoxSizer* sizer = new wxBoxSizer(wxHORIZONTAL);

    bar.firstBtn = new wxButton(bar.panel, wxID_ANY, L"首页", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    bar.prevBtn = new wxButton(bar.panel, wxID_ANY, L"上一页", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    bar.infoText = new wxStaticText(bar.panel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxALIGN_CENTER_HORIZONTAL);
    bar.nextBtn = new wxButton(bar.panel, wxID_ANY, L"下一页", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    bar.lastBtn = new wxButton(bar.panel, wxID_ANY, L"末页", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);

    const int gap = FromDIP(6);
    const int padV = FromDIP(4);
    sizer->AddStretchSpacer(1);
    sizer->Add(bar.firstBtn, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM | wxRIGHT, padV);
    sizer->Add(bar.prevBtn, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM | wxRIGHT, gap);
    sizer->Add(bar.infoText, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, gap);
    sizer->Add(bar.nextBtn, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM | wxLEFT, gap);
    sizer->Add(bar.lastBtn, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM | wxLEFT, padV);
    sizer->AddStretchSpacer(1);

    bar.panel->SetSizer(sizer);

    bar.firstBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_paginator.FirstPage()) {
            RenderCurrentPage(true);
        }
    });
    bar.prevBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_paginator.PrevPage()) {
            RenderCurrentPage(true);
        }
    });
    bar.nextBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_paginator.NextPage()) {
            RenderCurrentPage(true);
        }
    });
    bar.lastBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_paginator.LastPage()) {
            RenderCurrentPage(true);
        }
    });

    return bar;
}

void MyCardViewPanel::ApplyPaginationBarTheme(const PaginationBar& bar, bool isDark){
    if (!bar.panel) {
        return;
    }
    const wxColour barBg = isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgSecondary;
    const wxColour fg = isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary;
    const wxColour subFg = isDark ? ThemeColours::DarkTextSecondary : ThemeColours::LightTextSecondary;

    bar.panel->SetBackgroundColour(barBg);
    bar.panel->SetForegroundColour(fg);

    auto styleCtrl = [&](wxWindow* w, const wxColour& bg, const wxColour& textFg) {
        if (!w) return;
        HWND hwnd = (HWND)w->GetHWND();
        if (hwnd) {
            ::SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
        }
        w->SetBackgroundColour(bg);
        w->SetForegroundColour(textFg);
    };

    styleCtrl(bar.firstBtn, barBg, fg);
    styleCtrl(bar.prevBtn, barBg, fg);
    styleCtrl(bar.infoText, barBg, subFg);
    styleCtrl(bar.nextBtn, barBg, fg);
    styleCtrl(bar.lastBtn, barBg, fg);
    bar.panel->Refresh();
}

void MyCardViewPanel::UpdatePaginationControls(){
    const bool showPagination = m_paginator.IsPaginated();
    if (!showPagination) {
        if (m_topPaginationBar.panel && m_mainSizer->IsShown(m_topPaginationBar.panel)) {
            m_mainSizer->Hide(m_topPaginationBar.panel);
        }
        if (m_bottomPaginationBar.panel && m_mainSizer->IsShown(m_bottomPaginationBar.panel)) {
            m_mainSizer->Hide(m_bottomPaginationBar.panel);
        }
        return;
    }

    const CardPageRange range = m_paginator.CurrentRange();
    const wxString label = wxString::Format(
        L"第 %llu / %llu 页（共 %llu 项，显示 %llu-%llu）",
        static_cast<unsigned long long>(m_paginator.CurrentPage() + 1),
        static_cast<unsigned long long>(m_paginator.TotalPages()),
        static_cast<unsigned long long>(m_paginator.TotalItems()),
        static_cast<unsigned long long>(range.startIndex + 1),
        static_cast<unsigned long long>(range.endIndex));

    const bool canPrev = m_paginator.CanGoPrev();
    const bool canNext = m_paginator.CanGoNext();

    auto syncBar = [&](const PaginationBar& bar) {
        if (!bar.panel) return;
        if (bar.infoText) bar.infoText->SetLabelText(label);
        if (bar.firstBtn) bar.firstBtn->Enable(canPrev);
        if (bar.prevBtn) bar.prevBtn->Enable(canPrev);
        if (bar.nextBtn) bar.nextBtn->Enable(canNext);
        if (bar.lastBtn) bar.lastBtn->Enable(canNext);
        bar.panel->Layout();
        if (!m_mainSizer->IsShown(bar.panel)) {
            m_mainSizer->Show(bar.panel);
        }
    };

    syncBar(m_topPaginationBar);
    syncBar(m_bottomPaginationBar);
}

void MyCardViewPanel::EnsureCardIcons(){
    const char* color = GetMyAppInstance()->GetThemeColor();
    std::string colorStr = color ? color : "";
    if (!m_folderIcon.IsOk() || !m_noteIcon.IsOk() || m_cachedIconColor != colorStr) {
        char buff[4096];
        m_folderIcon = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_default_folder, color, 73), wxSize(24, 24));
        m_noteIcon = wxBitmapBundle::FromSVG(ChangeSVGColor(buff, icon_default_note, color, 73), wxSize(24, 24));
        m_cachedIconColor = colorStr;
    }
}

void MyCardViewPanel::RenderCurrentPage(bool resetScroll){
    {
        ScopedFreeze freezeGuard(this);
        CardViewResizeGuard::ScopedReflow reflowGuard(m_resizeGuard);

        // 销毁旧卡片
        for (MyCard* card : m_cardList){
            if (card) card->Destroy();
        }
        m_cardList.clear();
        m_resizeGuard.Reset();

        if (m_emptyMessageText && m_mainSizer->IsShown(m_emptyMessageText)){
            m_mainSizer->Hide(m_emptyMessageText);
        }

        if (m_currentCards.empty()){
            UpdatePaginationControls();
            if (m_emptyMessageText){
                m_mainSizer->Show(m_emptyMessageText);
            }
        } else{
            EnsureCardIcons();
            UpdatePaginationControls();

            const CardPageRange range = m_paginator.CurrentRange();
            const int panelWidth = GetClientSize().GetWidth();
            const int minValidWidth = FromDIP(20);
            const int maxWidth = panelWidth - FromDIP(5) * 2;
            const bool canWrapNow = panelWidth > minValidWidth;

            m_cardList.reserve(range.count());
            for (size_t i = range.startIndex; i < range.endIndex; ++i){
                MyCard* card = new MyCard(this, m_currentCards[i], wxID_ANY);
                if (canWrapNow){
                    card->UpdateContentWrap(panelWidth);
                    if (maxWidth > 0){
                        card->SetMaxSize(wxSize(maxWidth, wxDefaultCoord));
                    }
                }
                m_cardList.push_back(card);
                m_cardsSizer->Add(card, 0, wxEXPAND | wxALL, FromDIP(5));
            }

            if (canWrapNow){
                m_resizeGuard.RecordLayoutWidth(panelWidth);
            }
        }

        m_mainSizer->Layout();
        FitInside();

        // 若 FitInside() 导致滚动条出现或消失从而改变了客户区宽度，在同一次 Freeze 内完成二次收敛
        if (!m_cardList.empty()){
            const int minValidWidth = FromDIP(20);
            const int postLayoutWidth = GetClientSize().GetWidth();
            if (postLayoutWidth > minValidWidth && postLayoutWidth != m_resizeGuard.LastLayoutWidth()){
                const int adjustedMaxWidth = postLayoutWidth - FromDIP(5) * 2;
                for (MyCard* card : m_cardList){
                    if (card){
                        card->UpdateContentWrap(postLayoutWidth);
                        if (adjustedMaxWidth > 0){
                            card->SetMaxSize(wxSize(adjustedMaxWidth, wxDefaultCoord));
                        }
                    }
                }
                m_resizeGuard.RecordLayoutWidth(postLayoutWidth);
                m_mainSizer->Layout();
                FitInside();
            }
        }

        if (resetScroll){
            Scroll(0, 0);
        }
    }
    Refresh();
}

void MyCardViewPanel::LoadCards(const std::vector<CardData>& cards){
    if (&m_currentCards != &cards){
        m_currentCards = cards;
    }
    m_paginator.Reset(m_currentCards.size());
    RenderCurrentPage(true);
}

void MyCardViewPanel::ShowEmptyMessage(){
    if (m_topPaginationBar.panel && m_mainSizer->IsShown(m_topPaginationBar.panel)) {
        m_mainSizer->Hide(m_topPaginationBar.panel);
    }
    if (m_bottomPaginationBar.panel && m_mainSizer->IsShown(m_bottomPaginationBar.panel)) {
        m_mainSizer->Hide(m_bottomPaginationBar.panel);
    }
    m_mainSizer->Show(m_emptyMessageText);
    m_mainSizer->Layout();
}

void MyCardViewPanel::ClearView(){
    {
        ScopedFreeze freezeGuard(this);
        CardViewResizeGuard::ScopedReflow reflowGuard(m_resizeGuard);
        // 销毁旧卡片
        for (MyCard* card : m_cardList){
            if (card) card->Destroy();
        }
        m_cardList.clear();
        m_currentCards.clear();
        m_paginator.Clear();
        m_resizeGuard.Reset();
        UpdatePaginationControls();
        m_mainSizer->Layout();
        FitInside();
        Scroll(0, 0);
    }
    Refresh();
}

void MyCardViewPanel::ApplyTheme(bool isDark, bool reloadCards) {
    HWND hwndPanel = (HWND)GetHWND();
    if (hwndPanel) {
        ::SetWindowTheme(hwndPanel, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
        ::SendMessageW(hwndPanel, WM_THEMECHANGED, 0, 0);
    }
    const wxColour bgColor = isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
    SetBackgroundColour(bgColor);
    if (m_emptyMessageText) {
        m_emptyMessageText->SetForegroundColour(isDark ? ThemeColours::DarkTextSecondary : wxColour(128, 128, 128));
        m_emptyMessageText->SetBackgroundColour(bgColor);
    }
    ApplyPaginationBarTheme(m_topPaginationBar, isDark);
    ApplyPaginationBarTheme(m_bottomPaginationBar, isDark);
    m_cachedIconColor.clear();
    if (reloadCards && !m_currentCards.empty()) {
        RenderCurrentPage(false);
    } else {
        Refresh();
    }
}

void MyCardViewPanel::OnShowFolderContent(wxTreeEvent& event){
    std::unique_ptr<std::vector<CardData>> cardList(static_cast<std::vector<CardData>*>(event.GetClientData()));

    if (!cardList) return;

    auto* mf = static_cast<MainFrame*>(wxGetTopLevelParent(this));
    if (!mf || !mf->m_tree) return;
    auto item1 = mf->m_tree->GetSelection();
    auto item2 = event.GetItem();
    if (item1 == item2){
        LoadCards(*cardList);
    }
}

void MyCardViewPanel::OnSize2(wxSizeEvent& event){
    const int panelWidth = GetClientSize().GetWidth();
    const int minValidWidth = FromDIP(20);
    if (!m_resizeGuard.ShouldReflow(panelWidth, minValidWidth, !m_cardList.empty())){
        event.Skip();
        return;
    }

    CardViewResizeGuard::ScopedReflow reflowGuard(m_resizeGuard);
    m_resizeGuard.RecordLayoutWidth(panelWidth);
    const int maxWidth = panelWidth - FromDIP(5) * 2;

    {
        ScopedFreeze freezeGuard(this);
        // 遍历当前页卡片并更新换行
        for (MyCard* card : m_cardList){
            if (card){
                card->UpdateContentWrap(panelWidth);
                if (maxWidth > 0){
                    card->SetMaxSize(wxSize(maxWidth, wxDefaultCoord));
                }
            }
        }

        // 重新布局 MyCardViewPanel 的主 Sizer 并更新滚动条范围
        m_mainSizer->Layout();
        FitInside();
    }

    event.Skip();
}
