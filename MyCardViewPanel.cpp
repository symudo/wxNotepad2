#include "pch.h"

#include "MyCardViewPanel.h"
#include "CardViewHelpers.h"
#include "events.h"
#include "mainFrame.h"
#include "MyTreeCtrl.h"
#include "App.h"
#include "Helper.h"
#include "SVG_ICON.h"
#include <wx/dcbuffer.h>
#include <algorithm>

namespace {

struct PreviewSegment {
    wxString text;
    bool highlighted = false;
};

struct PreviewRun {
    wxString text;
    bool highlighted = false;
    int width = 0;
};

void ApplyNativeButtonTheme(wxButton* btn, bool isDark, const wxColour& bg, const wxColour& fg) {
    if (!btn) return;
    HWND hwnd = (HWND)btn->GetHWND();
    if (hwnd) {
        ::SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
    }
    btn->SetBackgroundColour(bg);
    btn->SetForegroundColour(fg);
}

} // namespace

class HighlightedPreviewCtrl : public wxPanel {
public:
    HighlightedPreviewCtrl(wxWindow* parent, const wxString& rawSnippet)
        : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE) {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetDoubleBuffered(true);

        const std::string utf8 = WxStringToUtf8StdString(rawSnippet);
        const auto parsed = CardViewHelpers::ParseHighlightedSnippet(utf8);
        m_segments.reserve(parsed.size());
        for (const auto& seg : parsed) {
            m_segments.push_back(PreviewSegment{
                wxString::FromUTF8(seg.text.data(), seg.text.size()),
                seg.highlighted
            });
        }

        Bind(wxEVT_PAINT, &HighlightedPreviewCtrl::OnPaint, this);
    }

    void SetThemeColors(const wxColour& bg, const wxColour& fg, const wxColour& hlBg, const wxColour& hlFg) {
        m_bgColor = bg;
        m_fgColor = fg;
        m_hlBgColor = hlBg;
        m_hlFgColor = hlFg;
        SetBackgroundColour(bg);
        Refresh();
    }

    void UpdateWrapWidth(int width) {
        if (width <= 0) {
            return;
        }
        m_wrapWidth = width;
        RebuildLines();
        Refresh();
    }

private:
    std::vector<PreviewSegment> m_segments;
    std::vector<std::vector<PreviewRun>> m_lines;
    wxColour m_bgColor = ThemeColours::LightBgBase;
    wxColour m_fgColor = ThemeColours::LightTextPrimary;
    wxColour m_hlBgColor = ThemeColours::LightHighlightBg;
    wxColour m_hlFgColor = ThemeColours::LightHighlightFg;
    int m_wrapWidth = 200;
    int m_lineHeight = 18;

    void RebuildLines() {
        m_lines.clear();

        wxClientDC dc(this);
        wxFont normalFont = GetFont();
        wxFont boldFont = normalFont;
        boldFont.SetWeight(wxFONTWEIGHT_BOLD);

        dc.SetFont(normalFont);
        m_lineHeight = std::max(dc.GetCharHeight() + FromDIP(4), FromDIP(16));

        const int maxWidth = std::max(m_wrapWidth, FromDIP(40));
        const int lineCap = MAX_PREVIEW_LINES;
        std::vector<PreviewRun> currentLine;
        int currentX = 0;
        bool truncated = false;

        auto pushCurrentLine = [&]() -> bool {
            m_lines.push_back(std::move(currentLine));
            currentLine.clear();
            currentX = 0;
            if (static_cast<int>(m_lines.size()) >= lineCap) {
                truncated = true;
                return false;
            }
            return true;
        };

        auto appendRun = [&](const wxString& txt, bool hl, int w) {
            if (txt.IsEmpty()) return;
            if (!currentLine.empty() && currentLine.back().highlighted == hl) {
                currentLine.back().text += txt;
                currentLine.back().width += w;
            } else {
                currentLine.push_back(PreviewRun{ txt, hl, w });
            }
            currentX += w;
        };

        for (const auto& seg : m_segments) {
            if (truncated) break;
            dc.SetFont(seg.highlighted ? boldFont : normalFont);

            wxString runBuf;
            int runWidth = 0;

            auto flushBuf = [&]() {
                if (!runBuf.IsEmpty()) {
                    appendRun(runBuf, seg.highlighted, runWidth);
                    runBuf.Clear();
                    runWidth = 0;
                }
            };

            for (size_t i = 0; i < seg.text.length(); ++i) {
                const wxUniChar ch = seg.text[i];
                if (ch == '\r') {
                    continue;
                }
                if (ch == '\n') {
                    flushBuf();
                    if (!pushCurrentLine()) {
                        break;
                    }
                    continue;
                }

                wxString chStr(ch);
                int chW = 0;
                int chH = 0;
                dc.GetTextExtent(chStr, &chW, &chH);

                if (currentX + runWidth + chW > maxWidth && (currentX > 0 || runWidth > 0)) {
                    flushBuf();
                    if (!pushCurrentLine()) {
                        break;
                    }
                }
                runBuf += chStr;
                runWidth += chW;
            }
            flushBuf();
        }

        if (!truncated && !currentLine.empty()) {
            m_lines.push_back(std::move(currentLine));
        }

        if (truncated && !m_lines.empty()) {
            dc.SetFont(normalFont);
            int ellW = 0, ellH = 0;
            dc.GetTextExtent(L"...", &ellW, &ellH);
            m_lines.back().push_back(PreviewRun{ L"...", false, ellW });
        }

        const int visibleLines = std::max(1, static_cast<int>(m_lines.size()));
        const int totalHeight = visibleLines * m_lineHeight + FromDIP(2);
        SetMinSize(wxSize(maxWidth, totalHeight));
    }

    void OnPaint(wxPaintEvent&) {
        wxAutoBufferedPaintDC dc(this);
        const wxSize sz = GetClientSize();
        dc.SetBrush(wxBrush(m_bgColor));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, sz.GetWidth(), sz.GetHeight());

        wxFont normalFont = GetFont();
        wxFont boldFont = normalFont;
        boldFont.SetWeight(wxFONTWEIGHT_BOLD);

        const int padX = FromDIP(2);
        const int padY = FromDIP(1);
        const int radius = FromDIP(2);
        int y = FromDIP(1);

        for (const auto& line : m_lines) {
            int x = 0;
            for (const auto& run : line) {
                if (run.highlighted) {
                    dc.SetFont(boldFont);
                    dc.SetBrush(wxBrush(m_hlBgColor));
                    dc.SetPen(*wxTRANSPARENT_PEN);
                    dc.DrawRoundedRectangle(
                        std::max(0, x - padX),
                        y,
                        run.width + padX * 2,
                        std::max(1, m_lineHeight - padY * 2),
                        radius
                    );
                    dc.SetTextForeground(m_hlFgColor);
                    dc.DrawText(run.text, x, y + padY);
                } else {
                    dc.SetFont(normalFont);
                    dc.SetTextForeground(m_fgColor);
                    dc.DrawText(run.text, x, y + padY);
                }
                x += run.width;
            }
            y += m_lineHeight;
        }
    }
};

MyCard::MyCard(wxWindow* parent, const CardData& data, wxWindowID id)
    : wxPanel(parent, id, wxDefaultPosition, wxDefaultSize, wxBORDER_SIMPLE | wxFULL_REPAINT_ON_RESIZE),
    Id(data.id),
    noteId(data.noteId),
    m_treeItemId(data.treeItemId),
    m_rawContentPreview(data.contentPreview),
    m_hasHighlightMarkers(data.hasHighlightMarkers),
    m_isDark(GetMyAppInstance()->GetDarkMode()) {
    SetDoubleBuffered(true);

    const auto& icon_note = static_cast<MyCardViewPanel*>(parent)->m_noteIcon;
    const auto& icon_folder = static_cast<MyCardViewPanel*>(parent)->m_folderIcon;

    wxBoxSizer* outerSizer = new wxBoxSizer(wxVERTICAL);
    wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);

    // 标题栏
    m_titleBar = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    wxBoxSizer* titleSizer = new wxBoxSizer(wxHORIZONTAL);

    m_iconBitmap = new wxStaticBitmap(m_titleBar, wxID_ANY, data.type == 0 ? icon_folder : icon_note);
    titleSizer->Add(m_iconBitmap, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(2));

    m_titleText = new wxStaticText(m_titleBar, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    m_titleText->SetLabelText(data.name);
    wxFont titleFont = GetFont();
    titleFont.SetPointSize(titleFont.GetPointSize() + 5);
    titleFont.SetWeight(wxFONTWEIGHT_BOLD);
    m_titleText->SetFont(titleFont);

    titleSizer->Add(m_titleText, 0, wxALIGN_CENTER_VERTICAL | wxALL, 0);
    titleSizer->AddSpacer(FromDIP(40));

    m_infoText = new wxStaticText(m_titleBar, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    m_infoText->SetLabelText(data.info);
    titleSizer->Add(m_infoText, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxLEFT, FromDIP(5));

    m_dateText = new wxStaticText(m_titleBar, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    m_dateText->SetLabelText(data.date);
    titleSizer->Add(m_dateText, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxLEFT, FromDIP(5));
    if (data.type == 0){
        m_dateText->Hide();
    }

    m_titleBar->SetSizerAndFit(titleSizer);
    m_titleBar->Layout();
    mainSizer->Add(m_titleBar, 0, wxEXPAND);

    // 内容预览文本（搜索结果使用支持高亮渲染的控件，普通卡片保持 wxStaticText）
    wxFont contentFont = GetFont();
    if (m_hasHighlightMarkers) {
        m_highlightedPreview = new HighlightedPreviewCtrl(this, m_rawContentPreview);
        m_highlightedPreview->SetFont(contentFont);
        mainSizer->Add(m_highlightedPreview, 1, wxEXPAND | wxALL, FromDIP(5));
    } else {
        m_contentPreviewText = new wxStaticText(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END | wxALIGN_LEFT);
        m_contentPreviewText->SetLabelText(m_rawContentPreview);
        m_contentPreviewText->SetFont(contentFont);
        mainSizer->Add(m_contentPreviewText, 1, wxEXPAND | wxALL, FromDIP(5));
    }

    // 留出 2px 内边距以清晰绘制选中焦点框而不被标题栏覆盖
    outerSizer->Add(mainSizer, 1, wxEXPAND | wxALL, FromDIP(2));
    SetSizerAndFit(outerSizer);
    Layout();

    UpdateVisualState();

    // 绑定交互事件并设置手型指针
    wxCursor handCursor(wxCURSOR_HAND);
    auto bindInteractive = [this, &handCursor](wxWindow* window) {
        if (!window) return;
        window->SetCursor(handCursor);
        window->Bind(wxEVT_ENTER_WINDOW, &MyCard::OnMouseEnter, this);
        window->Bind(wxEVT_LEAVE_WINDOW, &MyCard::OnMouseLeave, this);
        window->Bind(wxEVT_LEFT_DOWN, &MyCard::OnLeftDown, this);
        window->Bind(wxEVT_LEFT_DCLICK, &MyCard::OnLeftDClick, this);
        window->Bind(wxEVT_RIGHT_UP, &MyCard::OnRightUp, this);
    };
    bindInteractive(this);
    bindInteractive(m_titleBar);
    bindInteractive(m_iconBitmap);
    bindInteractive(m_titleText);
    bindInteractive(m_infoText);
    bindInteractive(m_dateText);
    bindInteractive(m_contentPreviewText);
    bindInteractive(m_highlightedPreview);

    Bind(wxEVT_PAINT, &MyCard::OnPaint, this);
}

void MyCard::UpdateVisualState() {
    wxColour bgColor;
    wxColour titleBgColor;
    wxColour primaryTextColor;
    wxColour secondaryTextColor;
    wxColour hlBgColor;
    wxColour hlFgColor;

    if (m_isDark) {
        bgColor = m_isSelected ? ThemeColours::DarkCardSelectedBg
            : (m_isHovered ? ThemeColours::DarkCardHoverBg : ThemeColours::DarkBgBase);
        titleBgColor = m_isSelected ? ThemeColours::DarkSelection
            : (m_isHovered ? ThemeColours::DarkCardTitleHoverBg : wxColour(DARK_BG_ACCENT_GREEN));
        primaryTextColor = ThemeColours::DarkTextPrimary;
        secondaryTextColor = ThemeColours::DarkTextSecondary;
        hlBgColor = ThemeColours::DarkHighlightBg;
        hlFgColor = ThemeColours::DarkHighlightFg;
    } else {
        bgColor = m_isSelected ? ThemeColours::LightCardSelectedBg
            : (m_isHovered ? ThemeColours::LightCardHoverBg : ThemeColours::LightBgBase);
        titleBgColor = m_isSelected ? ThemeColours::LightSelection
            : (m_isHovered ? ThemeColours::LightCardTitleHoverBg : wxColour(LIGHT_BG_ACCENT_GREEN));
        primaryTextColor = ThemeColours::LightTextPrimary;
        secondaryTextColor = ThemeColours::LightTextSecondary;
        hlBgColor = ThemeColours::LightHighlightBg;
        hlFgColor = ThemeColours::LightHighlightFg;
    }

    SetBackgroundColour(bgColor);
    if (m_titleBar) {
        m_titleBar->SetBackgroundColour(titleBgColor);
        m_titleBar->Refresh();
    }
    if (m_titleText) {
        m_titleText->SetForegroundColour(primaryTextColor);
        m_titleText->SetBackgroundColour(titleBgColor);
        m_titleText->Refresh();
    }
    if (m_infoText) {
        m_infoText->SetForegroundColour(secondaryTextColor);
        m_infoText->SetBackgroundColour(titleBgColor);
        m_infoText->Refresh();
    }
    if (m_dateText) {
        m_dateText->SetForegroundColour(secondaryTextColor);
        m_dateText->SetBackgroundColour(titleBgColor);
        m_dateText->Refresh();
    }
    if (m_contentPreviewText) {
        m_contentPreviewText->SetForegroundColour(primaryTextColor);
        m_contentPreviewText->SetBackgroundColour(bgColor);
        m_contentPreviewText->Refresh();
    }
    if (m_highlightedPreview) {
        m_highlightedPreview->SetThemeColors(bgColor, primaryTextColor, hlBgColor, hlFgColor);
    }
    Refresh();
}

void MyCard::SetSelected(bool selected) {
    if (m_isSelected == selected) {
        return;
    }
    m_isSelected = selected;
    UpdateVisualState();
}

void MyCard::ApplyTheme(bool isDark) {
    m_isDark = isDark;
    UpdateVisualState();
}

void MyCard::UpdateContentWrap(int newParentWidth){
    if (!GetSizer()){
        return;
    }

    // 卡片占据父面板宽度减去两侧外边距 (FromDIP(5) * 2) 与卡片内部边距 (FromDIP(2) * 2 + FromDIP(5) * 2)
    int cardWidth = newParentWidth - FromDIP(5) * 2;
    int wrapWidth = cardWidth - FromDIP(2) * 2 - FromDIP(5) * 2;

    if (wrapWidth > 0){
        if (m_highlightedPreview) {
            m_highlightedPreview->UpdateWrapWidth(wrapWidth);
        } else if (m_contentPreviewText) {
            m_contentPreviewText->SetLabelText(m_rawContentPreview);
            m_contentPreviewText->Wrap(wrapWidth);
        }
        GetSizer()->Layout();
    }
}

void MyCard::ActivateCard() {
    wxCommandEvent customEvent(EVT_CARD_LEFT_DCLICK, GetId());
    customEvent.SetInt(Id);
    wxPostEvent(wxGetTopLevelParent(this), customEvent);
}

void MyCard::OpenContextMenuAt(const wxPoint& screenPos) {
    wxCommandEvent customEvent(EVT_CARD_CONTEXT_MENU, GetId());
    customEvent.SetInt(Id);
    customEvent.SetString(wxString::Format(L"%d,%d", screenPos.x, screenPos.y));
    wxPostEvent(wxGetTopLevelParent(this), customEvent);
}

void MyCard::OnPaint(wxPaintEvent&) {
    wxPaintDC dc(this);
    if (m_isSelected) {
        const wxSize sz = GetClientSize();
        const int ringWidth = std::max(1, FromDIP(2));
        const wxColour ringColor = m_isDark ? ThemeColours::DarkCardFocusRing : ThemeColours::LightCardFocusRing;
        dc.SetBrush(*wxTRANSPARENT_BRUSH);
        dc.SetPen(wxPen(ringColor, ringWidth));
        const int inset = ringWidth / 2;
        dc.DrawRectangle(
            inset,
            inset,
            std::max(1, sz.GetWidth() - ringWidth),
            std::max(1, sz.GetHeight() - ringWidth)
        );
    }
}

void MyCard::OnMouseEnter(wxMouseEvent& event) {
    if (!m_isHovered) {
        m_isHovered = true;
        UpdateVisualState();
    }
    event.Skip();
}

void MyCard::OnMouseLeave(wxMouseEvent& event) {
    if (m_isHovered && !GetScreenRect().Contains(wxGetMousePosition())) {
        m_isHovered = false;
        UpdateVisualState();
    }
    event.Skip();
}

void MyCard::OnLeftDown(wxMouseEvent& event) {
    if (auto* panel = dynamic_cast<MyCardViewPanel*>(GetParent())) {
        panel->SelectCard(this, true);
    }
    event.Skip();
}

void MyCard::OnLeftDClick(wxMouseEvent& event){
    if (auto* panel = dynamic_cast<MyCardViewPanel*>(GetParent())) {
        panel->SelectCard(this, true);
    }
    event.StopPropagation();
    ActivateCard();
}

void MyCard::OnRightUp(wxMouseEvent& event) {
    if (auto* panel = dynamic_cast<MyCardViewPanel*>(GetParent())) {
        panel->SelectCard(this, true);
    }
    event.StopPropagation();
    OpenContextMenuAt(wxGetMousePosition());
}

MyCardViewPanel::MyCardViewPanel(wxWindow* parent, wxWindowID id)
    : wxScrolledWindow(parent, id, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxHSCROLL),
    m_mainSizer(new wxBoxSizer(wxVERTICAL)) {

    SetDoubleBuffered(true);
    SetScrollRate(0, 20);
    SetSizer(m_mainSizer);
    bool isDark = GetMyAppInstance()->GetDarkMode();
    SetBackgroundColour(isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);

    // 顶部紧凑内联标题栏
    m_headerPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    wxBoxSizer* headerSizer = new wxBoxSizer(wxHORIZONTAL);

    m_headerTitleText = new wxStaticText(m_headerPanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    wxFont headerFont = m_headerTitleText->GetFont();
    headerFont.SetPointSize(headerFont.GetPointSize() + 1);
    headerFont.SetWeight(wxFONTWEIGHT_BOLD);
    m_headerTitleText->SetFont(headerFont);

    m_headerCountText = new wxStaticText(m_headerPanel, wxID_ANY, wxEmptyString);
    m_headerPrimaryBtn = new wxButton(m_headerPanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_headerSecondaryBtn = new wxButton(m_headerPanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);

    headerSizer->Add(m_headerTitleText, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    headerSizer->Add(m_headerCountText, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    headerSizer->AddStretchSpacer(1);
    headerSizer->Add(m_headerPrimaryBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));
    headerSizer->Add(m_headerSecondaryBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));

    wxBoxSizer* headerOuter = new wxBoxSizer(wxVERTICAL);
    headerOuter->Add(headerSizer, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(6));
    m_headerPanel->SetSizer(headerOuter);

    m_mainSizer->Add(m_headerPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));
    m_mainSizer->Hide(m_headerPanel);

    // 上下文空状态面板
    m_emptyStatePanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    wxBoxSizer* emptySizer = new wxBoxSizer(wxVERTICAL);

    m_emptyTitleText = new wxStaticText(m_emptyStatePanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxALIGN_CENTER_HORIZONTAL);
    wxFont emptyTitleFont = m_emptyTitleText->GetFont();
    emptyTitleFont.SetPointSize(emptyTitleFont.GetPointSize() + 2);
    emptyTitleFont.SetWeight(wxFONTWEIGHT_BOLD);
    m_emptyTitleText->SetFont(emptyTitleFont);

    m_emptyHintText = new wxStaticText(m_emptyStatePanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxALIGN_CENTER_HORIZONTAL);
    m_emptyActionBtn = new wxButton(m_emptyStatePanel, wxID_ANY, wxEmptyString);

    emptySizer->AddSpacer(FromDIP(28));
    emptySizer->Add(m_emptyTitleText, 0, wxALIGN_CENTER_HORIZONTAL | wxLEFT | wxRIGHT, FromDIP(16));
    emptySizer->AddSpacer(FromDIP(8));
    emptySizer->Add(m_emptyHintText, 0, wxALIGN_CENTER_HORIZONTAL | wxLEFT | wxRIGHT, FromDIP(16));
    emptySizer->AddSpacer(FromDIP(14));
    emptySizer->Add(m_emptyActionBtn, 0, wxALIGN_CENTER_HORIZONTAL | wxBOTTOM, FromDIP(24));
    m_emptyStatePanel->SetSizer(emptySizer);

    m_mainSizer->Add(m_emptyStatePanel, 0, wxEXPAND | wxALL, FromDIP(10));
    m_mainSizer->Hide(m_emptyStatePanel);

    ApplyHeaderAndEmptyTheme(isDark);

    // 按钮回调
    m_headerPrimaryBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ExecuteAction(m_headerPrimaryAction); });
    m_headerSecondaryBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ExecuteAction(m_headerSecondaryAction); });
    m_emptyActionBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ExecuteAction(m_emptyAction); });

    // 窗口与定时器事件
    m_resizeTimer.Bind(wxEVT_TIMER, &MyCardViewPanel::OnResizeTimer, this);
    Bind(EVT_SHOW_NODE_CONTENT, &MyCardViewPanel::OnShowFolderContent, this);
    Bind(wxEVT_SIZE, &MyCardViewPanel::OnSize2, this);
    Bind(wxEVT_CHAR_HOOK, &MyCardViewPanel::OnCharHook, this);
    Bind(wxEVT_KEY_DOWN, &MyCardViewPanel::OnKeyDown, this);
    Bind(wxEVT_LEFT_DOWN, &MyCardViewPanel::OnPanelLeftDown, this);
}

MyCardViewPanel::~MyCardViewPanel(){
    m_resizeTimer.Stop();
    for (MyCard* card : m_cardList){
        if (card) card->Destroy();
    }
    m_cardList.clear();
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

void MyCardViewPanel::ApplyHeaderAndEmptyTheme(bool isDark) {
    const wxColour panelBg = isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
    const wxColour headerBg = isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgSecondary;
    const wxColour primaryFg = isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary;
    const wxColour secondaryFg = isDark ? ThemeColours::DarkTextSecondary : ThemeColours::LightTextSecondary;

    if (m_headerPanel) {
        m_headerPanel->SetBackgroundColour(headerBg);
    }
    if (m_headerTitleText) {
        m_headerTitleText->SetForegroundColour(primaryFg);
        m_headerTitleText->SetBackgroundColour(headerBg);
    }
    if (m_headerCountText) {
        m_headerCountText->SetForegroundColour(secondaryFg);
        m_headerCountText->SetBackgroundColour(headerBg);
    }
    ApplyNativeButtonTheme(m_headerPrimaryBtn, isDark, headerBg, primaryFg);
    ApplyNativeButtonTheme(m_headerSecondaryBtn, isDark, headerBg, primaryFg);

    if (m_emptyStatePanel) {
        m_emptyStatePanel->SetBackgroundColour(panelBg);
    }
    if (m_emptyTitleText) {
        m_emptyTitleText->SetForegroundColour(primaryFg);
        m_emptyTitleText->SetBackgroundColour(panelBg);
    }
    if (m_emptyHintText) {
        m_emptyHintText->SetForegroundColour(secondaryFg);
        m_emptyHintText->SetBackgroundColour(panelBg);
    }
    ApplyNativeButtonTheme(m_emptyActionBtn, isDark, headerBg, primaryFg);
}

void MyCardViewPanel::UpdateHeaderBar() {
    if (!m_headerPanel) return;

    const int count = static_cast<int>(m_currentCards.size());
    wxString titleLabel;
    wxString countLabel;

    m_headerPrimaryAction = CardPanelAction::None;
    m_headerSecondaryAction = CardPanelAction::None;
    m_headerPrimaryBtn->Hide();
    m_headerSecondaryBtn->Hide();

    switch (m_currentContext.kind) {
    case CardViewKind::Search:
        titleLabel = wxString::Format(L"搜索：%s", m_currentContext.searchQuery);
        countLabel = (count > 0)
            ? wxString::Format(L"共 %d 条匹配结果", count)
            : wxString(L"未找到匹配结果");
        m_headerPrimaryBtn->SetLabel(L"新的搜索");
        m_headerPrimaryAction = CardPanelAction::NewSearch;
        m_headerPrimaryBtn->Show();
        m_headerSecondaryBtn->SetLabel(L"关闭搜索");
        m_headerSecondaryAction = CardPanelAction::CloseSearch;
        m_headerSecondaryBtn->Show();
        break;
    case CardViewKind::TagsRoot:
        titleLabel = m_currentContext.title.IsEmpty() ? wxString(L"标签") : m_currentContext.title;
        countLabel = wxString::Format(L"共 %d 个标签", count);
        if (m_currentContext.canCreateTag) {
            m_headerPrimaryBtn->SetLabel(L"新建标签");
            m_headerPrimaryAction = CardPanelAction::NewTag;
            m_headerPrimaryBtn->Show();
        }
        break;
    case CardViewKind::TagItem:
        titleLabel = wxString::Format(L"标签：%s", m_currentContext.title);
        countLabel = wxString::Format(L"共 %d 条笔记", count);
        m_headerPrimaryBtn->SetLabel(L"新的搜索");
        m_headerPrimaryAction = CardPanelAction::NewSearch;
        m_headerPrimaryBtn->Show();
        break;
    case CardViewKind::Recent:
        titleLabel = m_currentContext.title.IsEmpty() ? wxString(L"最近") : m_currentContext.title;
        countLabel = wxString::Format(L"共 %d 项", count);
        m_headerPrimaryBtn->SetLabel(L"新的搜索");
        m_headerPrimaryAction = CardPanelAction::NewSearch;
        m_headerPrimaryBtn->Show();
        break;
    case CardViewKind::Trash:
        titleLabel = m_currentContext.title.IsEmpty() ? wxString(L"回收站") : m_currentContext.title;
        countLabel = wxString::Format(L"共 %d 项", count);
        if (m_currentContext.canEmptyTrash && count > 0) {
            m_headerPrimaryBtn->SetLabel(L"清空回收站");
            m_headerPrimaryAction = CardPanelAction::EmptyTrash;
            m_headerPrimaryBtn->Show();
        }
        break;
    case CardViewKind::Folder:
    default:
        titleLabel = m_currentContext.title.IsEmpty() ? wxString(L"全部") : m_currentContext.title;
        countLabel = wxString::Format(L"共 %d 项", count);
        if (m_currentContext.canCreateNote) {
            m_headerPrimaryBtn->SetLabel(L"新建笔记");
            m_headerPrimaryAction = CardPanelAction::NewNote;
            m_headerPrimaryBtn->Show();
        } else {
            m_headerPrimaryBtn->SetLabel(L"新建文件夹");
            m_headerPrimaryAction = CardPanelAction::NewFolder;
            m_headerPrimaryBtn->Show();
        }
        break;
    }

    m_headerTitleText->SetLabelText(titleLabel);
    m_headerCountText->SetLabelText(countLabel);
    m_headerPanel->Layout();
    m_mainSizer->Show(m_headerPanel);
}

void MyCardViewPanel::UpdateEmptyStateContent() {
    if (!m_emptyStatePanel) return;

    wxString title;
    wxString hint;
    wxString btnLabel;
    m_emptyAction = CardPanelAction::None;

    switch (m_currentContext.kind) {
    case CardViewKind::Search:
        title = wxString::Format(L"未找到与“%s”匹配的笔记", m_currentContext.searchQuery);
        hint = L"请尝试更换关键词、减少空格，或重新发起全局搜索。";
        btnLabel = L"新的搜索";
        m_emptyAction = CardPanelAction::NewSearch;
        break;
    case CardViewKind::TagsRoot:
        title = L"还没有创建任何标签";
        hint = L"创建标签后可以跨文件夹整理和快速筛选笔记。";
        btnLabel = L"新建标签";
        m_emptyAction = CardPanelAction::NewTag;
        break;
    case CardViewKind::TagItem:
        title = wxString::Format(L"标签“%s”下暂无笔记", m_currentContext.title);
        hint = L"在笔记编辑界面或右键菜单中可将笔记归入此标签。";
        btnLabel = L"查看全部笔记";
        m_emptyAction = CardPanelAction::ShowAllNotes;
        break;
    case CardViewKind::Recent:
        title = L"暂无最近记录";
        hint = L"新建、编辑或浏览笔记后，最近记录会自动出现在这里。";
        btnLabel = L"新建笔记";
        m_emptyAction = CardPanelAction::NewNote;
        break;
    case CardViewKind::Trash:
        title = L"回收站为空";
        hint = L"删除的笔记和文件夹会暂存在这里，支持还原或彻底清理。";
        btnLabel.Clear();
        m_emptyAction = CardPanelAction::None;
        break;
    case CardViewKind::Folder:
    default:
        title = L"此文件夹暂无内容";
        hint = m_currentContext.canCreateNote
            ? wxString(L"点击下方按钮新建笔记，或从左侧树中拖入已有内容。")
            : wxString(L"点击下方按钮新建文件夹以整理网页收集内容。");
        if (m_currentContext.canCreateNote) {
            btnLabel = L"新建笔记";
            m_emptyAction = CardPanelAction::NewNote;
        } else {
            btnLabel = L"新建文件夹";
            m_emptyAction = CardPanelAction::NewFolder;
        }
        break;
    }

    m_emptyTitleText->SetLabelText(title);
    m_emptyHintText->SetLabelText(hint);
    if (m_emptyAction != CardPanelAction::None && !btnLabel.IsEmpty()) {
        m_emptyActionBtn->SetLabel(btnLabel);
        m_emptyActionBtn->Show();
    } else {
        m_emptyActionBtn->Hide();
    }
    m_emptyStatePanel->Layout();
}

void MyCardViewPanel::ExecuteAction(CardPanelAction action) {
    auto* mf = dynamic_cast<MainFrame*>(wxGetTopLevelParent(this));
    if (!mf) return;

    auto dispatchMenu = [mf](int menuId) {
        wxCommandEvent evt(wxEVT_MENU, menuId);
        wxPostEvent(mf, evt);
    };

    switch (action) {
    case CardPanelAction::NewNote:
        dispatchMenu(MainFrame::MENU_NEW_NOTE);
        break;
    case CardPanelAction::NewFolder:
        dispatchMenu(MainFrame::MENU_NEW_FOLDER);
        break;
    case CardPanelAction::NewTag:
        dispatchMenu(MainFrame::MENU_NEW_TAG);
        break;
    case CardPanelAction::NewSearch:
        dispatchMenu(MainFrame::MENU_FIND_SQL);
        break;
    case CardPanelAction::CloseSearch:
        if (mf->m_tree) {
            mf->m_tree->CloseGlobalSearch();
        }
        break;
    case CardPanelAction::EmptyTrash:
        dispatchMenu(MainFrame::MENU_EMPTY_RECYCLE_BIN);
        break;
    case CardPanelAction::ShowAllNotes:
        if (mf->m_tree) {
            mf->m_tree->SelectFolderRoot();
        }
        break;
    case CardPanelAction::None:
    default:
        break;
    }
}

void MyCardViewPanel::LoadCards(const std::vector<CardData>& cards, const CardViewContext& context){
    m_resizeTimer.Stop();
    if (&cards != &m_currentCards) {
        m_currentCards = cards;
    }
    if (&context != &m_currentContext) {
        m_currentContext = context;
    }
    m_selectedIndex = -1;

    Freeze();

    if (!cards.empty()) {
        EnsureCardIcons();
    }
    // 销毁旧卡片
    for (MyCard* card : m_cardList){
        card->Destroy();
    }
    m_cardList.clear();

    UpdateHeaderBar();

    if (m_emptyStatePanel && m_mainSizer->IsShown(m_emptyStatePanel)){
        m_mainSizer->Hide(m_emptyStatePanel);
    }

    int panelWidth = GetClientSize().GetWidth();
    m_lastLayoutWidth = panelWidth;

    if (cards.empty()){
        ShowEmptyMessage();
    } else{
        int maxWidth = panelWidth - FromDIP(5) * 2;
        for (const CardData& data : cards){
            MyCard* card = new MyCard(this, data, wxID_ANY);
            if (panelWidth > FromDIP(20)){
                card->UpdateContentWrap(panelWidth);
                if (maxWidth > 0){
                    card->SetMaxSize(wxSize(maxWidth, wxDefaultCoord));
                }
            }
            m_cardList.push_back(card);
            m_mainSizer->Add(card, 0, wxEXPAND | wxALL, FromDIP(5));
        }
    }
    m_mainSizer->Layout();
    FitInside();
    Scroll(0, 0);
    Thaw();
    Refresh();
}

void MyCardViewPanel::ShowEmptyMessage(){
    UpdateEmptyStateContent();
    m_mainSizer->Show(m_emptyStatePanel);
    m_mainSizer->Layout();
}

void MyCardViewPanel::ClearView(){
    m_resizeTimer.Stop();
    Freeze();
    for (MyCard* card : m_cardList){
        card->Destroy();
    }
    m_cardList.clear();
    m_currentCards.clear();
    m_selectedIndex = -1;
    if (m_headerPanel && m_mainSizer->IsShown(m_headerPanel)) {
        m_mainSizer->Hide(m_headerPanel);
    }
    if (m_emptyStatePanel && m_mainSizer->IsShown(m_emptyStatePanel)) {
        m_mainSizer->Hide(m_emptyStatePanel);
    }
    Layout();
    Thaw();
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
    ApplyHeaderAndEmptyTheme(isDark);
    m_cachedIconColor.clear();

    if (reloadCards && !m_currentCards.empty()) {
        const int prevSelected = m_selectedIndex;
        LoadCards(m_currentCards, m_currentContext);
        if (prevSelected >= 0 && prevSelected < static_cast<int>(m_cardList.size())) {
            SelectCardByIndex(prevSelected, false);
        }
    } else {
        for (MyCard* card : m_cardList) {
            if (card) {
                card->ApplyTheme(isDark);
            }
        }
        Refresh();
    }
}

void MyCardViewPanel::SelectCard(MyCard* card, bool focusPanel) {
    if (!card) return;
    for (size_t i = 0; i < m_cardList.size(); ++i) {
        if (m_cardList[i] == card) {
            SelectCardByIndex(static_cast<int>(i), false);
            break;
        }
    }
    if (focusPanel) {
        SetFocus();
    }
}

void MyCardViewPanel::SelectCardByIndex(int index, bool ensureVisible) {
    if (m_cardList.empty()) {
        m_selectedIndex = -1;
        return;
    }
    if (index < 0 || index >= static_cast<int>(m_cardList.size())) {
        return;
    }
    if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_cardList.size()) && m_selectedIndex != index) {
        if (m_cardList[m_selectedIndex]) {
            m_cardList[m_selectedIndex]->SetSelected(false);
        }
    }
    m_selectedIndex = index;
    if (m_cardList[m_selectedIndex]) {
        m_cardList[m_selectedIndex]->SetSelected(true);
    }
    if (ensureVisible) {
        EnsureCardVisible(m_selectedIndex);
    }
}

void MyCardViewPanel::EnsureCardVisible(int index) {
    if (index < 0 || index >= static_cast<int>(m_cardList.size())) return;
    MyCard* card = m_cardList[index];
    if (!card) return;

    int unitX = 0;
    int unitY = 0;
    GetScrollPixelsPerUnit(&unitX, &unitY);
    if (unitY <= 0) return;

    int startX = 0;
    int startY = 0;
    GetViewStart(&startX, &startY);

    const int clientH = GetClientSize().GetHeight();
    const int cardTop = card->GetPosition().y;
    const int cardBottom = cardTop + card->GetSize().GetHeight();
    const int pad = FromDIP(6);

    if (cardTop < pad) {
        const int deltaUnits = (pad - cardTop + unitY - 1) / unitY;
        Scroll(startX, std::max(0, startY - deltaUnits));
    } else if (cardBottom > clientH - pad) {
        const int deltaUnits = (cardBottom - (clientH - pad) + unitY - 1) / unitY;
        Scroll(startX, startY + deltaUnits);
    }
}

void MyCardViewPanel::ActivateSelectedCard() {
    if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_cardList.size())) {
        if (MyCard* card = m_cardList[m_selectedIndex]) {
            card->ActivateCard();
        }
    }
}

void MyCardViewPanel::OpenSelectedCardContextMenu() {
    if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_cardList.size())) {
        if (MyCard* card = m_cardList[m_selectedIndex]) {
            const wxPoint screenPos = card->ClientToScreen(wxPoint(FromDIP(24), FromDIP(24)));
            card->OpenContextMenuAt(screenPos);
        }
    }
}

void MyCardViewPanel::OnShowFolderContent(wxTreeEvent& event){
    std::unique_ptr<CardViewPayload> payload(static_cast<CardViewPayload*>(event.GetClientData()));

    if (!payload) return;

    auto* mf = static_cast<MainFrame*>(wxGetTopLevelParent(this));
    if (!mf || !mf->m_tree) return;
    auto item1 = mf->m_tree->GetSelection();
    auto item2 = event.GetItem();
    if (item1 == item2){
        LoadCards(payload->cards, payload->context);
    }
}

void MyCardViewPanel::RelayoutCardsForWidth(int panelWidth) {
    if (!CardViewHelpers::ShouldRelayoutForWidth(panelWidth, m_lastLayoutWidth)) {
        return;
    }
    m_lastLayoutWidth = panelWidth;

    Freeze();
    int maxWidth = panelWidth - FromDIP(5) * 2;
    for (MyCard* card : m_cardList){
        if (card){
            card->UpdateContentWrap(panelWidth);
            if (maxWidth > 0){
                card->SetMaxSize(wxSize(maxWidth, wxDefaultCoord));
            }
        }
    }
    m_mainSizer->Layout();
    FitInside();
    Thaw();
}

void MyCardViewPanel::OnSize2(wxSizeEvent& event){
    event.Skip();
    int panelWidth = GetClientSize().GetWidth();
    if (!CardViewHelpers::ShouldRelayoutForWidth(panelWidth, m_lastLayoutWidth)) {
        return;
    }
    if (m_cardList.empty()) {
        m_lastLayoutWidth = panelWidth;
        m_mainSizer->Layout();
        FitInside();
        return;
    }
    // 使用短定时器防抖快速拖拽调整尺寸，避免高频逐帧重排引发闪烁
    m_resizeTimer.Start(kResizeDebounceMs, wxTIMER_ONE_SHOT);
}

void MyCardViewPanel::OnResizeTimer(wxTimerEvent&) {
    RelayoutCardsForWidth(GetClientSize().GetWidth());
}

void MyCardViewPanel::OnCharHook(wxKeyEvent& event) {
    if (m_cardList.empty()) {
        event.Skip();
        return;
    }

    const int key = event.GetKeyCode();
    wxWindow* focused = wxWindow::FindFocus();
    const bool onButton = dynamic_cast<wxButton*>(focused) != nullptr;

    if (key == WXK_DOWN || key == WXK_RIGHT) {
        const int next = CardViewHelpers::ComputeNextCardSelection(
            m_selectedIndex, static_cast<int>(m_cardList.size()), CardViewHelpers::CardNavAction::Next);
        SelectCardByIndex(next, true);
        return;
    }
    if (key == WXK_UP || key == WXK_LEFT) {
        const int prev = CardViewHelpers::ComputeNextCardSelection(
            m_selectedIndex, static_cast<int>(m_cardList.size()), CardViewHelpers::CardNavAction::Previous);
        SelectCardByIndex(prev, true);
        return;
    }
    if (key == WXK_HOME) {
        const int first = CardViewHelpers::ComputeNextCardSelection(
            m_selectedIndex, static_cast<int>(m_cardList.size()), CardViewHelpers::CardNavAction::First);
        SelectCardByIndex(first, true);
        return;
    }
    if (key == WXK_END) {
        const int last = CardViewHelpers::ComputeNextCardSelection(
            m_selectedIndex, static_cast<int>(m_cardList.size()), CardViewHelpers::CardNavAction::Last);
        SelectCardByIndex(last, true);
        return;
    }
    if ((key == WXK_RETURN || key == WXK_NUMPAD_ENTER) && !onButton && m_selectedIndex >= 0) {
        ActivateSelectedCard();
        return;
    }
    if ((key == WXK_WINDOWS_MENU || (key == WXK_F10 && event.ShiftDown())) && m_selectedIndex >= 0) {
        OpenSelectedCardContextMenu();
        return;
    }

    event.Skip();
}

void MyCardViewPanel::OnKeyDown(wxKeyEvent& event) {
    OnCharHook(event);
}

void MyCardViewPanel::OnPanelLeftDown(wxMouseEvent& event) {
    SetFocus();
    event.Skip();
}
