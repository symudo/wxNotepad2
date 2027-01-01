#include "pch.h"

#include "MyCardViewPanel.h"
#include "events.h"
#include "mainFrame.h"
#include "MyTreeCtrl.h"
#include "App.h"
#include "Helper.h"
#include "SVG_ICON.h"

#include <algorithm>
#include <wx/dcbuffer.h>
#include <wx/dcclient.h>

MyCardViewPanel::MyCardViewPanel(wxWindow* parent, wxWindowID id)
    : wxVListBox(parent, id, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxFULL_REPAINT_ON_RESIZE) {
    SetDoubleBuffered(true);
    SetMargins(0, 0);

    const bool isDark = GetMyAppInstance()->GetDarkMode();
    SetBackgroundColour(isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);

    Bind(EVT_SHOW_FOLDER_CONTENT, &MyCardViewPanel::OnShowFolderContent, this);
    Bind(wxEVT_SIZE, &MyCardViewPanel::OnSize, this);
    Bind(wxEVT_DPI_CHANGED, &MyCardViewPanel::OnDpiChanged, this);
    Bind(wxEVT_LEFT_DCLICK, &MyCardViewPanel::OnLeftDClick, this);
    Bind(wxEVT_PAINT, &MyCardViewPanel::OnPaintEmpty, this);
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

CardViewLayout::CardLayoutMetrics MyCardViewPanel::ComputeLayoutMetrics(wxDC& dc) const {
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

const CardViewLayout::CachedCardLayout& MyCardViewPanel::GetOrComputeCardLayout(size_t index, wxDC& dc) const {
    const int currentWidth = GetClientSize().GetWidth();
    if (currentWidth != m_layoutCache.GetPanelWidth()) {
        m_layoutCache.OnPanelWidthChanged(currentWidth);
    }

    const CardViewLayout::CardLayoutMetrics metrics = ComputeLayoutMetrics(dc);
    dc.SetFont(GetFont());

    auto measureWidth = [&dc](std::string_view sv) -> int {
        if (sv.empty()) {
            return 0;
        }
        return dc.GetTextExtent(wxString::FromUTF8(sv.data(), sv.size())).GetWidth();
    };

    const std::string previewUtf8 = WxStringToUtf8StdString(m_currentCards[index].contentPreview);
    return m_layoutCache.GetOrCompute(index, previewUtf8, metrics, measureWidth);
}

wxCoord MyCardViewPanel::OnMeasureItem(size_t n) const {
    if (n >= m_currentCards.size()) {
        return 0;
    }

    const int currentWidth = GetClientSize().GetWidth();
    if (currentWidth != m_layoutCache.GetPanelWidth()) {
        m_layoutCache.OnPanelWidthChanged(currentWidth);
    }

    if (const auto cachedHeight = m_layoutCache.GetCachedHeight(n)) {
        return static_cast<wxCoord>(*cachedHeight);
    }

    wxClientDC dc(const_cast<MyCardViewPanel*>(this));
    const CardViewLayout::CachedCardLayout& layout = GetOrComputeCardLayout(n, dc);
    return static_cast<wxCoord>(layout.height);
}

void MyCardViewPanel::OnDrawBackground(wxDC& dc, const wxRect& rect, size_t WXUNUSED(n)) const {
    const bool isDark = GetMyAppInstance()->GetDarkMode();
    const wxColour panelBgColor = isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.SetBrush(wxBrush(panelBgColor));
    dc.DrawRectangle(rect);
}

void MyCardViewPanel::OnDrawItem(wxDC& dc, const wxRect& rect, size_t n) const {
    if (n >= m_currentCards.size()) {
        return;
    }

    const CardData& card = m_currentCards[n];
    const bool isDark = GetMyAppInstance()->GetDarkMode();

    const wxColour cardBgColor = isDark ? wxColour(DARK_BG_BASE) : *wxWHITE;
    const wxColour titleBgColor = isDark ? wxColour(DARK_BG_ACCENT_GREEN) : wxColour(LIGHT_BG_ACCENT_GREEN);
    const wxColour primaryTextColor = isDark ? wxColour(DARK_TEXT_PRIMARY) : *wxBLACK;
    const wxColour secondaryTextColor = isDark ? wxColour(DARK_TEXT_SECONDARY) : *wxBLACK;
    const wxColour borderColor = isDark ? wxColour(0x3E, 0x3E, 0x42) : wxColour(0xC0, 0xC0, 0xC0);

    const CardViewLayout::CardLayoutMetrics metrics = ComputeLayoutMetrics(dc);
    const CardViewLayout::CachedCardLayout& layout = GetOrComputeCardLayout(n, dc);

    wxRect cardRect = rect;
    cardRect.Deflate(metrics.outerMargin, metrics.outerMargin);
    if (cardRect.width <= 2 * metrics.borderWidth || cardRect.height <= 2 * metrics.borderWidth) {
        return;
    }

    wxRect innerRect = cardRect;
    innerRect.Deflate(metrics.borderWidth, metrics.borderWidth);

    // 1. Card background fill
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.SetBrush(wxBrush(cardBgColor));
    dc.DrawRectangle(innerRect);

    // 2. Title bar accent fill
    const int titleBarH = std::min(metrics.titleBarHeight, innerRect.height);
    const wxRect titleBarRect(innerRect.x, innerRect.y, innerRect.width, titleBarH);
    dc.SetBrush(wxBrush(titleBgColor));
    dc.DrawRectangle(titleBarRect);

    const wxFont normalFont = GetFont();
    wxFont titleFont = normalFont;
    titleFont.SetPointSize(titleFont.GetPointSize() + 5);
    titleFont.SetWeight(wxFONTWEIGHT_BOLD);

    auto measureWithCurrentFont = [&dc](std::string_view sv) -> int {
        if (sv.empty()) {
            return 0;
        }
        return dc.GetTextExtent(wxString::FromUTF8(sv.data(), sv.size())).GetWidth();
    };

    // 3. Title bar content (icon, bold title, info, date)
    {
        wxDCClipper titleClip(dc, titleBarRect);
        const int iconPad = FromDIP(2);
        const int sidePad = FromDIP(5);
        const int titleSpacer = FromDIP(40);

        int leftX = titleBarRect.x + iconPad;
        int rightX = titleBarRect.x + titleBarRect.width;

        // 3a. Folder or note icon
        const wxBitmapBundle& iconBundle = (card.type == 0) ? m_folderIcon : m_noteIcon;
        if (iconBundle.IsOk()) {
            const wxBitmap bmp = iconBundle.GetBitmapFor(const_cast<MyCardViewPanel*>(this));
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

        // 3b. Date label on the right (notes only, hidden for folders)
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

        // 3c. Bold title on the left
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

        // 3d. Info label between title and date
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

    // 4. Wrapped content preview
    const wxRect contentRect(
        innerRect.x + metrics.contentPadding,
        titleBarRect.y + titleBarRect.height + metrics.contentPadding,
        std::max(0, innerRect.width - 2 * metrics.contentPadding),
        std::max(0, innerRect.height - titleBarRect.height - 2 * metrics.contentPadding));

    if (contentRect.width > 0 && contentRect.height > 0 && !layout.wrappedLines.empty()) {
        wxDCClipper contentClip(dc, contentRect);
        dc.SetFont(normalFont);
        dc.SetTextForeground(primaryTextColor);
        int curY = contentRect.y;
        for (const std::string& line : layout.wrappedLines) {
            if (!line.empty()) {
                dc.DrawText(wxString::FromUTF8(line.data(), line.size()), contentRect.x, curY);
            }
            curY += metrics.lineHeight;
        }
    }

    // 5. Card border
    dc.SetBrush(*wxTRANSPARENT_BRUSH);
    dc.SetPen(wxPen(borderColor, metrics.borderWidth));
    dc.DrawRectangle(cardRect);
}

void MyCardViewPanel::LoadCards(const std::vector<CardData>& cards) {
    if (&cards != &m_currentCards) {
        m_currentCards = cards;
    }

    m_showEmptyMessage = m_currentCards.empty();
    if (!m_currentCards.empty()) {
        EnsureCardIcons();
    }

    m_layoutCache.Reset(m_currentCards.size(), GetClientSize().GetWidth());
    SetSelection(wxNOT_FOUND);
    SetItemCount(m_currentCards.size());
    if (!m_currentCards.empty()) {
        ScrollToRow(0);
    }
    RefreshAll();
}

void MyCardViewPanel::ShowEmptyMessage() {
    m_showEmptyMessage = true;
    Refresh();
}

void MyCardViewPanel::ClearView() {
    m_currentCards.clear();
    m_showEmptyMessage = false;
    m_layoutCache.Reset(0, GetClientSize().GetWidth());
    SetSelection(wxNOT_FOUND);
    SetItemCount(0);
    RefreshAll();
}

void MyCardViewPanel::ApplyTheme(bool isDark, bool reloadCards) {
    HWND hwndPanel = (HWND)GetHWND();
    if (hwndPanel) {
        ::SetWindowTheme(hwndPanel, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
        ::SendMessageW(hwndPanel, WM_THEMECHANGED, 0, 0);
    }
    const wxColour bgColor = isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
    SetBackgroundColour(bgColor);

    m_cachedIconColor.clear();
    if (reloadCards && !m_currentCards.empty()) {
        EnsureCardIcons();
    }
    Refresh();
}

void MyCardViewPanel::OnShowFolderContent(ShowFolderContentEvent& event){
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
    LoadCards(*cardList);
}

void MyCardViewPanel::OnSize(wxSizeEvent& event) {
    const int panelWidth = GetClientSize().GetWidth();
    if (m_layoutCache.OnPanelWidthChanged(panelWidth)) {
        if (!m_currentCards.empty()) {
            RefreshAll();
        }
    }
    event.Skip();
}

void MyCardViewPanel::OnDpiChanged(wxDPIChangedEvent& event) {
    m_layoutCache.InvalidateAll();
    if (!m_currentCards.empty()) {
        RefreshAll();
    } else {
        Refresh();
    }
    event.Skip();
}

void MyCardViewPanel::OnLeftDClick(wxMouseEvent& event) {
    const int hit = VirtualHitTest(event.GetPosition().y);
    if (hit != wxNOT_FOUND && static_cast<size_t>(hit) < m_currentCards.size()) {
        event.StopPropagation();
        wxCommandEvent customEvent(EVT_CARD_LEFT_DCLICK, GetId());
        customEvent.SetInt(m_currentCards[static_cast<size_t>(hit)].id);
        wxPostEvent(wxGetTopLevelParent(this), customEvent);
        return;
    }
    event.Skip();
}

void MyCardViewPanel::OnPaintEmpty(wxPaintEvent& event) {
    if (!m_showEmptyMessage || !m_currentCards.empty()) {
        event.Skip();
        return;
    }

    wxAutoBufferedPaintDC dc(this);
    const bool isDark = GetMyAppInstance()->GetDarkMode();
    const wxColour bgColor = isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
    const wxColour textColor = isDark ? ThemeColours::DarkTextSecondary : wxColour(128, 128, 128);

    const wxSize clientSize = GetClientSize();
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.SetBrush(wxBrush(bgColor));
    dc.DrawRectangle(0, 0, clientSize.x, clientSize.y);

    wxFont font = GetFont();
    font.SetStyle(wxFONTSTYLE_ITALIC);
    dc.SetFont(font);
    dc.SetTextForeground(textColor);

    const wxString emptyText(L"这里空空如也");
    const wxSize textSize = dc.GetTextExtent(emptyText);
    const int x = std::max(0, (clientSize.x - textSize.x) / 2);
    const int y = FromDIP(10);
    dc.DrawText(emptyText, x, y);
}
