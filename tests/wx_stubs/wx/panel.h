#pragma once

class wxWindow {
public:
    virtual ~wxWindow() = default;
};
class wxPanel : public wxWindow {};
class wxScrolledWindow : public wxWindow {};
class wxBoxSizer {};
class wxStaticBitmap {};
class wxStaticText {};
class wxBitmapBundle {};
