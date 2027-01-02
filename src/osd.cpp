#include "osd.h"

#include <cwchar>
#include <algorithm>

namespace {

constexpr wchar_t kOsdClassName[] = L"TrayLT_OsdWindowClass";
constexpr UINT_PTR kTimerHold = 1;
constexpr UINT_PTR kTimerFade = 2;
constexpr ULONGLONG kFadeMs = 180;

template <typename T>
void SafeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

LucideIcon ToLucideIcon(OsdIcon icon) {
    switch (icon) {
        case OsdIcon::MicOn:            return LucideIcon::Mic;
        case OsdIcon::MicOff:           return LucideIcon::MicOff;
        case OsdIcon::TouchpadOn:       return LucideIcon::Touchpad;
        case OsdIcon::TouchpadOff:      return LucideIcon::TouchpadOff;
        case OsdIcon::FnLockOn:         return LucideIcon::Keyboard;
        case OsdIcon::FnLockOff:        return LucideIcon::KeyboardOff;
        case OsdIcon::WinKeyOn:         return LucideIcon::Lock;
        case OsdIcon::WinKeyOff:        return LucideIcon::LockOpen;
        case OsdIcon::CameraOn:         return LucideIcon::Camera;
        case OsdIcon::CameraOff:        return LucideIcon::CameraOff;
        case OsdIcon::PowerQuiet:
        case OsdIcon::PowerBalance:
        case OsdIcon::PowerPerformance:
        case OsdIcon::PowerExtreme:
        case OsdIcon::PowerCustom:      return LucideIcon::Gauge;
        case OsdIcon::CapsLockOn:
        case OsdIcon::CapsLockOff:      return LucideIcon::ArrowBigUpDash;
        case OsdIcon::NumLockOn:
        case OsdIcon::NumLockOff:       return LucideIcon::Hash;
        case OsdIcon::Battery:          return LucideIcon::BatteryCharging;
        case OsdIcon::NightCharge:      return LucideIcon::Moon;
        case OsdIcon::Usb:              return LucideIcon::Usb;
        case OsdIcon::InstantBoot:      return LucideIcon::Zap;
        case OsdIcon::FlipToStart:      return LucideIcon::Laptop;
        case OsdIcon::GpuMode:          return LucideIcon::Cpu;
        case OsdIcon::BacklightOff:     return LucideIcon::SunDim;
        case OsdIcon::BacklightLow:     return LucideIcon::SunMedium;
        case OsdIcon::BacklightHigh:    return LucideIcon::Sun;
        case OsdIcon::Warning:          return LucideIcon::TriangleAlert;
        default:                        return LucideIcon::Info;
    }
}

bool IsPowerIcon(OsdIcon icon, int& outLevelDots, UINT32& outAccentRgb) {
    switch (icon) {
        case OsdIcon::PowerQuiet:
            outLevelDots = 1;
            outAccentRgb = 0x38BDF8;
            return true;
        case OsdIcon::PowerBalance:
            outLevelDots = 2;
            outAccentRgb = 0xE4E4E7;
            return true;
        case OsdIcon::PowerPerformance:
            outLevelDots = 3;
            outAccentRgb = 0xEF4444;
            return true;
        case OsdIcon::PowerExtreme:
        case OsdIcon::PowerCustom:
            outLevelDots = 3;
            outAccentRgb = 0xA855F7;
            return true;
        default:
            return false;
    }
}

D2D1_COLOR_F MonochromeIconColor(OsdIcon icon) {
    switch (icon) {
        case OsdIcon::MicOff:
        case OsdIcon::TouchpadOff:
        case OsdIcon::FnLockOff:
        case OsdIcon::WinKeyOn:
        case OsdIcon::CameraOff:
        case OsdIcon::CapsLockOff:
        case OsdIcon::NumLockOff:
        case OsdIcon::BacklightOff:
            return D2D1::ColorF(0xA1A1AA);
        default:
            return D2D1::ColorF(0xF4F4F5);
    }
}

bool IsActiveOnOsd(OsdIcon icon) {
    switch (icon) {
        case OsdIcon::MicOff:
        case OsdIcon::TouchpadOff:
        case OsdIcon::FnLockOff:
        case OsdIcon::WinKeyOff:
        case OsdIcon::CameraOff:
        case OsdIcon::CapsLockOff:
        case OsdIcon::NumLockOff:
        case OsdIcon::BacklightOff:
        case OsdIcon::Warning:
            return false;
        default:
            return true;
    }
}

} // namespace

OsdPopup::~OsdPopup() {
    Shutdown();
}

bool OsdPopup::Init(HINSTANCE hInst) {
    if (hwnd_) return true;
    hInst_ = hInst;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst_;
    wc.lpszClassName = kOsdClassName;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kOsdClassName,
        L"TrayLT OSD",
        WS_POPUP,
        0, 0, 10, 10,
        nullptr, nullptr, hInst_, this);

    return hwnd_ != nullptr;
}

void OsdPopup::Shutdown() {
    if (hwnd_) {
        KillTimer(hwnd_, kTimerHold);
        KillTimer(hwnd_, kTimerFade);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    ReleaseD2D();
}

bool OsdPopup::EnsureD2D() {
    if (!d2dFactory_) {
        HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2dFactory_);
        if (FAILED(hr) || !d2dFactory_) return false;
    }
    if (!dcTarget_) {
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f,
            D2D1_RENDER_TARGET_USAGE_NONE,
            D2D1_FEATURE_LEVEL_DEFAULT);
        HRESULT hr = d2dFactory_->CreateDCRenderTarget(&props, &dcTarget_);
        if (FAILED(hr) || !dcTarget_) return false;
        dcTarget_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    }
    if (!dwFactory_) {
        HRESULT hr = DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(&dwFactory_));
        if (FAILED(hr) || !dwFactory_) return false;
    }
    if (!textFmt_) {
        HRESULT hr = dwFactory_->CreateTextFormat(
            L"Segoe UI",
            nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            13.5f,
            L"en-us",
            &textFmt_);
        if (FAILED(hr) || !textFmt_) return false;
        textFmt_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        textFmt_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    return true;
}

void OsdPopup::ReleaseD2D() {
    icons_.Release();
    SafeRelease(textFmt_);
    SafeRelease(dwFactory_);
    SafeRelease(dcTarget_);
    SafeRelease(d2dFactory_);
}

void OsdPopup::Show(OsdIcon icon, const wchar_t* text, int durationMs, OsdPosition position) {
    if (!hwnd_ || !text) return;

    curIcon_ = icon;
    wcsncpy_s(curText_, text, 127);
    curPos_ = position;
    holdDurationMs_ = (durationMs < 400) ? 400 : durationMs;

    KillTimer(hwnd_, kTimerHold);
    KillTimer(hwnd_, kTimerFade);
    fading_ = false;

    RenderAndPosition(255);
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetTimer(hwnd_, kTimerHold, static_cast<UINT>(holdDurationMs_), nullptr);
}

void OsdPopup::Hide() {
    if (!hwnd_) return;
    KillTimer(hwnd_, kTimerHold);
    KillTimer(hwnd_, kTimerFade);
    fading_ = false;
    ShowWindow(hwnd_, SW_HIDE);
}

LRESULT CALLBACK OsdPopup::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    OsdPopup* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<OsdPopup*>(cs->lpCreateParams);
        if (self) {
            self->hwnd_ = hwnd;
        }
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<OsdPopup*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->HandleMessage(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT OsdPopup::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_TIMER:
            if (wParam == kTimerHold) {
                KillTimer(hwnd, kTimerHold);
                fading_ = true;
                fadeStartTick_ = GetTickCount64();
                SetTimer(hwnd, kTimerFade, 16, nullptr);
            } else if (wParam == kTimerFade) {
                ULONGLONG elapsed = GetTickCount64() - fadeStartTick_;
                if (elapsed >= kFadeMs) {
                    Hide();
                } else {
                    float t = 1.0f - (static_cast<float>(elapsed) / static_cast<float>(kFadeMs));
                    BYTE alpha = static_cast<BYTE>(t * 255.0f);
                    RenderAndPosition(alpha);
                }
            }
            return 0;

        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void OsdPopup::RenderAndPosition(BYTE alpha) {
    if (!EnsureD2D()) return;

    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);

    UINT dpi = GetDpiForWindow(hwnd_);
    if (dpi == 0) dpi = 96;
    float scale = static_cast<float>(dpi) / 96.0f;
    RECT work = GetSafeMonitorWorkArea(hMon, scale, nullptr);

    float textWidthDip = 100.0f;
    IDWriteTextLayout* layout = nullptr;
    if (SUCCEEDED(dwFactory_->CreateTextLayout(
            curText_, static_cast<UINT32>(wcslen(curText_)), textFmt_,
            600.0f, 36.0f, &layout)) && layout) {
        DWRITE_TEXT_METRICS metrics{};
        if (SUCCEEDED(layout->GetMetrics(&metrics))) {
            textWidthDip = metrics.widthIncludingTrailingWhitespace;
        }
        layout->Release();
    }

    int powerDots = 0;
    UINT32 powerRgb = 0xF4F4F5;
    bool isPower = IsPowerIcon(curIcon_, powerDots, powerRgb);

    const float padLeft = isPower ? 18.0f : 14.0f;
    const float padRight = 16.0f;
    const float iconSize = 18.0f;
    const float gap = 10.0f;
    const float meterW = isPower ? 34.0f : 0.0f;
    const float minCardW = 204.0f;
    const float cardW = (std::max)(minCardW, padLeft + iconSize + gap + textWidthDip + meterW + padRight);
    const float cardH = 42.0f;
    const float margin = 4.0f;
    const float totalDipW = cardW + margin * 2.0f;
    const float totalDipH = cardH + margin * 2.0f;

    int pxW = static_cast<int>(totalDipW * scale + 0.5f);
    int pxH = static_cast<int>(totalDipH * scale + 0.5f);
    if (pxW < 10) pxW = 10;
    if (pxH < 10) pxH = 10;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = pxW;
    bmi.bmiHeader.biHeight = -pxH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC screenDc = GetDC(nullptr);
    HDC memDc = CreateCompatibleDC(screenDc);
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);

    if (!bmp || !memDc) {
        if (bmp) DeleteObject(bmp);
        if (memDc) DeleteDC(memDc);
        return;
    }

    HGDIOBJ oldBmp = SelectObject(memDc, bmp);

    RECT rcBind{ 0, 0, pxW, pxH };
    dcTarget_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
    if (SUCCEEDED(dcTarget_->BindDC(memDc, &rcBind))) {
        dcTarget_->BeginDraw();
        dcTarget_->Clear(D2D1::ColorF(0, 0.0f));

        D2D1_ROUNDED_RECT shadowRect = D2D1::RoundedRect(
            D2D1::RectF(margin, margin + 1.5f, margin + cardW, margin + cardH + 1.5f),
            10.0f, 10.0f);
        D2D1_ROUNDED_RECT cardRect = D2D1::RoundedRect(
            D2D1::RectF(margin, margin, margin + cardW, margin + cardH),
            10.0f, 10.0f);

        ID2D1SolidColorBrush* shadowBrush = nullptr;
        ID2D1SolidColorBrush* bgBrush = nullptr;
        ID2D1SolidColorBrush* borderBrush = nullptr;
        ID2D1SolidColorBrush* iconBrush = nullptr;
        ID2D1SolidColorBrush* textBrush = nullptr;
        ID2D1SolidColorBrush* dimDotBrush = nullptr;

        dcTarget_->CreateSolidColorBrush(D2D1::ColorF(0x000000, 0.45f), &shadowBrush);
        dcTarget_->CreateSolidColorBrush(D2D1::ColorF(0x0B0B0C, 0.95f), &bgBrush);
        dcTarget_->CreateSolidColorBrush(
            isPower ? D2D1::ColorF(powerRgb, 0.35f) : D2D1::ColorF(0x3F3F46, 0.95f),
            &borderBrush);
        dcTarget_->CreateSolidColorBrush(
            isPower ? D2D1::ColorF(powerRgb, 1.0f) : MonochromeIconColor(curIcon_),
            &iconBrush);
        dcTarget_->CreateSolidColorBrush(D2D1::ColorF(0xF4F4F5, 1.0f), &textBrush);
        dcTarget_->CreateSolidColorBrush(D2D1::ColorF(0x3F3F46, 0.9f), &dimDotBrush);

        if (shadowBrush) dcTarget_->FillRoundedRectangle(shadowRect, shadowBrush);
        if (bgBrush)     dcTarget_->FillRoundedRectangle(cardRect, bgBrush);

        if (!isPower && IsActiveOnOsd(curIcon_)) {
            D2D1_GRADIENT_STOP stops[3] = {
                { 0.0f,  D2D1::ColorF(0xB8B8C0, 0.22f) },
                { 0.65f, D2D1::ColorF(0xB8B8C0, 0.05f) },
                { 1.0f,  D2D1::ColorF(0xB8B8C0, 0.0f) }
            };
            ID2D1GradientStopCollection* stopCol = nullptr;
            if (SUCCEEDED(dcTarget_->CreateGradientStopCollection(stops, 3, &stopCol)) && stopCol) {
                ID2D1RadialGradientBrush* bottomGlow = nullptr;
                D2D1_POINT_2F center = D2D1::Point2F(margin + cardW * 0.5f, margin + cardH + 2.0f);
                if (SUCCEEDED(dcTarget_->CreateRadialGradientBrush(
                        D2D1::RadialGradientBrushProperties(center, D2D1::Point2F(0, 0), cardW * 0.46f, 16.0f),
                        stopCol, &bottomGlow)) && bottomGlow) {
                    ID2D1RoundedRectangleGeometry* clipGeom = nullptr;
                    if (SUCCEEDED(d2dFactory_->CreateRoundedRectangleGeometry(cardRect, &clipGeom)) && clipGeom) {
                        dcTarget_->FillGeometry(clipGeom, bottomGlow);
                        clipGeom->Release();
                    }
                    bottomGlow->Release();
                }
                stopCol->Release();
            }
        }

        float iconX = margin + padLeft;
        float iconY = margin + (cardH - iconSize) * 0.5f;

        if (isPower) {
            // Subtle ambient radial glow behind Power Mode gauge icon
            D2D1_GRADIENT_STOP stops[2] = {
                { 0.0f, D2D1::ColorF(powerRgb, 0.24f) },
                { 1.0f, D2D1::ColorF(powerRgb, 0.0f) }
            };
            ID2D1GradientStopCollection* stopCol = nullptr;
            if (SUCCEEDED(dcTarget_->CreateGradientStopCollection(stops, 2, &stopCol)) && stopCol) {
                ID2D1RadialGradientBrush* glowBrush = nullptr;
                D2D1_POINT_2F center = D2D1::Point2F(iconX + iconSize * 0.5f, margin + cardH * 0.5f);
                if (SUCCEEDED(dcTarget_->CreateRadialGradientBrush(
                        D2D1::RadialGradientBrushProperties(center, D2D1::Point2F(0, 0), 22.0f, 22.0f),
                        stopCol, &glowBrush)) && glowBrush) {
                    dcTarget_->FillEllipse(D2D1::Ellipse(center, 22.0f, 20.0f), glowBrush);
                    glowBrush->Release();
                }
                stopCol->Release();
            }

            // Sleek vertical accent pill on the left edge
            if (iconBrush) {
                D2D1_ROUNDED_RECT bar = D2D1::RoundedRect(
                    D2D1::RectF(margin + 5.0f, margin + 11.0f, margin + 7.5f, margin + cardH - 11.0f),
                    1.2f, 1.2f);
                dcTarget_->FillRoundedRectangle(bar, iconBrush);
            }
        }

        if (borderBrush) dcTarget_->DrawRoundedRectangle(cardRect, borderBrush, 1.0f);

        if (iconBrush) {
            icons_.Draw(d2dFactory_, dcTarget_, ToLucideIcon(curIcon_), iconX, iconY, iconSize, iconBrush, 1.7f);
        }

        if (textBrush) {
            D2D1_RECT_F textRect = D2D1::RectF(
                iconX + iconSize + gap,
                margin,
                margin + cardW - meterW - padRight * 0.5f,
                margin + cardH);
            dcTarget_->DrawTextW(curText_, static_cast<UINT32>(wcslen(curText_)), textFmt_, textRect, textBrush);
        }

        // Creative 3-dot thermal level meter on the right for Power Mode notifications
        if (isPower && iconBrush && dimDotBrush) {
            int litCount = (std::min)(powerDots, 3);
            float baseX = margin + cardW - padRight - 20.0f;
            float cy = margin + cardH * 0.5f;
            for (int d = 0; d < 3; ++d) {
                float cx = baseX + static_cast<float>(d) * 7.5f;
                bool lit = (d < litCount);
                dcTarget_->FillEllipse(
                    D2D1::Ellipse(D2D1::Point2F(cx, cy), lit ? 2.4f : 2.0f, lit ? 2.4f : 2.0f),
                    lit ? iconBrush : dimDotBrush);
            }
        }

        SafeRelease(shadowBrush);
        SafeRelease(bgBrush);
        SafeRelease(borderBrush);
        SafeRelease(iconBrush);
        SafeRelease(textBrush);
        SafeRelease(dimDotBrush);

        HRESULT hrEnd = dcTarget_->EndDraw();
        if (hrEnd == D2DERR_RECREATE_TARGET) {
            ReleaseD2D();
        }
    }

    int edgeMargin = static_cast<int>(18.0f * scale);
    int bottomMargin = static_cast<int>(38.0f * scale);
    int posX = work.left + ((work.right - work.left) - pxW) / 2;
    int posY = work.bottom - pxH - bottomMargin;

    switch (curPos_) {
        case OsdPosition::BottomRight:
            posX = work.right - pxW - edgeMargin;
            posY = work.bottom - pxH - bottomMargin;
            break;
        case OsdPosition::TopRight:
            posX = work.right - pxW - edgeMargin;
            posY = work.top + edgeMargin;
            break;
        case OsdPosition::TopCenter:
            posX = work.left + ((work.right - work.left) - pxW) / 2;
            posY = work.top + edgeMargin;
            break;
        case OsdPosition::BottomCenter:
        default:
            break;
    }

    POINT dstPt{ posX, posY };
    SIZE dstSz{ pxW, pxH };
    POINT srcPt{ 0, 0 };
    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = alpha;
    bf.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(hwnd_, nullptr, &dstPt, &dstSz, memDc, &srcPt, 0, &bf, ULW_ALPHA);

    SelectObject(memDc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDc);
}
