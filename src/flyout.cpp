#include "flyout.h"

#include <dwmapi.h>
#include <windowsx.h>
#include <cwchar>
#include <algorithm>

namespace {

constexpr wchar_t kFlyoutClassName[] = L"TrayLLT_FlyoutWindowClass";

constexpr float kFlyoutWidthDip   = 312.0f;
constexpr float kPadDip           = 10.0f;
constexpr float kGapDip           = 6.0f;
constexpr float kHeaderHeightDip  = 28.0f;
constexpr float kQuickTileHDip    = 54.0f;
constexpr float kBentoTileHDip    = 48.0f;
constexpr float kDropdownItemDip  = 28.0f;

template <typename T>
void SafeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

void ApplyDwmDarkAndRounding(HWND hwnd) {
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    DWORD cornerPref = 2 /*DWMWCP_ROUND*/;
    DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &cornerPref, sizeof(cornerPref));
    COLORREF border = RGB(38, 38, 42);
    DwmSetWindowAttribute(hwnd, 34 /*DWMWA_BORDER_COLOR*/, &border, sizeof(border));
}

bool PointInRectF(float x, float y, const D2D1_RECT_F& r) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

} // namespace

FlyoutWindow::~FlyoutWindow() {
    Shutdown();
}

bool FlyoutWindow::Init(HINSTANCE hInst, const FlyoutCallbacks& cb) {
    if (hwnd_) return true;
    hInst_ = hInst;
    cb_ = cb;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kFlyoutClassName;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kFlyoutClassName,
        L"TrayLLT",
        WS_POPUP,
        0, 0, 312, 320,
        nullptr, nullptr, hInst_, this);

    if (!hwnd_) return false;
    ApplyDwmDarkAndRounding(hwnd_);
    return true;
}

void FlyoutWindow::Shutdown() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    ReleaseD2D();
}

void FlyoutWindow::SetHardwareContext(const MachineSummary& machine, const FeatureCapabilities& caps) {
    machine_ = machine;
    caps_ = caps;
    RebuildLayout();
}

void FlyoutWindow::UpdateState(const FeatureSnapshot& snap, const AppConfig& cfg, bool smartFnOverridden, bool driverOk) {
    snap_ = snap;
    cfg_ = cfg;
    smartFnOverridden_ = smartFnOverridden;
    driverOk_ = driverOk;
    if (hwnd_ && IsWindowVisible(hwnd_)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void FlyoutWindow::RebuildLayout() {
    tileCount_ = 0;

    // Row 1: Quick toggles across 1 horizontal bento strip (up to 4 columns)
    struct ItemDef { FlyoutRowId id; const wchar_t* label; bool selector; };
    ItemDef quickItems[4]{};
    int quickCount = 0;
    auto addQ = [&](FlyoutRowId id, const wchar_t* label) {
        if (quickCount < 4) quickItems[quickCount++] = { id, label, false };
    };
    if (caps_.microphone)                         addQ(FlyoutRowId::Microphone, L"Mic");
    if (caps_.touchpad != TouchpadBackend::None)  addQ(FlyoutRowId::TouchpadLock, L"Touchpad");
    if (caps_.fnLock)                             addQ(FlyoutRowId::FnLock, L"Fn Lock");
    if (caps_.winKeyLock)                         addQ(FlyoutRowId::WinKeyLock, L"Win Key");

    float curY = kPadDip + kHeaderHeightDip + 8.0f;
    float innerW = kFlyoutWidthDip - kPadDip * 2.0f;

    if (quickCount > 0) {
        float colW = (innerW - kGapDip * static_cast<float>(quickCount - 1)) / static_cast<float>(quickCount);
        for (int i = 0; i < quickCount; ++i) {
            float x = kPadDip + static_cast<float>(i) * (colW + kGapDip);
            tiles_[tileCount_++] = BentoTile{
                quickItems[i].id, quickItems[i].label, false, true,
                D2D1::RectF(x, curY, x + colW, curY + kQuickTileHDip)
            };
        }
        curY += kQuickTileHDip + kGapDip;
    }

    // Remaining mode selectors & hardware toggles in a 2-column Bento Grid
    ItemDef gridItems[10]{};
    int gridCount = 0;
    auto addG = [&](FlyoutRowId id, const wchar_t* label, bool selector) {
        if (gridCount < 10) gridItems[gridCount++] = { id, label, selector };
    };
    if (caps_.powerMode)                               addG(FlyoutRowId::PowerMode, L"POWER", true);
    if (caps_.IsGpuModeSupported())                    addG(FlyoutRowId::GpuWorkingMode, L"GPU MODE", true);
    if (caps_.batteryMode)                             addG(FlyoutRowId::BatteryMode, L"BATTERY", true);
    if (caps_.alwaysOnUsb)                             addG(FlyoutRowId::AlwaysOnUsb, L"ALWAYS USB", true);
    if (caps_.instantBoot != InstantBootBackend::None) addG(FlyoutRowId::InstantBoot, L"INSTANT BOOT", true);
    if (caps_.nightCharge)                             addG(FlyoutRowId::NightCharge, L"NIGHT CHARGE", false);
    if (caps_.flipToStart != FlipToStartBackend::None) addG(FlyoutRowId::FlipToStart, L"FLIP TO START", false);
    if (caps_.fnLock)                                  addG(FlyoutRowId::SmartFnLock, L"SMART FN", false);

    float halfW = (innerW - kGapDip) * 0.5f;
    for (int i = 0; i < gridCount; ) {
        bool singleSpan = (i == gridCount - 1);
        if (singleSpan) {
            tiles_[tileCount_++] = BentoTile{
                gridItems[i].id, gridItems[i].label, gridItems[i].selector, false,
                D2D1::RectF(kPadDip, curY, kPadDip + innerW, curY + kBentoTileHDip)
            };
            i += 1;
        } else {
            tiles_[tileCount_++] = BentoTile{
                gridItems[i].id, gridItems[i].label, gridItems[i].selector, false,
                D2D1::RectF(kPadDip, curY, kPadDip + halfW, curY + kBentoTileHDip)
            };
            tiles_[tileCount_++] = BentoTile{
                gridItems[i + 1].id, gridItems[i + 1].label, gridItems[i + 1].selector, false,
                D2D1::RectF(kPadDip + halfW + kGapDip, curY, kPadDip + innerW, curY + kBentoTileHDip)
            };
            i += 2;
        }
        curY += kBentoTileHDip + kGapDip;
    }

    if (gridCount > 0 || quickCount > 0) {
        curY -= kGapDip;
    }
    contentHeightDip_ = curY + kPadDip;
}

void FlyoutWindow::PositionNearTray(POINT anchorScreenPt) {
    if (!hwnd_) return;

    HMONITOR hMon = MonitorFromPoint(anchorScreenPt, MONITOR_DEFAULTTOPRIMARY);

    UINT dpi = GetDpiForWindow(hwnd_);
    if (dpi == 0) dpi = 96;
    float scale = static_cast<float>(dpi) / 96.0f;

    int pxW = static_cast<int>(kFlyoutWidthDip * scale + 0.5f);
    int pxH = static_cast<int>(contentHeightDip_ * scale + 0.5f);
    int margin = static_cast<int>(12.0f * scale);

    RECT work = GetSafeMonitorWorkArea(hMon, scale, &anchorScreenPt);
    int maxH = (work.bottom - work.top) - margin * 2;
    if (pxH > maxH && maxH > 120) pxH = maxH;

    int x = anchorScreenPt.x - pxW / 2;
    if (x + pxW > work.right - margin) x = work.right - pxW - margin;
    if (x < work.left + margin) x = work.left + margin;

    int y = work.bottom - pxH - margin;
    if (anchorScreenPt.y < (work.top + work.bottom) / 2) {
        y = work.top + margin;
    }

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, pxW, pxH, SWP_NOACTIVATE);
    if (rt_) {
        rt_->Resize(D2D1::SizeU(static_cast<UINT32>(pxW), static_cast<UINT32>(pxH)));
    }
}

void FlyoutWindow::ShowAtTray(POINT anchorScreenPt, bool bypassDebounce) {
    if (!hwnd_) return;

    if (!bypassDebounce && !IsVisible() && lastDeactivateTick_ != 0 &&
        (GetTickCount64() - lastDeactivateTick_) < 180) {
        return;
    }

    dropdown_.open = false;
    dropdown_.tileIndex = -1;
    hoverTile_ = -1;
    hoverSettings_ = false;

    PositionNearTray(anchorScreenPt);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void FlyoutWindow::Hide() {
    if (!hwnd_) return;
    dropdown_.open = false;
    dropdown_.tileIndex = -1;
    ShowWindow(hwnd_, SW_HIDE);
}

bool FlyoutWindow::IsVisible() const {
    return hwnd_ && IsWindowVisible(hwnd_);
}

LRESULT CALLBACK FlyoutWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    FlyoutWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<FlyoutWindow*>(cs->lpCreateParams);
        if (self) {
            self->hwnd_ = hwnd;
        }
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<FlyoutWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->HandleMessage(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT FlyoutWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            Render();
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_MOUSEMOVE:
            OnMouseMovePx(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            hoverTile_ = -1;
            hoverSettings_ = false;
            dropdown_.hoverItem = -1;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_LBUTTONUP:
            OnLButtonUpPx(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                if (dropdown_.open) {
                    dropdown_.open = false;
                    dropdown_.tileIndex = -1;
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else {
                    Hide();
                }
            }
            return 0;

        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) {
                lastDeactivateTick_ = GetTickCount64();
                Hide();
            }
            return 0;

        case WM_DPICHANGED: {
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            if (rt_) {
                UINT dpi = HIWORD(wParam);
                rt_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
                RECT rc{};
                GetClientRect(hwnd, &rc);
                rt_->Resize(D2D1::SizeU(static_cast<UINT32>(rc.right), static_cast<UINT32>(rc.bottom)));
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool FlyoutWindow::EnsureD2D() {
    if (!d2dFactory_) {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2dFactory_)) || !d2dFactory_) {
            return false;
        }
    }
    if (!rt_) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        UINT w = static_cast<UINT>((std::max)(1L, rc.right - rc.left));
        UINT h = static_cast<UINT>((std::max)(1L, rc.bottom - rc.top));
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties();
        D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
            hwnd_, D2D1::SizeU(w, h), D2D1_PRESENT_OPTIONS_NONE);
        if (FAILED(d2dFactory_->CreateHwndRenderTarget(rtProps, hwndProps, &rt_)) || !rt_) {
            return false;
        }
        UINT dpi = GetDpiForWindow(hwnd_);
        if (dpi == 0) dpi = 96;
        rt_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
    }
    if (!dwFactory_) {
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(&dwFactory_))) || !dwFactory_) {
            return false;
        }
    }
    auto makeFmt = [&](IDWriteTextFormat*& fmt, float size, DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT align) {
        if (fmt) return true;
        if (FAILED(dwFactory_->CreateTextFormat(L"Segoe UI", nullptr, weight,
                                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                                size, L"en-us", &fmt)) || !fmt) {
            return false;
        }
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        fmt->SetTextAlignment(align);
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        return true;
    };

    return makeFmt(titleFmt_, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING) &&
           makeFmt(subFmt_,   11.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING) &&
           makeFmt(labelFmt_,  9.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING) &&
           makeFmt(valueFmt_, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING) &&
           makeFmt(quickFmt_, 10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
}

void FlyoutWindow::ReleaseD2D() {
    icons_.Release();
    SafeRelease(titleFmt_);
    SafeRelease(subFmt_);
    SafeRelease(labelFmt_);
    SafeRelease(valueFmt_);
    SafeRelease(quickFmt_);
    SafeRelease(dwFactory_);
    SafeRelease(rt_);
    SafeRelease(d2dFactory_);
}

D2D1_RECT_F FlyoutWindow::SettingsBtnRectDip() const {
    return D2D1::RectF(kFlyoutWidthDip - kPadDip - 26.0f, kPadDip + 1.0f,
                       kFlyoutWidthDip - kPadDip, kPadDip + 27.0f);
}

int FlyoutWindow::HitTestTileDip(float xDip, float yDip) const {
    for (int i = 0; i < tileCount_; ++i) {
        if (PointInRectF(xDip, yDip, tiles_[i].rect)) {
            return i;
        }
    }
    return -1;
}

int FlyoutWindow::HitTestDropdownItemDip(float xDip, float yDip) const {
    if (!dropdown_.open || !PointInRectF(xDip, yDip, dropdown_.boxRect)) return -1;
    float relY = yDip - (dropdown_.boxRect.top + 4.0f);
    int idx = static_cast<int>(relY / kDropdownItemDip);
    if (idx < 0 || idx >= dropdown_.itemCount) return -1;
    return idx;
}

void FlyoutWindow::PopulateDropdownForTile(int tileIndex) {
    dropdown_ = DropdownMenuLayout{};
    if (tileIndex < 0 || tileIndex >= tileCount_) return;

    const BentoTile& t = tiles_[tileIndex];
    if (!t.isSelector) return;

    dropdown_.open = true;
    dropdown_.tileIndex = tileIndex;

    switch (t.id) {
        case FlyoutRowId::PowerMode:
            for (int i = 0; i < caps_.powerModeCount && i < 5; ++i) {
                PowerModeState m = caps_.powerModes[i];
                dropdown_.labels[dropdown_.itemCount] = FeatureManager::PowerModeLabel(m);
                dropdown_.optionValues[dropdown_.itemCount] = static_cast<int>(m);
                if (snap_.powerModeKnown && snap_.powerMode == m) dropdown_.selectedItem = dropdown_.itemCount;
                dropdown_.itemCount++;
            }
            break;

        case FlyoutRowId::BatteryMode: {
            const BatteryModeState all[3] = {
                BatteryModeState::Conservation, BatteryModeState::Normal, BatteryModeState::RapidCharge
            };
            for (int i = 0; i < 3; ++i) {
                dropdown_.labels[i] = FeatureManager::BatteryModeLabel(all[i]);
                dropdown_.optionValues[i] = static_cast<int>(all[i]);
                if (snap_.batteryMode == all[i]) dropdown_.selectedItem = i;
            }
            dropdown_.itemCount = 3;
            break;
        }

        case FlyoutRowId::AlwaysOnUsb: {
            const AlwaysOnUsbState all[3] = {
                AlwaysOnUsbState::Off, AlwaysOnUsbState::OnWhenSleeping, AlwaysOnUsbState::OnAlways
            };
            for (int i = 0; i < 3; ++i) {
                dropdown_.labels[i] = FeatureManager::AlwaysOnUsbLabel(all[i]);
                dropdown_.optionValues[i] = static_cast<int>(all[i]);
                if (snap_.alwaysOnUsb == all[i]) dropdown_.selectedItem = i;
            }
            dropdown_.itemCount = 3;
            break;
        }

        case FlyoutRowId::InstantBoot: {
            const InstantBootState all[4] = {
                InstantBootState::Off, InstantBootState::AcAdapter,
                InstantBootState::UsbPowerDelivery, InstantBootState::AcAndUsbPowerDelivery
            };
            for (int i = 0; i < 4; ++i) {
                dropdown_.labels[i] = FeatureManager::InstantBootLabel(all[i]);
                dropdown_.optionValues[i] = static_cast<int>(all[i]);
                if (snap_.instantBoot == all[i]) dropdown_.selectedItem = i;
            }
            dropdown_.itemCount = 4;
            break;
        }

        case FlyoutRowId::GpuWorkingMode:
            for (int i = 0; i < caps_.gpuModeCount && i < 5; ++i) {
                GpuWorkingModeState m = caps_.gpuModes[i];
                dropdown_.labels[dropdown_.itemCount] = FeatureManager::GpuModeLabel(m);
                dropdown_.optionValues[dropdown_.itemCount] = static_cast<int>(m);
                if (snap_.gpuMode == m) dropdown_.selectedItem = dropdown_.itemCount;
                dropdown_.itemCount++;
            }
            break;

        default:
            dropdown_.open = false;
            return;
    }

    float tileW = t.rect.right - t.rect.left;
    float boxW = (std::max)(142.0f, tileW);
    float boxH = static_cast<float>(dropdown_.itemCount) * kDropdownItemDip + 8.0f;

    float boxLeft = t.rect.left;
    if (boxLeft + boxW > kFlyoutWidthDip - kPadDip) {
        boxLeft = kFlyoutWidthDip - kPadDip - boxW;
    }
    float boxTop = t.rect.bottom + 4.0f;
    if (boxTop + boxH > contentHeightDip_ - kPadDip) {
        boxTop = (std::max)(kPadDip, t.rect.top - boxH - 4.0f);
    }
    dropdown_.boxRect = D2D1::RectF(boxLeft, boxTop, boxLeft + boxW, boxTop + boxH);
}

void FlyoutWindow::TileDisplayInfo(const BentoTile& t, LucideIcon& outIcon, bool& outActive, const wchar_t*& outValue) const {
    outActive = false;
    outValue = L"";
    switch (t.id) {
        case FlyoutRowId::Microphone:
            outActive = snap_.micOn;
            outIcon = snap_.micOn ? LucideIcon::Mic : LucideIcon::MicOff;
            break;
        case FlyoutRowId::TouchpadLock:
            outActive = snap_.touchpadLocked;
            outIcon = snap_.touchpadLocked ? LucideIcon::TouchpadOff : LucideIcon::Touchpad;
            break;
        case FlyoutRowId::FnLock:
            outActive = snap_.fnLockOn;
            outIcon = snap_.fnLockOn ? LucideIcon::Keyboard : LucideIcon::KeyboardOff;
            break;
        case FlyoutRowId::WinKeyLock:
            outActive = snap_.winKeyLocked;
            outIcon = snap_.winKeyLocked ? LucideIcon::Lock : LucideIcon::LockOpen;
            break;
        case FlyoutRowId::PowerMode:
            outIcon = LucideIcon::Gauge;
            outValue = snap_.powerModeKnown ? FeatureManager::PowerModeLabel(snap_.powerMode) : L"Unknown";
            break;
        case FlyoutRowId::GpuWorkingMode:
            outIcon = LucideIcon::Cpu;
            outValue = FeatureManager::GpuModeLabel(snap_.gpuMode);
            break;
        case FlyoutRowId::BatteryMode:
            outIcon = LucideIcon::BatteryCharging;
            outValue = FeatureManager::BatteryModeLabel(snap_.batteryMode);
            break;
        case FlyoutRowId::AlwaysOnUsb:
            outIcon = LucideIcon::Usb;
            outValue = FeatureManager::AlwaysOnUsbLabel(snap_.alwaysOnUsb);
            break;
        case FlyoutRowId::InstantBoot:
            outIcon = LucideIcon::Zap;
            outValue = FeatureManager::InstantBootLabel(snap_.instantBoot);
            break;
        case FlyoutRowId::NightCharge:
            outActive = snap_.nightChargeOn;
            outIcon = LucideIcon::Moon;
            outValue = snap_.nightChargeOn ? L"On" : L"Off";
            break;
        case FlyoutRowId::FlipToStart:
            outActive = snap_.flipToStartOn;
            outIcon = LucideIcon::Laptop;
            outValue = snap_.flipToStartOn ? L"On" : L"Off";
            break;
        case FlyoutRowId::SmartFnLock:
            outActive = cfg_.smartFnEnabled;
            outIcon = LucideIcon::Command;
            outValue = cfg_.smartFnEnabled ? (smartFnOverridden_ ? L"Hold Off" : L"On") : L"Off";
            break;
    }
}

void FlyoutWindow::OnMouseMovePx(int xPx, int yPx) {
    if (!trackingMouse_) {
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd_;
        TrackMouseEvent(&tme);
        trackingMouse_ = true;
    }

    UINT dpi = GetDpiForWindow(hwnd_);
    if (dpi == 0) dpi = 96;
    float scale = static_cast<float>(dpi) / 96.0f;
    float xDip = static_cast<float>(xPx) / scale;
    float yDip = static_cast<float>(yPx) / scale;

    bool changed = false;
    if (dropdown_.open) {
        int newDropHover = HitTestDropdownItemDip(xDip, yDip);
        if (newDropHover != dropdown_.hoverItem) {
            dropdown_.hoverItem = newDropHover;
            changed = true;
        }
    }

    bool newHoverSet = PointInRectF(xDip, yDip, SettingsBtnRectDip());
    int newHoverTile = (dropdown_.open && PointInRectF(xDip, yDip, dropdown_.boxRect))
        ? -1
        : HitTestTileDip(xDip, yDip);

    if (newHoverSet != hoverSettings_ || newHoverTile != hoverTile_) {
        hoverSettings_ = newHoverSet;
        hoverTile_ = newHoverTile;
        changed = true;
    }

    if (changed) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void FlyoutWindow::OnLButtonUpPx(int xPx, int yPx) {
    UINT dpi = GetDpiForWindow(hwnd_);
    if (dpi == 0) dpi = 96;
    float scale = static_cast<float>(dpi) / 96.0f;
    float xDip = static_cast<float>(xPx) / scale;
    float yDip = static_cast<float>(yPx) / scale;

    if (dropdown_.open) {
        int hitItem = HitTestDropdownItemDip(xDip, yDip);
        if (hitItem >= 0) {
            FlyoutRowId id = tiles_[dropdown_.tileIndex].id;
            int optVal = dropdown_.optionValues[hitItem];
            dropdown_.open = false;
            dropdown_.tileIndex = -1;
            InvalidateRect(hwnd_, nullptr, FALSE);
            if (cb_.onSelectOption) {
                cb_.onSelectOption(cb_.user, id, optVal);
            }
            return;
        }

        int clickedTile = HitTestTileDip(xDip, yDip);
        bool sameTile = (clickedTile == dropdown_.tileIndex);
        dropdown_.open = false;
        dropdown_.tileIndex = -1;
        InvalidateRect(hwnd_, nullptr, FALSE);
        if (sameTile) {
            return;
        }
    }

    if (PointInRectF(xDip, yDip, SettingsBtnRectDip())) {
        if (cb_.onOpenSettingsMenu) {
            POINT pt{ xPx, yPx };
            ClientToScreen(hwnd_, &pt);
            cb_.onOpenSettingsMenu(cb_.user, pt);
        }
        return;
    }

    int idx = HitTestTileDip(xDip, yDip);
    if (idx < 0) return;

    const BentoTile& t = tiles_[idx];
    if (t.isSelector) {
        PopulateDropdownForTile(idx);
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (cb_.onToggle) {
        cb_.onToggle(cb_.user, t.id);
    }
}

void FlyoutWindow::Render() {
    if (!EnsureD2D()) return;

    rt_->BeginDraw();
    rt_->Clear(D2D1::ColorF(0x0B0B0C));

    auto makeBrush = [&](UINT32 rgb, float a = 1.0f) -> ID2D1SolidColorBrush* {
        ID2D1SolidColorBrush* b = nullptr;
        rt_->CreateSolidColorBrush(D2D1::ColorF(rgb, a), &b);
        return b;
    };

    ID2D1SolidColorBrush* bFg         = makeBrush(0xF4F4F5);
    ID2D1SolidColorBrush* bMuted      = makeBrush(0x71717A);
    ID2D1SolidColorBrush* bSubText    = makeBrush(0xA1A1AA);
    ID2D1SolidColorBrush* bTile       = makeBrush(0x141416);
    ID2D1SolidColorBrush* bTileHover  = makeBrush(0x1D1D21);
    ID2D1SolidColorBrush* bBorder     = makeBrush(0x26262B);
    ID2D1SolidColorBrush* bBorderHov  = makeBrush(0x3F3F46);
    ID2D1SolidColorBrush* bInvFill    = makeBrush(0xF4F4F5);
    ID2D1SolidColorBrush* bInvHover   = makeBrush(0xE4E4E7);
    ID2D1SolidColorBrush* bInvText    = makeBrush(0x0B0B0C);
    ID2D1SolidColorBrush* bDropBg     = makeBrush(0x141416);
    ID2D1SolidColorBrush* bDropHover  = makeBrush(0x222227);

    // Header
    D2D1_RECT_F titleRect = D2D1::RectF(kPadDip + 2.0f, kPadDip, kPadDip + 60.0f, kPadDip + kHeaderHeightDip);
    rt_->DrawTextW(L"TrayLLT", 7, titleFmt_, titleRect, bFg);

    const wchar_t* badgeText = machine_.productName[0] ? machine_.productName : L"Lenovo";
    wchar_t subBuf[96] = {};
    if (!driverOk_) {
        swprintf_s(subBuf, 96, L"%ls  |  No Driver", badgeText);
    } else {
        swprintf_s(subBuf, 96, L"%ls", badgeText);
    }
    D2D1_RECT_F subRect = D2D1::RectF(kPadDip + 60.0f, kPadDip + 0.5f, kFlyoutWidthDip - 40.0f, kPadDip + kHeaderHeightDip);
    rt_->DrawTextW(subBuf, static_cast<UINT32>(wcslen(subBuf)), subFmt_, subRect, bMuted);

    D2D1_RECT_F setRect = SettingsBtnRectDip();
    if (hoverSettings_) {
        rt_->FillRoundedRectangle(D2D1::RoundedRect(setRect, 6.0f, 6.0f), bTileHover);
    }
    icons_.Draw(d2dFactory_, rt_, LucideIcon::Ellipsis,
                setRect.left + 5.0f, setRect.top + 5.0f, 16.0f,
                hoverSettings_ ? bFg : bMuted, 1.6f);

    // Subtle hairline separator under header
    float sepY = kPadDip + kHeaderHeightDip + 2.5f;
    rt_->DrawLine(D2D1::Point2F(kPadDip, sepY), D2D1::Point2F(kFlyoutWidthDip - kPadDip, sepY), bBorder, 0.8f);

    // Bento Tiles
    for (int i = 0; i < tileCount_; ++i) {
        const BentoTile& t = tiles_[i];
        bool hovered = (hoverTile_ == i) || (dropdown_.open && dropdown_.tileIndex == i);

        LucideIcon icon = LucideIcon::Info;
        bool active = false;
        const wchar_t* valStr = L"";
        TileDisplayInfo(t, icon, active, valStr);

        bool inverted = !t.isSelector && active;
        ID2D1SolidColorBrush* fillBrush = inverted
            ? (hovered ? bInvHover : bInvFill)
            : (hovered ? bTileHover : bTile);
        ID2D1SolidColorBrush* strokeBrush = inverted
            ? bInvFill
            : (hovered ? bBorderHov : bBorder);

        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(t.rect, 7.0f, 7.0f);
        rt_->FillRoundedRectangle(rr, fillBrush);
        rt_->DrawRoundedRectangle(rr, strokeBrush, 0.9f);

        if (t.isQuickRow) {
            float tileCx = (t.rect.left + t.rect.right) * 0.5f;
            icons_.Draw(d2dFactory_, rt_, icon,
                        tileCx - 8.5f, t.rect.top + 10.0f, 17.0f,
                        inverted ? bInvText : bSubText, 1.6f);

            D2D1_RECT_F lblRect = D2D1::RectF(t.rect.left + 4.0f, t.rect.top + 31.0f, t.rect.right - 4.0f, t.rect.bottom - 5.0f);
            rt_->DrawTextW(t.shortLabel, static_cast<UINT32>(wcslen(t.shortLabel)), quickFmt_, lblRect,
                           inverted ? bInvText : bSubText);
        } else {
            ID2D1SolidColorBrush* primaryB = inverted ? bInvText : bFg;
            ID2D1SolidColorBrush* secondaryB = inverted ? bInvText : bMuted;

            icons_.Draw(d2dFactory_, rt_, icon,
                        t.rect.left + 10.0f, t.rect.top + 8.5f, 13.0f,
                        secondaryB, 1.6f);

            D2D1_RECT_F lblRect = D2D1::RectF(t.rect.left + 27.0f, t.rect.top + 7.0f, t.rect.right - 8.0f, t.rect.top + 22.0f);
            rt_->DrawTextW(t.shortLabel, static_cast<UINT32>(wcslen(t.shortLabel)), labelFmt_, lblRect, secondaryB);

            D2D1_RECT_F valRect = D2D1::RectF(t.rect.left + 10.0f, t.rect.top + 23.0f, t.rect.right - 24.0f, t.rect.bottom - 6.0f);
            rt_->DrawTextW(valStr, static_cast<UINT32>(wcslen(valStr)), valueFmt_, valRect, primaryB);

            if (t.isSelector) {
                icons_.Draw(d2dFactory_, rt_, LucideIcon::ChevronDown,
                            t.rect.right - 21.0f, t.rect.top + 26.0f, 12.0f,
                            bMuted, 1.6f);
            } else {
                // Minimal status dot on right for toggle tiles
                float dx = t.rect.right - 14.0f;
                float dy = (t.rect.top + t.rect.bottom) * 0.5f;
                rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dx, dy), 2.5f, 2.5f),
                                 inverted ? bInvText : bBorderHov);
            }
        }
    }

    // Inline Monochrome Dropdown Overlay
    if (dropdown_.open && dropdown_.itemCount > 0) {
        D2D1_ROUNDED_RECT dropShadow = D2D1::RoundedRect(
            D2D1::RectF(dropdown_.boxRect.left + 2.0f, dropdown_.boxRect.top + 3.0f,
                        dropdown_.boxRect.right + 2.0f, dropdown_.boxRect.bottom + 3.0f),
            7.0f, 7.0f);
        ID2D1SolidColorBrush* bShadow = makeBrush(0x000000, 0.55f);
        if (bShadow) {
            rt_->FillRoundedRectangle(dropShadow, bShadow);
            bShadow->Release();
        }

        D2D1_ROUNDED_RECT dropCard = D2D1::RoundedRect(dropdown_.boxRect, 7.0f, 7.0f);
        rt_->FillRoundedRectangle(dropCard, bDropBg);
        rt_->DrawRoundedRectangle(dropCard, bBorderHov, 1.0f);

        for (int i = 0; i < dropdown_.itemCount; ++i) {
            float top = dropdown_.boxRect.top + 4.0f + static_cast<float>(i) * kDropdownItemDip;
            D2D1_RECT_F itemRect = D2D1::RectF(
                dropdown_.boxRect.left + 4.0f, top,
                dropdown_.boxRect.right - 4.0f, top + kDropdownItemDip);

            if (i == dropdown_.hoverItem) {
                rt_->FillRoundedRectangle(D2D1::RoundedRect(itemRect, 5.0f, 5.0f), bDropHover);
            }
            if (i == dropdown_.selectedItem) {
                float cy = (itemRect.top + itemRect.bottom) * 0.5f;
                rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(itemRect.left + 9.0f, cy), 2.2f, 2.2f), bFg);
            }
            D2D1_RECT_F lblRect = D2D1::RectF(itemRect.left + 17.0f, itemRect.top, itemRect.right - 8.0f, itemRect.bottom);
            const wchar_t* lbl = dropdown_.labels[i] ? dropdown_.labels[i] : L"";
            rt_->DrawTextW(lbl, static_cast<UINT32>(wcslen(lbl)), subFmt_, lblRect,
                           (i == dropdown_.selectedItem) ? bFg : bSubText);
        }
    }

    SafeRelease(bFg);
    SafeRelease(bMuted);
    SafeRelease(bSubText);
    SafeRelease(bTile);
    SafeRelease(bTileHover);
    SafeRelease(bBorder);
    SafeRelease(bBorderHov);
    SafeRelease(bInvFill);
    SafeRelease(bInvHover);
    SafeRelease(bInvText);
    SafeRelease(bDropBg);
    SafeRelease(bDropHover);

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        ReleaseD2D();
    }
}
