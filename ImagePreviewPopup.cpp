#include "pch.h"

#include "ImagePreviewPopup.h"
#include <algorithm>
#include <thread>

ImagePreviewPopup::ImagePreviewPopup(wxWindow* parent) : wxPopupWindow(parent, wxBORDER_SIMPLE) {
    wxConfigBase* config = wxConfigBase::Get();
    m_maxsize = config->ReadLong("Scintilla/ImagePreviewMaxSize", 500);
    if (m_maxsize < 50) m_maxsize = 50;
    m_bitmap = new wxStaticBitmap(this, wxID_ANY, wxNullBitmap);
    wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(m_bitmap, 1, wxEXPAND | wxALL, 0); // 图片周围留一点边距
    SetSizerAndFit(sizer);
    m_expiryTimer.SetOwner(this);
    Bind(wxEVT_TIMER, &ImagePreviewPopup::OnTimer, this);
    Bind(wxEVT_THREAD, &ImagePreviewPopup::OnImageLoaded, this);
}

ImagePreviewPopup::~ImagePreviewPopup() {
    m_expiryTimer.Stop();
    if (m_aliveGuard) {
        std::unique_lock<std::mutex> lock(m_aliveGuard->mtx);
        m_aliveGuard->alive = false;
        m_aliveGuard->cv.wait(lock, [&]() { return m_aliveGuard->inFlight == 0; });
    }
}

void ImagePreviewPopup::RequestImage(const wxString& filePath) {
    if (!wxFileExists(filePath)) return;
    m_targetPath = filePath;

    wxImage* cached = GetFromCache(filePath);
    if (cached && cached->IsOk() && cached->GetWidth() > 0) {
        _wxLogMessage(L"图片在缓存中: %s", filePath);
        m_bitmap->SetBitmap(wxBitmap(*cached));
        this->Layout();
        this->Fit();
        if (!this->IsShown()) this->Show();
        return;
    } else if (cached) {
        _wxLogMessage(L"缓存图片失效了: %s", filePath);
        auto it = m_cacheMap.find(filePath);
        if (it != m_cacheMap.end()) {
            m_cacheList.erase(it->second);
            m_cacheMap.erase(it);
        }
    }
    if (m_loadingPaths.count(filePath)) {
        _wxLogMessage(L"已经在请求缓存了，但尚未准备好: %s", filePath);
        return;
    }
    m_loadingPaths.insert(filePath);

    auto guard = m_aliveGuard;
    {
        std::lock_guard<std::mutex> lock(guard->mtx);
        if (!guard->alive) {
            m_loadingPaths.erase(filePath);
            return;
        }
        ++guard->inFlight;
    }
    int maxSize = m_maxsize;
    try {
        std::thread([this, guard, maxSize, filePath]() {
            wxImage image;
            wxThreadEvent* evt = nullptr;
            if (image.LoadFile(filePath)) {
                int w = image.GetWidth();
                int h = image.GetHeight();
                if (w > maxSize || h > maxSize) {
                    double scale = std::min((double)maxSize / w, (double)maxSize / h);
                    image.Rescale(wxMax(1, static_cast<int>(w * scale)), wxMax(1, static_cast<int>(h * scale)));
                }

                evt = new wxThreadEvent(wxEVT_THREAD, wxID_ANY);
                evt->SetPayload(image);
                evt->SetString(filePath);
            } else {
                evt = new wxThreadEvent(wxEVT_THREAD, wxID_ANY);
                evt->SetString(L"LOAD_FAILED:" + filePath);
            }
            std::lock_guard<std::mutex> lock(guard->mtx);
            if (guard->alive) {
                wxQueueEvent(this, evt);
            } else {
                delete evt;
            }
            if (--guard->inFlight == 0) {
                guard->cv.notify_all();
            }
        }).detach();
    } catch (...) {
        m_loadingPaths.erase(filePath);
        std::lock_guard<std::mutex> lock(guard->mtx);
        if (--guard->inFlight == 0) {
            guard->cv.notify_all();
        }
    }
}

void ImagePreviewPopup::OnImageLoaded(wxThreadEvent& event) {
    wxString loadedPath = event.GetString();
    if (loadedPath.StartsWith(L"LOAD_FAILED:")) {
        m_loadingPaths.erase(loadedPath.Mid(12));
        return;
    }
    m_loadingPaths.erase(loadedPath);

    wxImage img = event.GetPayload<wxImage>();

    if (img.IsOk()) {
        _wxLogMessage(L"图片读取完成并加入至缓存: %s", loadedPath);
        AddToCache(loadedPath, img);
    }
    if (img.IsOk() && loadedPath == m_targetPath && !m_targetPath.IsEmpty()) {
        wxBitmap bmp(img);
        m_bitmap->SetBitmap(bmp);
        this->Layout();
        this->Fit();
        if (!this->IsShown()) this->Show();
    }
}

void ImagePreviewPopup::AddToCache(const wxString& path, const wxImage& img) {
    if (!img.IsOk()) {
        _wxLogMessage(L"bitmap无效: %s", path);
        return;
    }

    auto it = m_cacheMap.find(path);
    if (it != m_cacheMap.end()) {
        m_cacheList.erase(it->second);
        m_cacheMap.erase(it);
    }

    if (m_cacheList.size() >= MAX_CACHE_SIZE) {
        m_cacheMap.erase(m_cacheList.back().path);
        m_cacheList.pop_back();
    }

    m_cacheList.push_front({ path, img });
    m_cacheMap[path] = m_cacheList.begin();

    m_expiryTimer.Start(expiryTime, wxTIMER_ONE_SHOT);
}

wxImage* ImagePreviewPopup::GetFromCache(const wxString& path) {
    if (m_cacheMap.count(path)) {
        auto it = m_cacheMap[path];
        if (it->bitmap.IsOk()) {
            m_cacheList.splice(m_cacheList.begin(), m_cacheList, it);
            return &m_cacheList.front().bitmap;
        } else {
            _wxLogMessage(L"图片缓存失效: %s", path);
            m_cacheMap.erase(path);
            m_cacheList.erase(it);
        }
    }
    return nullptr;
}
