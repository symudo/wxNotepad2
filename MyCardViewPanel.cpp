#include "pch.h"
#include "MyCardViewPanel.h"
#include "CardViewHelpers.h"
#include "App.h"
#include "events.h"
#include "mainFrame.h"
#include "MyTreeCtrl.h"
#include "HelperCore.h"
#include "ThemeColours.h"
#include "WxStringHelper.h"
#include "SVG_ICON.h"

#include <algorithm>
#include <uxtheme.h>
#include <wx/dcbuffer.h>
#include <wx/dcclient.h>
#include <wx/vlbox.h>

namespace {

void ApplyNativeButtonTheme(wxButton* btn, bool isDark, const wxColour& bg, const wxColour& fg) {
    if (!btn) return;
    HWND hwnd = (HWND)btn->GetHWND();
    if (hwnd) {
        ::SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
        ::SendMessageW(hwnd, WM_THEMECHANGED, 0, 0);
    }
    btn->SetBackgroundColour(bg);
    btn->SetForegroundColour(fg);
}

} // namespace

// 虚拟自绘卡片列表（1 个 HWND 承载任意数量卡片，仅测量和绘制可见行）
class CardVListBox : public wxVListBox {
public:
    CardVListBox(MyCardViewPanel* owner, wxWindowID id = wxID_ANY)
        : wxVListBox(owner, id, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxFULL_REPAINT_ON_RESIZE | wxBORDER_NONE),
          m_owner(owner) {
        SetDoubleBuffered(true);
        SetMargins(0, 0);

        const bool isDark = GetMyAppInstance()->GetDarkMode();
        SetBackgroundColour(isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);

        Bind(wxEVT_SIZE, &CardVListBox::OnSize, this);
        Bind(wxEVT_DPI_CHANGED, &CardVListBox::OnDpiChanged, this);
        Bind(wxEVT_MOTION, &CardVListBox::OnMotion, this);
        Bind(wxEVT_LEAVE_WINDOW, &CardVListBox::OnMouseLeave, this);
        Bind(wxEVT_LEFT_DOWN, &CardVListBox::OnLeftDown, this);
        Bind(wxEVT_LEFT_DCLICK, &CardVListBox::OnLeftDClick, this);
        Bind(wxEVT_RIGHT_UP, &CardVListBox::OnRightUp, this);
    }

    void SetCards(const std::vector<CardData>* cards) {
        m_cards = cards;
        m_hoveredIndex = wxNOT_FOUND;
        SetCursor(wxNullCursor);

        const size_t count = m_cards ? m_cards->size() : 0;
        m_layoutCache.Reset(count, GetClientSize().GetWidth());
        SetSelection(wxNOT_FOUND);
        SetItemCount(count);
        if (count > 0) {
            ScrollToRow(0);
        }
        RefreshAll();
    }

    void ApplyTheme(bool isDark) {
        HWND hwnd = (HWND)GetHWND();
        if (hwnd) {
            ::SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
            ::SendMessageW(hwnd, WM_THEMECHANGED, 0, 0);
        }
        SetBackgroundColour(isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);
        Refresh();
    }

    void SelectIndex(int index, bool ensureVisible) {
        if (!m_cards || m_cards->empty()) {
            SetSelection(wxNOT_FOUND);
            return;
        }
        if (index < 0 || index >= static_cast<int>(m_cards->size())) {
            return;
        }
        SetSelection(index);
        if (ensureVisible) {
            const size_t row = static_cast<size_t>(index);
            if (!IsRowVisible(row)) {
                ScrollToRow(row);
            }
        }
        Refresh();
    }

    void ActivateCard(int index) {
        if (!m_cards || index < 0 || index >= static_cast<int>(m_cards->size())) {
            return;
        }
        wxCommandEvent customEvent(EVT_CARD_LEFT_DCLICK, GetId());
        customEvent.SetInt((*m_cards)[static_cast<size_t>(index)].id);
        wxPostEvent(wxGetTopLevelParent(this), customEvent);
    }

    void OpenContextMenuForIndex(int index, const wxPoint& screenPos) {
        if (!m_cards || index < 0 || index >= static_cast<int>(m_cards->size())) {
            return;
        }
        wxContextMenuEvent customEvent(EVT_CARD_CONTEXT_MENU, GetId());
        customEvent.SetInt((*m_cards)[static_cast<size_t>(index)].id);
        customEvent.SetPosition(screenPos);
        wxPostEvent(wxGetTopLevelParent(this), customEvent);
    }

    void OpenSelectedCardContextMenu() {
        const int sel = GetSelection();
        if (!m_cards || sel == wxNOT_FOUND || sel < 0 || sel >= static_cast<int>(m_cards->size())) {
            return;
        }
        const wxRect itemRect = GetItemRect(static_cast<size_t>(sel));
        const wxPoint clientPos = itemRect.IsEmpty()
            ? wxPoint(FromDIP(24), FromDIP(24))
            : wxPoint(itemRect.x + FromDIP(24), itemRect.y + FromDIP(24));
        OpenContextMenuForIndex(sel, ClientToScreen(clientPos));
    }

protected:
    wxCoord OnMeasureItem(size_t n) const override {
        if (!m_cards || n >= m_cards->size()) {
            return 0;
        }

        const int currentWidth = GetClientSize().GetWidth();
        if (currentWidth != m_layoutCache.GetPanelWidth()) {
            m_layoutCache.OnPanelWidthChanged(currentWidth);
        }

        if (const auto cachedHeight = m_layoutCache.GetCachedHeight(n)) {
            return static_cast<wxCoord>(*cachedHeight);
        }

        wxClientDC dc(const_cast<CardVListBox*>(this));
        const CardViewLayout::CachedCardLayout& layout = GetOrComputeCardLayout(n, dc);
        return static_cast<wxCoord>(layout.height);
    }

    void OnDrawBackground(wxDC& dc, const wxRect& rect, size_t WXUNUSED(n)) const override {
        const bool isDark = GetMyAppInstance()->GetDarkMode();
        const wxColour panelBgColor = isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.SetBrush(wxBrush(panelBgColor));
        dc.DrawRectangle(rect);
    }

    void OnDrawItem(wxDC& dc, const wxRect& rect, size_t n) const override {
        if (!m_cards || n >= m_cards->size()) {
            return;
        }

        const CardData& card = (*m_cards)[n];
        const bool isDark = GetMyAppInstance()->GetDarkMode();
        const bool isSelected = IsSelected(n);
        const bool isHovered = (static_cast<int>(n) == m_hoveredIndex);

        wxColour cardBgColor = isDark ? wxColour(DARK_BG_BASE) : *wxWHITE;
        wxColour titleBgColor = isDark ? wxColour(DARK_BG_ACCENT_GREEN) : wxColour(LIGHT_BG_ACCENT_GREEN);
        if (isSelected) {
            cardBgColor = isDark ? ThemeColours::DarkCardSelectedBg : ThemeColours::LightCardSelectedBg;
            titleBgColor = isDark ? ThemeColours::DarkCardTitleHoverBg : ThemeColours::LightCardTitleHoverBg;
        } else if (isHovered) {
            cardBgColor = isDark ? ThemeColours::DarkCardHoverBg : ThemeColours::LightCardHoverBg;
            titleBgColor = isDark ? ThemeColours::DarkCardTitleHoverBg : ThemeColours::LightCardTitleHoverBg;
        }

        const wxColour primaryTextColor = isDark ? wxColour(DARK_TEXT_PRIMARY) : *wxBLACK;
        const wxColour secondaryTextColor = isDark ? wxColour(DARK_TEXT_SECONDARY) : *wxBLACK;
        const wxColour borderColor = isDark ? wxColour(0x3E, 0x3E, 0x42) : wxColour(0xC0, 0xC0, 0xC0);
        const wxColour focusRingColor = isDark ? ThemeColours::DarkCardFocusRing : ThemeColours::LightCardFocusRing;
        const wxColour highlightBgColor = isDark ? ThemeColours::DarkHighlightBg : ThemeColours::LightHighlightBg;
        const wxColour highlightFgColor = isDark ? ThemeColours::DarkHighlightFg : ThemeColours::LightHighlightFg;

        const CardViewLayout::CardLayoutMetrics metrics = ComputeLayoutMetrics(dc);
        const CardViewLayout::CachedCardLayout& layout = GetOrComputeCardLayout(n, dc);

        wxRect cardRect = rect;
        cardRect.Deflate(metrics.outerMargin, metrics.outerMargin);
        if (cardRect.width <= 2 * metrics.borderWidth || cardRect.height <= 2 * metrics.borderWidth) {
            return;
        }

        wxRect innerRect = cardRect;
        innerRect.Deflate(metrics.borderWidth, metrics.borderWidth);

        // 1. 卡片背景填充
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.SetBrush(wxBrush(cardBgColor));
        dc.DrawRectangle(innerRect);

        // 2. 标题栏背景填充
        const int titleBarH = std::min(metrics.titleBarHeight, innerRect.height);
        const wxRect titleBarRect(innerRect.x, innerRect.y, innerRect.width, titleBarH);
        dc.SetBrush(wxBrush(titleBgColor));
        dc.DrawRectangle(titleBarRect);

        const wxFont normalFont = GetFont();
        wxFont boldFont = normalFont;
        boldFont.SetWeight(wxFONTWEIGHT_BOLD);
        wxFont titleFont = normalFont;
        titleFont.SetPointSize(titleFont.GetPointSize() + 5);
        titleFont.SetWeight(wxFONTWEIGHT_BOLD);

        auto measureWithCurrentFont = [&dc](std::string_view sv) -> int {
            if (sv.empty()) {
                return 0;
            }
            return dc.GetTextExtent(wxString::FromUTF8(sv.data(), sv.size())).GetWidth();
        };

        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);

        // 3. 标题栏内容（图标、加粗标题、信息、日期）
        {
            wxDCClipper titleClip(dc, titleBarRect);
            const int iconPad = FromDIP(2);
            const int sidePad = FromDIP(5);
            const int titleSpacer = FromDIP(40);

            int leftX = titleBarRect.x + iconPad;
            int rightX = titleBarRect.x + titleBarRect.width;

            // 3a. 文件夹或笔记图标
            if (m_owner) {
                const wxBitmapBundle& iconBundle = (card.type == 0) ? m_owner->m_folderIcon : m_owner->m_noteIcon;
                if (iconBundle.IsOk()) {
                    const wxBitmap bmp = iconBundle.GetBitmapFor(const_cast<CardVListBox*>(this));
                    if (bmp.IsOk()) {
                        const wxSize bmpSize = bmp.GetLogicalSize();
                        const int iconY = titleBarRect.y + (titleBarRect.height - bmpSize.y) / 2;
                        dc.DrawBitmap(bmp, leftX, iconY, true);
                        leftX += bmpSize.x + iconPad;
                    } else {
                        leftX += FromDIP(24) + iconPad;
                    }
                } else {
                    leftX += FromDIP(24) + iconPad;
                }
            }

            // 3b. 右侧日期（仅笔记显示，文件夹隐藏）
            if (card.type != 0 && !card.date.IsEmpty() && rightX > leftX + 2 * sidePad) {
                dc.SetFont(normalFont);
                dc.SetTextForeground(secondaryTextColor);
                const std::string dateUtf8 = WxStringToUtf8StdString(card.date);
                const int maxDateWidth = std::max(0, rightX - leftX - 2 * sidePad);
                const std::string fittedDate = CardViewLayout::EllipsizeTextEnd(
                    dateUtf8, maxDateWidth, measureWithCurrentFont);
                if (!fittedDate.empty()) {
                    const wxString dateWx = wxString::FromUTF8(fittedDate.data(), fittedDate.size());
                    const wxSize dateSize = dc.GetTextExtent(dateWx);
                    const int dateX = rightX - sidePad - dateSize.x;
                    const int dateY = titleBarRect.y + (titleBarRect.height - dateSize.y) / 2;
                    dc.DrawText(dateWx, dateX, dateY);
                    rightX = dateX - sidePad;
                }
            }

            // 3c. 左侧加粗标题
            if (!card.name.IsEmpty() && rightX > leftX) {
                dc.SetFont(titleFont);
                dc.SetTextForeground(primaryTextColor);
                const std::string nameUtf8 = WxStringToUtf8StdString(card.name);
                const int maxTitleWidth = std::max(0, rightX - leftX);
                const std::string fittedTitle = CardViewLayout::EllipsizeTextEnd(
                    nameUtf8, maxTitleWidth, measureWithCurrentFont);
                if (!fittedTitle.empty()) {
                    const wxString titleWx = wxString::FromUTF8(fittedTitle.data(), fittedTitle.size());
                    const wxSize titleSize = dc.GetTextExtent(titleWx);
                    const int titleY = titleBarRect.y + (titleBarRect.height - titleSize.y) / 2;
                    dc.DrawText(titleWx, leftX, titleY);
                    leftX += titleSize.x;
                }
            }

            // 3d. 标题与日期之间的信息文本
            if (!card.info.IsEmpty()) {
                const int infoStartX = leftX + titleSpacer + sidePad;
                const int maxInfoWidth = rightX - sidePad - infoStartX;
                if (maxInfoWidth > 0) {
                    dc.SetFont(normalFont);
                    dc.SetTextForeground(secondaryTextColor);
                    const std::string infoUtf8 = WxStringToUtf8StdString(card.info);
                    const std::string fittedInfo = CardViewLayout::EllipsizeTextEnd(
                        infoUtf8, maxInfoWidth, measureWithCurrentFont);
                    if (!fittedInfo.empty()) {
                        const wxString infoWx = wxString::FromUTF8(fittedInfo.data(), fittedInfo.size());
                        const wxSize infoSize = dc.GetTextExtent(infoWx);
                        const int infoY = titleBarRect.y + (titleBarRect.height - infoSize.y) / 2;
                        dc.DrawText(infoWx, infoStartX, infoY);
                    }
                }
            }
        }

        // 4. 自动换行内容预览（普通文本或 FTS5 高亮片段）
        const wxRect contentRect(
            innerRect.x + metrics.contentPadding,
            titleBarRect.y + titleBarRect.height + metrics.contentPadding,
            std::max(0, innerRect.width - 2 * metrics.contentPadding),
            std::max(0, innerRect.height - titleBarRect.height - 2 * metrics.contentPadding));

        if (contentRect.width > 0 && contentRect.height > 0) {
            wxDCClipper contentClip(dc, contentRect);
            int curY = contentRect.y;

            if (card.hasHighlightMarkers) {
                const int hlPadX = FromDIP(2);
                const int hlRadius = FromDIP(2);
                for (const auto& line : layout.highlightedLines) {
                    int curX = contentRect.x;
                    for (const auto& run : line) {
                        if (run.text.empty()) {
                            continue;
                        }
                        const wxString runWx = wxString::FromUTF8(run.text.data(), run.text.size());
                        dc.SetFont(run.highlighted ? boldFont : normalFont);
                        const wxSize runSize = dc.GetTextExtent(runWx);
                        if (run.highlighted) {
                            dc.SetPen(*wxTRANSPARENT_PEN);
                            dc.SetBrush(wxBrush(highlightBgColor));
                            dc.DrawRoundedRectangle(
                                curX - hlPadX,
                                curY,
                                runSize.x + 2 * hlPadX,
                                metrics.lineHeight,
                                hlRadius);
                            dc.SetTextForeground(highlightFgColor);
                        } else {
                            dc.SetTextForeground(primaryTextColor);
                        }
                        dc.DrawText(runWx, curX, curY);
                        curX += runSize.x;
                    }
                    curY += metrics.lineHeight;
                }
            } else if (!layout.wrappedLines.empty()) {
                dc.SetFont(normalFont);
                dc.SetTextForeground(primaryTextColor);
                for (const std::string& line : layout.wrappedLines) {
                    if (!line.empty()) {
                        dc.DrawText(wxString::FromUTF8(line.data(), line.size()), contentRect.x, curY);
                    }
                    curY += metrics.lineHeight;
                }
            }
        }

        // 5. 卡片边框 / 选中焦点框（2px 主题焦点环）
        dc.SetBrush(*wxTRANSPARENT_BRUSH);
        if (isSelected) {
            const int ringWidth = std::max(2, FromDIP(2));
            dc.SetPen(wxPen(focusRingColor, ringWidth));
            wxRect ringRect = cardRect;
            ringRect.Deflate(ringWidth / 2, ringWidth / 2);
            dc.DrawRectangle(ringRect);
        } else {
            dc.SetPen(wxPen(borderColor, metrics.borderWidth));
            dc.DrawRectangle(cardRect);
        }
    }

private:
    MyCardViewPanel* m_owner = nullptr;
    const std::vector<CardData>* m_cards = nullptr;
    int m_hoveredIndex = wxNOT_FOUND;
    mutable CardViewLayout::CardLayoutCache m_layoutCache;

    CardViewLayout::CardLayoutMetrics ComputeLayoutMetrics(wxDC& dc) const {
        CardViewLayout::CardLayoutMetrics metrics;
        metrics.outerMargin = FromDIP(5);
        metrics.borderWidth = 1;
        metrics.contentPadding = FromDIP(5);

        const wxFont normalFont = GetFont();
        dc.SetFont(normalFont);
        int normalLineHeight = dc.GetCharHeight();
        if (normalLineHeight <= 0) {
            normalLineHeight = FromDIP(18);
        }
        metrics.lineHeight = normalLineHeight;

        wxFont titleFont = normalFont;
        titleFont.SetPointSize(titleFont.GetPointSize() + 5);
        titleFont.SetWeight(wxFONTWEIGHT_BOLD);
        dc.SetFont(titleFont);
        int titleTextHeight = dc.GetCharHeight();
        dc.SetFont(normalFont);

        const int iconPad = FromDIP(2);
        const int iconTotalHeight = FromDIP(24) + 2 * iconPad;
        metrics.titleBarHeight = std::max({
            iconTotalHeight,
            titleTextHeight + 2 * iconPad,
            normalLineHeight + 2 * iconPad
        });

        return metrics;
    }

    const CardViewLayout::CachedCardLayout& GetOrComputeCardLayout(size_t index, wxDC& dc) const {
        const int currentWidth = GetClientSize().GetWidth();
        if (currentWidth != m_layoutCache.GetPanelWidth()) {
            m_layoutCache.OnPanelWidthChanged(currentWidth);
        }

        const CardViewLayout::CardLayoutMetrics metrics = ComputeLayoutMetrics(dc);
        const CardData& card = (*m_cards)[index];
        const std::string previewUtf8 = WxStringToUtf8StdString(card.contentPreview);

        auto measureWidth = [&dc](std::string_view sv) -> int {
            if (sv.empty()) {
                return 0;
            }
            return dc.GetTextExtent(wxString::FromUTF8(sv.data(), sv.size())).GetWidth();
        };

        if (card.hasHighlightMarkers) {
            // 使用加粗字体进行保守宽度测量，避免高亮加粗片段在行尾被裁切
            wxFont boldFont = GetFont();
            boldFont.SetWeight(wxFONTWEIGHT_BOLD);
            dc.SetFont(boldFont);
            return m_layoutCache.GetOrComputeHighlighted(
                index,
                previewUtf8,
                metrics,
                measureWidth,
                CardViewHelpers::kFtsHighlightStart,
                CardViewHelpers::kFtsHighlightEnd);
        }

        dc.SetFont(GetFont());
        return m_layoutCache.GetOrCompute(index, previewUtf8, metrics, measureWidth);
    }

    void UpdateHoverIndex(int newHovered) {
        if (newHovered == m_hoveredIndex) {
            return;
        }
        const int oldHovered = m_hoveredIndex;
        m_hoveredIndex = newHovered;

        SetCursor(m_hoveredIndex != wxNOT_FOUND ? wxCursor(wxCURSOR_HAND) : wxNullCursor);

        const size_t count = m_cards ? m_cards->size() : 0;
        if (oldHovered >= 0 && static_cast<size_t>(oldHovered) < count) {
            RefreshRow(static_cast<size_t>(oldHovered));
        }
        if (m_hoveredIndex >= 0 && static_cast<size_t>(m_hoveredIndex) < count) {
            RefreshRow(static_cast<size_t>(m_hoveredIndex));
        }
    }

    void OnSize(wxSizeEvent& event) {
        const int panelWidth = GetClientSize().GetWidth();
        if (m_layoutCache.OnPanelWidthChanged(panelWidth)) {
            if (m_cards && !m_cards->empty()) {
                RefreshAll();
            }
        }
        event.Skip();
    }

    void OnDpiChanged(wxDPIChangedEvent& event) {
        m_layoutCache.InvalidateAll();
        if (m_cards && !m_cards->empty()) {
            RefreshAll();
        } else {
            Refresh();
        }
        event.Skip();
    }

    void OnMotion(wxMouseEvent& event) {
        int hit = VirtualHitTest(event.GetPosition().y);
        if (!m_cards || hit < 0 || static_cast<size_t>(hit) >= m_cards->size()) {
            hit = wxNOT_FOUND;
        }
        UpdateHoverIndex(hit);
        event.Skip();
    }

    void OnMouseLeave(wxMouseEvent& event) {
        UpdateHoverIndex(wxNOT_FOUND);
        event.Skip();
    }

    void OnLeftDown(wxMouseEvent& event) {
        const int hit = VirtualHitTest(event.GetPosition().y);
        if (m_cards && hit != wxNOT_FOUND && static_cast<size_t>(hit) < m_cards->size()) {
            SetSelection(hit);
            SetFocus();
            Refresh();
            return;
        }
        SetFocus();
        event.Skip();
    }

    void OnLeftDClick(wxMouseEvent& event) {
        const int hit = VirtualHitTest(event.GetPosition().y);
        if (m_cards && hit != wxNOT_FOUND && static_cast<size_t>(hit) < m_cards->size()) {
            SetSelection(hit);
            SetFocus();
            event.StopPropagation();
            ActivateCard(hit);
            return;
        }
        event.Skip();
    }

    void OnRightUp(wxMouseEvent& event) {
        const int hit = VirtualHitTest(event.GetPosition().y);
        if (m_cards && hit != wxNOT_FOUND && static_cast<size_t>(hit) < m_cards->size()) {
            SetSelection(hit);
            SetFocus();
            Refresh();
            event.StopPropagation();
            OpenContextMenuForIndex(hit, wxGetMousePosition());
            return;
        }
        event.Skip();
    }
};

MyCardViewPanel::MyCardViewPanel(wxWindow* parent, wxWindowID id)
    : wxPanel(parent, id, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxBORDER_NONE),
      m_mainSizer(new wxBoxSizer(wxVERTICAL)) {

    SetDoubleBuffered(true);
    SetSizer(m_mainSizer);
    const bool isDark = GetMyAppInstance()->GetDarkMode();
    SetBackgroundColour(isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);

    // 1. 顶部紧凑内联标题栏（固定在顶部，不随虚拟卡片列表滚动消失）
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

    // 2. 虚拟自绘卡片列表（O(1) HWND）
    m_cardListBox = new CardVListBox(this, wxID_ANY);
    m_mainSizer->Add(m_cardListBox, 1, wxEXPAND);
    m_mainSizer->Hide(m_cardListBox);

    // 3. 上下文空状态面板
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

    m_mainSizer->Add(m_emptyStatePanel, 1, wxEXPAND | wxALL, FromDIP(10));
    m_mainSizer->Hide(m_emptyStatePanel);

    ApplyHeaderAndEmptyTheme(isDark);

    // 按钮回调
    m_headerPrimaryBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ExecuteAction(m_headerPrimaryAction); });
    m_headerSecondaryBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ExecuteAction(m_headerSecondaryAction); });
    m_emptyActionBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ExecuteAction(m_emptyAction); });

    // 窗口事件
    Bind(EVT_SHOW_FOLDER_CONTENT, &MyCardViewPanel::OnShowFolderContent, this);
    Bind(wxEVT_CHAR_HOOK, &MyCardViewPanel::OnCharHook, this);
}

MyCardViewPanel::~MyCardViewPanel() = default;

void MyCardViewPanel::EnsureCardIcons() {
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

void MyCardViewPanel::LoadCards(const std::vector<CardData>& cards, const CardViewContext& context) {
    if (&cards != &m_currentCards) {
        m_currentCards = cards;
    }
    if (&context != &m_currentContext) {
        m_currentContext = context;
    }

    Freeze();

    if (!m_currentCards.empty()) {
        EnsureCardIcons();
    }

    UpdateHeaderBar();

    if (m_currentCards.empty()) {
        if (m_cardListBox) {
            m_cardListBox->SetCards(&m_currentCards);
            m_mainSizer->Hide(m_cardListBox);
        }
        ShowEmptyMessage();
    } else {
        if (m_emptyStatePanel && m_mainSizer->IsShown(m_emptyStatePanel)) {
            m_mainSizer->Hide(m_emptyStatePanel);
        }
        if (m_cardListBox) {
            m_mainSizer->Show(m_cardListBox);
            m_mainSizer->Layout();
            m_cardListBox->SetCards(&m_currentCards);
        }
    }

    m_mainSizer->Layout();
    Thaw();
    Refresh();
}

void MyCardViewPanel::ShowEmptyMessage() {
    UpdateEmptyStateContent();
    m_mainSizer->Show(m_emptyStatePanel);
    m_mainSizer->Layout();
}

void MyCardViewPanel::ClearView() {
    Freeze();
    m_currentCards.clear();
    if (m_cardListBox) {
        m_cardListBox->SetCards(&m_currentCards);
        m_mainSizer->Hide(m_cardListBox);
    }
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
    const wxColour bgColor = isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
    SetBackgroundColour(bgColor);
    ApplyHeaderAndEmptyTheme(isDark);
    m_cachedIconColor.clear();
    if (reloadCards && !m_currentCards.empty()) {
        EnsureCardIcons();
    }
    if (m_cardListBox) {
        m_cardListBox->ApplyTheme(isDark);
    }
    Refresh();
}

void MyCardViewPanel::SelectCardByIndex(int index, bool ensureVisible) {
    if (m_cardListBox) {
        m_cardListBox->SelectIndex(index, ensureVisible);
    }
}

void MyCardViewPanel::ActivateSelectedCard() {
    if (m_cardListBox) {
        m_cardListBox->ActivateCard(m_cardListBox->GetSelection());
    }
}

void MyCardViewPanel::OpenSelectedCardContextMenu() {
    if (m_cardListBox) {
        m_cardListBox->OpenSelectedCardContextMenu();
    }
}

void MyCardViewPanel::OnShowFolderContent(ShowFolderContentEvent& event) {
    if (IsBeingDeleted()) {
        return;
    }
    auto* mf = static_cast<MainFrame*>(wxGetTopLevelParent(this));
    if (!mf || mf->IsExiting() || mf->IsBeingDeleted() || !mf->m_tree) {
        return;
    }
    if (event.GetGeneration() != mf->m_tree->GetSelectionGeneration()) {
        return;
    }
    const auto& cardList = event.GetCards();
    if (!cardList) {
        return;
    }
    LoadCards(*cardList, event.GetContext());
}

void MyCardViewPanel::OnCharHook(wxKeyEvent& event) {
    if (m_currentCards.empty() || !m_cardListBox || !m_cardListBox->IsShown()) {
        event.Skip();
        return;
    }

    // 当焦点在顶部操作按钮上时，放行方向键/回车等按键给按钮原生焦点导航
    wxWindow* focused = wxWindow::FindFocus();
    if (dynamic_cast<wxButton*>(focused) != nullptr) {
        event.Skip();
        return;
    }

    const int key = event.GetKeyCode();
    const int currentSel = m_cardListBox->GetSelection();
    const int totalCount = static_cast<int>(m_currentCards.size());

    if (key == WXK_DOWN || key == WXK_RIGHT) {
        const int next = CardViewHelpers::ComputeNextCardSelection(
            currentSel, totalCount, CardViewHelpers::CardNavAction::Next);
        SelectCardByIndex(next, true);
        return;
    }
    if (key == WXK_UP || key == WXK_LEFT) {
        const int prev = CardViewHelpers::ComputeNextCardSelection(
            currentSel, totalCount, CardViewHelpers::CardNavAction::Previous);
        SelectCardByIndex(prev, true);
        return;
    }
    if (key == WXK_HOME) {
        const int first = CardViewHelpers::ComputeNextCardSelection(
            currentSel, totalCount, CardViewHelpers::CardNavAction::First);
        SelectCardByIndex(first, true);
        return;
    }
    if (key == WXK_END) {
        const int last = CardViewHelpers::ComputeNextCardSelection(
            currentSel, totalCount, CardViewHelpers::CardNavAction::Last);
        SelectCardByIndex(last, true);
        return;
    }
    if ((key == WXK_RETURN || key == WXK_NUMPAD_ENTER) && currentSel != wxNOT_FOUND) {
        ActivateSelectedCard();
        return;
    }
    if ((key == WXK_WINDOWS_MENU || (key == WXK_F10 && event.ShiftDown())) && currentSel != wxNOT_FOUND) {
        OpenSelectedCardContextMenu();
        return;
    }

    event.Skip();
}
