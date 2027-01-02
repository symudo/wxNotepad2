#pragma once
#include "pch.h"
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#define HYPLNK_REGEX_FULL  "(?:(?:https?|ftp|file)://|www\\.|ftp\\.)(?:\\./|[^\\s/$.?#]).[^\\s]*"
inline constexpr const char* s_pUrlRegEx = HYPLNK_REGEX_FULL;
inline constexpr const char* s_pColorRegEx = "#([0-9a-fA-F]){8}|#([0-9a-fA-F]){6}";

class MainFrame;
class WikiLinkPopup;

struct OutlineItem;
struct OutlineRange {
    int position;   // 样式变化的起始字节位置
    int styleId;    // 样式 ID
};

class ImagePreviewPopup : public wxPopupWindow {
public:
    ImagePreviewPopup(wxWindow* parent);
    ~ImagePreviewPopup() override;
    void RequestImage(const wxString& filePath);
    void SetTarget(const wxString& filePath) { m_targetPath = filePath; }
    void ClearTarget() { m_targetPath = wxEmptyString; }
    int m_maxsize = 500;
private:
    struct AliveGuard {
        std::mutex mtx;
        std::condition_variable cv;
        bool alive = true;
        int inFlight = 0;
    };
    std::shared_ptr<AliveGuard> m_aliveGuard = std::make_shared<AliveGuard>();
    void OnTimer(wxTimerEvent&) { CleanCache(); }
    void OnImageLoaded(wxThreadEvent& event);

    wxStaticBitmap* m_bitmap;
    wxTimer m_expiryTimer;
    wxString m_targetPath;
    struct CacheItem {
        wxString path;
        wxImage bitmap;
    };
    std::set<wxString> m_loadingPaths;
    std::list<CacheItem> m_cacheList;
    std::unordered_map<wxString, std::list<CacheItem>::iterator> m_cacheMap;
    const size_t MAX_CACHE_SIZE = 20;
    const int expiryTime = 30 * 60 * 1000; // 30分钟超时
    void AddToCache(const wxString& path, const wxImage& img);
    wxImage* GetFromCache(const wxString& path);
    void CleanCache() {
        m_cacheMap.clear();
        m_cacheList.clear();
    };
};

class MySTC : public wxStyledTextCtrl {
public:
    bool m_styleModified = false;//标识样式的更改

    MySTC(wxWindow* parent, MainFrame* mainFrame, wxWindowID id);
    ~MySTC();
    class ScopedBatchEdit {
    public:
        explicit ScopedBatchEdit(MySTC* stc) : m_stc(stc) {
            if (m_stc) {
                m_stc->BeginBatchEdit();
            }
        }
        ~ScopedBatchEdit() {
            if (m_stc) {
                m_stc->EndBatchEdit();
            }
        }
        ScopedBatchEdit(const ScopedBatchEdit&) = delete;
        ScopedBatchEdit& operator=(const ScopedBatchEdit&) = delete;
        ScopedBatchEdit(ScopedBatchEdit&&) = delete;
        ScopedBatchEdit& operator=(ScopedBatchEdit&&) = delete;
    private:
        MySTC* m_stc = nullptr;
    };
    uint64_t GetDocumentRevision() const { return m_docRevision; }
    bool HasCustomStyle() const { return m_hasCustomStyle; }
    void LoadContent(wxString& content, int state, std::vector<uint32_t>& styles);
    void GetStyleData(std::vector<uint32_t>& styles);
    void SetStyleData(std::vector<uint32_t>& styles);
    void InitHotLinks();
    void RemoveEmptyLines();
    void TrimLines();
    void CollapseEmptyLines();
    void JoinLines();
    void SwitchLine(bool);
    void InsertDateTime(int);
    void InsertSerials(wxArrayString& serials);

    void GetOutlineStyle(std::vector<OutlineItem>& items);
    void SetStyleForSelected(wxCommandEvent& event);
    //使用这三个函数来设置所有样式的同步修改
    void ChangeAllStyleFont(int pointSize, const wxString& faceName);
    void ChangeAllStyleBackground(const wxColour& color);
    void ChangeAllStyleForeground(const wxColour& color);
    void ChangeEditorFont(const wxFont& rawFont);
    void UpdateLineNumberMarginWidth(bool force = false);
    void ApplyTheme(bool isDark);
    void HideWikiLinkPopup();
    bool ApplyWikiLinkRenameInPlace(const wxString& oldTitle, const wxString& newTitle);

    void SetPreviewPicLength(int length) { m_imagePreview->m_maxsize = length; }
    enum STYLE_TYPE {
        STYLE_BOLD = 40,
        STYLE_ITALICGREY,
        STYLE_RED,
        STYLE_BLUE,
        STYLE_YELLOW_BG,
        STYLE_PINK_BG,
        STYLE_LIGHTBLUE_BG,
        STYLE_TITLE,
        STYLE_LEVEL1,
        STYLE_LEVEL2,
    };
private:
    enum INDICATOR_TYPE {
        INDIC_URL_HIGHLIGHT = 8,
        INDIC_URL_UNDERLINE,
        //INDIC_COLOR_UNDERLINE,
        INDIC_COLOR_FULLBOX,
        INDIC_COLOR_TEXTFORE,
        INDIC_MATCHES_HIGHLIGHT,
        INDIC_NOTELINK_HIGHLIGHT,
        INDIC_NOTELINK_UNDERLINE,
        //INDIC_ALARM_MATCH,//显示生效中、过期等状态
        //INDIC_LINK_MATCH,
    };

    struct CustomLinkData {
        int id;
        wxString name;
        wxString command;
    };
    // 悬停预览窗口实例
    ImagePreviewPopup* m_imagePreview = nullptr;
    WikiLinkPopup* m_wikiLinkPopup = nullptr;
    bool m_wikiLinkUpdatePending = false;

    // 跟踪上一个悬停的位置，避免重复处理
    int m_lastHoverPos = -1;

    CustomLinkData m_customLinks[5] = { 0 };

    bool m_updatingIndicators = false;
    bool m_updatingCustomFolding = false;
    bool m_hasCustomFolding = false;
    bool m_isInitializing = true;
    bool m_hasCustomStyle = false;
    bool m_updateUiBound = false;
    int m_lastLineDigits = 0;
    uint64_t m_docRevision = 0;
    int m_batchEditDepth = 0;
    bool m_batchTextModified = false;
    bool m_batchUiUpdatePending = false;
    bool m_suppressNextBatchUpdateUi = false;
    uint64_t m_lastBatchUiRevision = 0;
    int m_lastBatchUiSelStart = -1;
    int m_lastBatchUiSelEnd = -1;
    wxTimer* m_updatingTimer;
    //int m_currentType = 0;
    MainFrame* m_mainFrame;
    OnigRegex s_urlRegex;
    OnigRegex s_colorRegex;
    //OnigRegex s_ALARMRegex;
    //OnigRegex s_LINKRegex;
    struct HeaderInfo { int line; int depth; };
    std::vector<HeaderInfo> m_headerStack;
    std::vector<int> m_pendingEmptyLines;

    void initBind();
    void initBind2();
    void OnStcUpdateUI(wxStyledTextEvent& event);
    void OnStcZoom(wxStyledTextEvent& event);
    void OnStcModified(wxStyledTextEvent& event);
    void OnStcPainted(wxStyledTextEvent& event);
    void OnStcDwellStart(wxStyledTextEvent& event);
    //void OnStcDwellEnd(wxStyledTextEvent& event);
    void OnStcIndicatorReleased(wxStyledTextEvent& event);
    void OnStcCharAdded(wxStyledTextEvent& event);
    void OnMarginClicked(wxStyledTextEvent& event);
    void OnSizeNew(wxSizeEvent& event);
    void OnContextMenu(wxCommandEvent& event);
    void CustomLink(wxCommandEvent& event);
    void OnMouseMotion(wxMouseEvent& event);
    void OnMouseLeave(wxMouseEvent& event);
    void OnKeyDown2(wxKeyEvent& event);
    void OnKeyUp(wxKeyEvent& event);
    void OnKillFocus(wxFocusEvent& event);
    void OnUpdatingTimer(wxTimerEvent& event);
    // 核心功能函数
    void InitRegExprAndIndicators();
    void InitStyles();
    void UpdateUrlIndicators();
    void UpdateNoteLinkIndicators();
    void UpdateColorIndicators();
    void UpdateCustomFolding();
    //void SetLineFoldLevel(int line, int level);
    void UpdateMatchesIndicator();
    void ShowImagePreview(int x, int y, const wxString& url);
    void UpdateWikiLinkPopup(bool forceRefreshEntries = false);
    void ScheduleWikiLinkPopupUpdate();
    void AcceptWikiLinkSelection(const wxString& noteTitle);
    //所有的可视范围内更新indicator都在同样的事件处理函数中调用。
    void UpdateRegionIndicators();
    //void UpdateExtensionIndicators(int);//根据节点类型专用的指示器
    void SetInitializingState(bool isInitializing) { m_isInitializing = isInitializing; };
    //bool IsMouseInLineText(wxPoint pt, int pos);
    void ApplyStyle(int pos, int style, int length);
    void UpdateSubStylesFont(const wxFont& contentFont, const wxString& englishFaceName);
    void MarkCurrentNoteModified();
    void BeginBatchEdit();
    void EndBatchEdit();
    void UpdateStatusBarInfo();
    void FindOutlineRanges(std::vector<OutlineRange>& ranges);
    void ExtractOutlineItems(const std::vector<OutlineRange>& ranges, std::vector<OutlineItem>& items);
};

class CompositeDropTarget : public wxDropTarget {
public:
    CompositeDropTarget(MySTC* stc);
    virtual bool OnDrop(wxCoord x, wxCoord y) override;
    virtual wxDragResult OnData(wxCoord x, wxCoord y, wxDragResult defResult) override;
private:
    MySTC* m_stc;
};


