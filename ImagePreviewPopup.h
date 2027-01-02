#pragma once
#include "pch.h"
#include <condition_variable>
#include <list>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>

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
    void OnTimer(wxTimerEvent& event) { CleanCache(); };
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
