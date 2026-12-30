#pragma once

#include <wx/string.h>
#include <wx/font.h>
#include <wx/fontutil.h> // 【修复：引入 MSW 平台特定头文件，确保 wxNativeFontInfo 完整定义】
#include <windows.h>      // 需要 LOGFONTW 定义
#include <dwrite.h>
#include <objbase.h>      // 需要 CoInitializeEx, CoUninitialize
#include <string>
#include <algorithm>      // 可能需要 std::min
#include <wx/log.h>

//由于一个已知的bug：wxFont只能使用字体显示名称作为Get/Set参数，而wxSTC使用字体英文名称作为参数
//因此，需要在这里将 wxFont 的本地化名称转换为 DirectWrite 获取的标准英文名称

// C++ 辅助宏和模板
// -------------------------------------------------------------------

// 简单的 COM 智能指针 (RAII)，用于自动释放 DirectWrite 接口
template <class T>
class ComPtr{
public:
    ComPtr(): ptr_(nullptr){}
    ComPtr(T* p): ptr_(p){ if (ptr_) ptr_->AddRef(); }
    ~ComPtr(){ if (ptr_) ptr_->Release(); }

    T* Get() const{ return ptr_; }
    T* operator->() const{ return ptr_; }
    T** operator&(){
        if (ptr_) ptr_->Release();
        ptr_ = nullptr;
        return &ptr_;
    }
    operator bool() const{ return ptr_ != nullptr; }

private:
    T* ptr_;
    ComPtr(const ComPtr&) = delete;
    void operator=(const ComPtr&) = delete;
};

// -------------------------------------------------------------------
// DirectWrite Factory RAII 管理器 (单例)
// -------------------------------------------------------------------

class DirectWriteFactoryRAII{
public:
    // 获取单例实例 (懒惰初始化)
    static IDWriteFactory* Get(){
        if (s_pDWriteFactory == nullptr){
            Initialize();
        }
        return s_pDWriteFactory;
    }

private:
    static IDWriteFactory* s_pDWriteFactory;
    static bool s_comInitialized;

    // 静态初始化函数
    static void Initialize(){
        if (!s_comInitialized){
            HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            // S_OK / S_FALSE / RPC_E_CHANGED_MODE 均表示当前线程已有可用 COM 环境，可安全创建 DWriteFactory
            if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE){
                s_comInitialized = true;
            } else {
                wxLogError(wxT("COM 初始化失败 (0x%X)。"), hr);
            }
        }

        if (s_comInitialized && s_pDWriteFactory == nullptr){
            HRESULT hr = DWriteCreateFactory(
                DWRITE_FACTORY_TYPE_SHARED,
                __uuidof(IDWriteFactory),
                (IUnknown**)&s_pDWriteFactory
            );
            if (FAILED(hr)){
                wxLogError(wxT("DirectWrite Factory 创建失败 (0x%X)。"), hr);
            }
        }
    }

    // 静态析构函数：仅释放 Factory，避免进程退出期在 wxWidgets OleUninitialize 之后误调 CoUninitialize
    struct Cleanup{
        ~Cleanup(){
            if (s_pDWriteFactory){
                s_pDWriteFactory->Release();
                s_pDWriteFactory = nullptr;
            }
        }
    };
    static Cleanup cleanup;

    DirectWriteFactoryRAII() = delete;
};

// C++17: 使用 inline 变量实现在头文件中的静态成员定义
inline IDWriteFactory* DirectWriteFactoryRAII::s_pDWriteFactory = nullptr;
inline bool DirectWriteFactoryRAII::s_comInitialized = false;
inline DirectWriteFactoryRAII::Cleanup DirectWriteFactoryRAII::cleanup;


// -------------------------------------------------------------------
// 核心接口：字体名称转换
// -------------------------------------------------------------------

/**
 * @brief 从 IDWriteFontFamily 提取标准英文（en-us）家族名称。
 */
inline wxString ExtractEnglishFamilyName(IDWriteFontFamily* pFontFamily) {
    if (pFontFamily == nullptr) {
        return wxEmptyString;
    }

    ComPtr<IDWriteLocalizedStrings> pFamilyNames;
    HRESULT hr = pFontFamily->GetFamilyNames(&pFamilyNames);
    if (FAILED(hr) || !pFamilyNames) {
        return wxEmptyString;
    }

    UINT32 nameIndex = 0;
    BOOL found = FALSE;
    hr = pFamilyNames->FindLocaleName(L"en-us", &nameIndex, &found);
    if (FAILED(hr) || !found) {
        nameIndex = 0;
    }

    UINT32 length = 0;
    hr = pFamilyNames->GetStringLength(nameIndex, &length);
    if (FAILED(hr) || length == 0) {
        return wxEmptyString;
    }

    std::wstring wsName(length, L'\0');
    hr = pFamilyNames->GetString(nameIndex, &wsName[0], length + 1);
    if (FAILED(hr)) {
        return wxEmptyString;
    }

    return wxString(wsName.c_str());
}

/**
 * @brief 通过 DirectWrite 获取给定 wxFont 对应的标准英文（en-us）字体家族名称。
 *        不回写 wxFont::SetFaceName，避免中文 Windows 下 GDI 字体枚举校验拒绝英文家族名。
 */
inline wxString GetEnglishFontFaceName(const wxFont& font) {
    if (!font.IsOk()) {
        return wxEmptyString;
    }

    wxString faceName = font.GetFaceName();
    if (faceName.IsEmpty() || faceName.IsAscii()) {
        return faceName;
    }

    IDWriteFactory* pFactory = DirectWriteFactoryRAII::Get();
    if (pFactory == nullptr) {
        return faceName;
    }

    ComPtr<IDWriteFontCollection> pFontCollection;
    HRESULT hr = pFactory->GetSystemFontCollection(&pFontCollection);
    if (SUCCEEDED(hr) && pFontCollection) {
        UINT32 index = 0;
        BOOL exists = FALSE;
        hr = pFontCollection->FindFamilyName(faceName.wc_str(), &index, &exists);
        if (SUCCEEDED(hr) && exists) {
            ComPtr<IDWriteFontFamily> pFontFamily;
            if (SUCCEEDED(pFontCollection->GetFontFamily(index, &pFontFamily)) && pFontFamily) {
                wxString englishName = ExtractEnglishFamilyName(pFontFamily.Get());
                if (!englishName.IsEmpty()) {
                    return englishName;
                }
            }
        }
    }

    // 针对 GDI 子族名（如 "微软雅黑 Light"、"思源黑体" 等）回退到 GDI-DWrite 互操作查询
    HFONT hFont = reinterpret_cast<HFONT>(font.GetHFONT());
    if (hFont != nullptr) {
        LOGFONTW lf{};
        if (::GetObjectW(hFont, sizeof(LOGFONTW), &lf) > 0) {
            ComPtr<IDWriteGdiInterop> pGdiInterop;
            if (SUCCEEDED(pFactory->GetGdiInterop(&pGdiInterop)) && pGdiInterop) {
                ComPtr<IDWriteFont> pDWriteFont;
                if (SUCCEEDED(pGdiInterop->CreateFontFromLOGFONT(&lf, &pDWriteFont)) && pDWriteFont) {
                    ComPtr<IDWriteFontFamily> pFontFamily;
                    if (SUCCEEDED(pDWriteFont->GetFontFamily(&pFontFamily)) && pFontFamily) {
                        wxString englishName = ExtractEnglishFamilyName(pFontFamily.Get());
                        if (!englishName.IsEmpty()) {
                            return englishName;
                        }
                    }
                }
            }
        }
    }

    return faceName;
}