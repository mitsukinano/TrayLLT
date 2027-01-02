#pragma once

#include "config.h"
#include "lucide_icons.h"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <cstdint>

enum class OsdIcon : int {
    Info = 0,
    MicOn,
    MicOff,
    TouchpadOn,
    TouchpadOff,
    FnLockOn,
    FnLockOff,
    WinKeyOn,
    WinKeyOff,
    CameraOn,
    CameraOff,
    PowerQuiet,
    PowerBalance,
    PowerPerformance,
    PowerExtreme,
    PowerCustom,
    CapsLockOn,
    CapsLockOff,
    NumLockOn,
    NumLockOff,
    Battery,
    NightCharge,
    Usb,
    InstantBoot,
    FlipToStart,
    GpuMode,
    BacklightOff,
    BacklightLow,
    BacklightHigh,
    Warning,
};

class OsdPopup {
public:
    OsdPopup() = default;
    ~OsdPopup();

    OsdPopup(const OsdPopup&) = delete;
    OsdPopup& operator=(const OsdPopup&) = delete;

    bool Init(HINSTANCE hInst);
    void Shutdown();

    void Show(OsdIcon icon, const wchar_t* text, int durationMs, OsdPosition position);
    void Hide();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureD2D();
    void ReleaseD2D();
    void RenderAndPosition(BYTE alpha);

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;

    ID2D1Factory* d2dFactory_ = nullptr;
    ID2D1DCRenderTarget* dcTarget_ = nullptr;
    IDWriteFactory* dwFactory_ = nullptr;
    IDWriteTextFormat* textFmt_ = nullptr;
    LucideIconRenderer icons_;

    OsdIcon curIcon_ = OsdIcon::Info;
    wchar_t curText_[128] = {};
    OsdPosition curPos_ = OsdPosition::BottomCenter;
    int holdDurationMs_ = 1500;
    bool fading_ = false;
    ULONGLONG fadeStartTick_ = 0;
};
