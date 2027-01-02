#include "keyboard_window.h"
#include "ui_common.h"

#include <commdlg.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <cwctype>

namespace {

constexpr wchar_t kKbWinClassName[] = L"TrayLT_KeyboardWindowClass";
constexpr UINT_PTR kTimerStreamPoll = 1;
constexpr int kEditIdBase = 1000;

constexpr float kWinClientW  = 720.0f;
constexpr float kMaxClientH  = 720.0f;
constexpr float kOuterPad    = 16.0f;
constexpr float kCardPad     = 16.0f;
constexpr float kRowGap      = 10.0f;
constexpr float kHeaderH     = 24.0f;
constexpr float kSegH        = 34.0f;
constexpr float kRowH        = 40.0f;
constexpr float kZoneH       = 42.0f;
constexpr float kFootH       = 32.0f;
constexpr float kDropItemH   = 26.0f;
constexpr float kDropHeadH   = 20.0f;
constexpr float kPickerW     = 256.0f;
constexpr float kPickerH     = 302.0f;

bool PointInRectF(float x, float y, const D2D1_RECT_F& r) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

KbEffect EffectiveEffect(KbEffect stored, bool expEnabled) {
    if (!expEnabled && KbEffectIsExperimental(stored)) {
        return KbEffect::Static;
    }
    return stored;
}

void RgbToHsv(uint32_t rgb, float& outH, float& outS, float& outV) {
    const float r = static_cast<float>((rgb >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((rgb >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(rgb & 0xFFu) / 255.0f;
    const float mx = (std::max)(r, (std::max)(g, b));
    const float mn = (std::min)(r, (std::min)(g, b));
    const float d = mx - mn;

    outV = mx;
    outS = (mx > 1e-5f) ? (d / mx) : 0.0f;
    if (d <= 1e-5f) {
        outH = 0.0f;
        return;
    }
    if (mx == r)      outH = 60.0f * std::fmod((g - b) / d, 6.0f);
    else if (mx == g) outH = 60.0f * (((b - r) / d) + 2.0f);
    else              outH = 60.0f * (((r - g) / d) + 4.0f);
    if (outH < 0.0f) outH += 360.0f;
}

uint32_t HsvToRgb(float h, float s, float v) {
    h = std::fmod(h, 360.0f);
    if (h < 0.0f) h += 360.0f;
    s = std::clamp(s, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);
    const float c = v * s;
    const float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    const float m = v - c;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    if (h < 60.0f)       { r = c; g = x; b = 0.0f; }
    else if (h < 120.0f) { r = x; g = c; b = 0.0f; }
    else if (h < 180.0f) { r = 0.0f; g = c; b = x; }
    else if (h < 240.0f) { r = 0.0f; g = x; b = c; }
    else if (h < 300.0f) { r = x; g = 0.0f; b = c; }
    else                 { r = c; g = 0.0f; b = x; }

    uint32_t ri = static_cast<uint32_t>(std::clamp(r + m, 0.0f, 1.0f) * 255.0f + 0.5f);
    uint32_t gi = static_cast<uint32_t>(std::clamp(g + m, 0.0f, 1.0f) * 255.0f + 0.5f);
    uint32_t bi = static_cast<uint32_t>(std::clamp(b + m, 0.0f, 1.0f) * 255.0f + 0.5f);
    return (ri << 16) | (gi << 8) | bi;
}

bool ParseHex6(const wchar_t* s, uint32_t& outRgb) {
    if (!s) return false;
    if (*s == L'#') ++s;
    if (wcslen(s) != 6) return false;
    uint32_t val = 0;
    for (int i = 0; i < 6; ++i) {
        wchar_t c = s[i];
        uint32_t d = 0;
        if (c >= L'0' && c <= L'9') d = static_cast<uint32_t>(c - L'0');
        else if (c >= L'a' && c <= L'f') d = 10u + static_cast<uint32_t>(c - L'a');
        else if (c >= L'A' && c <= L'F') d = 10u + static_cast<uint32_t>(c - L'A');
        else return false;
        val = (val << 4) | d;
    }
    outRgb = val;
    return true;
}

} // namespace

KeyboardWindow::~KeyboardWindow() {
    Shutdown();
}

bool KeyboardWindow::Init(HINSTANCE hInst, const KeyboardWindowCallbacks& cb) {
    if (hwnd_) return true;
    hInst_ = hInst;
    cb_ = cb;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst_;
    wc.hIcon = LoadIconW(hInst_, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kKbWinClassName;
    RegisterClassExW(&wc);

    constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    hwnd_ = CreateWindowExW(
        0,
        kKbWinClassName,
        L"Keyboard & Lighting",
        kStyle,
        CW_USEDEFAULT, CW_USEDEFAULT, 736, 400,
        nullptr, nullptr, hInst_, this);

    if (!hwnd_) return false;
    UiApplyDwmDarkWindow(hwnd_);
    return true;
}

void KeyboardWindow::Shutdown() {
    if (hwnd_) {
        KillTimer(hwnd_, kTimerStreamPoll);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    for (int i = 0; i < 4; ++i) {
        editHwnds_[i] = nullptr;
        editOrigProcs_[i] = nullptr;
    }
    if (editFont_) {
        DeleteObject(editFont_);
        editFont_ = nullptr;
    }
    if (editBgBrush_) {
        DeleteObject(editBgBrush_);
        editBgBrush_ = nullptr;
    }
    editFontDpi_ = 0;
    ReleaseD2D();
}

void KeyboardWindow::Show(AppConfig& cfg, KeyboardLighting& lighting, const FeatureCapabilities& caps, HWND ownerHwnd) {
    if (!hwnd_) return;
    cfg_ = &cfg;
    lighting_ = &lighting;
    caps_ = caps;

    dropdown_.open = false;
    dropdown_.tag = TagNone;
    picker_.open = false;
    picker_.modeDropOpen = false;
    picker_.modeDropHover = -1;
    picker_.drag = ColorDrag::None;
    picker_.activeField = -1;
    HideColorEditControls();
    hoverId_ = HitNone;
    scrollYDip_ = 0.0f;

    RefreshHardwareState();
    const bool wasVisible = IsWindowVisible(hwnd_) != FALSE;
    UpdateWindowSizeAndCenter(ownerHwnd, !wasVisible);

    SetTimer(hwnd_, kTimerStreamPoll, 500, nullptr);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void KeyboardWindow::Hide() {
    if (!hwnd_) return;
    KillTimer(hwnd_, kTimerStreamPoll);
    dropdown_.open = false;
    picker_.open = false;
    picker_.modeDropOpen = false;
    picker_.modeDropHover = -1;
    picker_.drag = ColorDrag::None;
    picker_.activeField = -1;
    HideColorEditControls();
    if (GetCapture() == hwnd_) ReleaseCapture();
    ShowWindow(hwnd_, SW_HIDE);
}

bool KeyboardWindow::IsVisible() const {
    return hwnd_ && IsWindowVisible(hwnd_);
}

void KeyboardWindow::RefreshFromExternal() {
    if (!IsVisible()) return;
    RefreshHardwareState();
    UpdateWindowSizeAndCenter(nullptr, false);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void KeyboardWindow::OpenColorPicker(int zoneIdx) {
    if (!cfg_ || zoneIdx < 0 || zoneIdx > 3) return;
    dropdown_.open = false;
    dropdown_.tag = TagNone;

    const auto& p = ActivePresetRef();
    picker_.open = true;
    picker_.zoneIdx = zoneIdx;
    picker_.rgb = p.zones[zoneIdx] & 0xFFFFFFu;
    RgbToHsv(picker_.rgb, picker_.h, picker_.s, picker_.v);
    picker_.drag = ColorDrag::None;
    picker_.modeDropOpen = false;
    picker_.modeDropHover = -1;
    picker_.activeField = -1;
    picker_.hoverClose = false;
    picker_.hoverMode = false;
    picker_.hoverAdd = false;
    picker_.hoverSwatch = -1;
    picker_.lastLiveApplyTick = 0;

    D2D1_RECT_F anchor = zoneRects_[zoneIdx];
    if (anchor.right <= anchor.left) {
        anchor = D2D1::RectF(kOuterPad + kCardPad, viewportHeightDip_ - 90.0f,
                             kOuterPad + kCardPad + 150.0f, viewportHeightDip_ - 48.0f);
    }
    LayoutColorPicker(anchor);
    SyncColorEditLayout();
    SyncColorEditTexts();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool KeyboardWindow::EnsureD2D() {
    if (!hwnd_) return false;
    if (!d2dFactory_) {
        HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2dFactory_);
        if (FAILED(hr) || !d2dFactory_) return false;
    }
    if (!dwFactory_) {
        HRESULT hr = DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(&dwFactory_));
        if (FAILED(hr) || !dwFactory_) return false;
    }
    auto mk = [&](IDWriteTextFormat*& fmt, float sz, DWRITE_FONT_WEIGHT w, DWRITE_TEXT_ALIGNMENT al) {
        if (fmt) return;
        if (SUCCEEDED(dwFactory_->CreateTextFormat(L"Segoe UI", nullptr, w,
                                                   DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                                   sz, L"en-us", &fmt)) && fmt) {
            fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            fmt->SetTextAlignment(al);
            fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    };
    mk(cardTitleFmt_,   13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    mk(labelFmt_,       12.0f, DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_LEADING);
    mk(labelCenterFmt_, 11.5f, DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_CENTER);
    mk(labelRightFmt_,  11.5f, DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_TRAILING);
    mk(segFmt_,         11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    mk(btnFmt_,         11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    mk(headerFmt_,       9.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);

    if (!rt_) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        UINT32 w = static_cast<UINT32>((std::max)(1L, rc.right - rc.left));
        UINT32 h = static_cast<UINT32>((std::max)(1L, rc.bottom - rc.top));
        HRESULT hr = d2dFactory_->CreateHwndRenderTarget(
            D2D1::RenderTargetProperties(),
            D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(w, h), D2D1_PRESENT_OPTIONS_NONE),
            &rt_);
        if (FAILED(hr) || !rt_) return false;
        rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        UINT dpi = GetDpiForWindow(hwnd_);
        if (dpi == 0) dpi = 96;
        rt_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
    }
    return true;
}

void KeyboardWindow::ReleaseD2D() {
    icons_.Release();
    UiSafeRelease(rt_);
    UiSafeRelease(cardTitleFmt_);
    UiSafeRelease(labelFmt_);
    UiSafeRelease(labelCenterFmt_);
    UiSafeRelease(labelRightFmt_);
    UiSafeRelease(segFmt_);
    UiSafeRelease(btnFmt_);
    UiSafeRelease(headerFmt_);
    UiSafeRelease(dwFactory_);
    UiSafeRelease(d2dFactory_);
}

float KeyboardWindow::ComputeContentHeightDip() const {
    float y = kOuterPad;

    KeyboardKind kind = lighting_ ? lighting_->Kind() : KeyboardKind::None;
    const bool forceRgb = (cfg_ && cfg_->forceEnableKb && kind == KeyboardKind::None);
    if (forceRgb) kind = KeyboardKind::FourZoneRgb;

    if (kind == KeyboardKind::None) {
        y += kCardPad + kHeaderH + 8.0f + 20.0f + kCardPad;
    } else if (kind == KeyboardKind::WhiteOnly) {
        y += kCardPad + kHeaderH + kRowGap + kRowH + kCardPad;
    } else if (kind == KeyboardKind::SpectrumBasic) {
        y += kCardPad + kHeaderH + kRowGap + kSegH + kRowGap + kRowH + kCardPad;
    } else {
        const bool expOn = (cfg_ && cfg_->experimentalKbEffects);
        const auto& p = ActivePresetRef();
        const KbEffect eff = EffectiveEffect(p.effect, expOn);
        const bool isExpEff = expOn && KbEffectIsExperimental(eff);

        // Header + Preset Strip + Brightness + Effect + Speed(+Dir) + [TargetFps+Pause] + Zones + Footer
        float cardH = kCardPad + kHeaderH + kRowGap + kSegH + kRowGap + kRowH + kRowGap + kRowH;
        cardH += kRowGap + kRowH; // Speed (+ Direction)
        if (isExpEff) cardH += kRowGap + kRowH; // Target FPS + Pause on Battery
        cardH += kRowGap + kZoneH; // Zone 1..4
        cardH += kRowGap + kFootH; // Bottom-left Experimental text + Save/Load Profile
        cardH += kCardPad;
        y += cardH;
    }

    if (caps_.HasAnyChassisLed()) {
        int rows = (caps_.portsLight ? 1 : 0) + (caps_.logoLight ? 1 : 0) + (caps_.powerLed ? 1 : 0);
        y += 12.0f + kCardPad + kHeaderH + 6.0f + static_cast<float>(rows) * 40.0f + 8.0f;
    }

    y += kOuterPad;
    return y;
}

void KeyboardWindow::ClampScroll() {
    float maxScroll = (std::max)(0.0f, contentHeightDip_ - viewportHeightDip_);
    if (scrollYDip_ < 0.0f) scrollYDip_ = 0.0f;
    if (scrollYDip_ > maxScroll) scrollYDip_ = maxScroll;
}

void KeyboardWindow::UpdateWindowSizeAndCenter(HWND ownerHwnd, bool recenter) {
    if (!hwnd_) return;
    contentHeightDip_ = ComputeContentHeightDip();

    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR hMon = (ownerHwnd && IsWindow(ownerHwnd))
        ? MonitorFromWindow(ownerHwnd, MONITOR_DEFAULTTONEAREST)
        : MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    UINT dpi = GetDpiForWindow(hwnd_);
    if (dpi == 0) dpi = 96;
    float scale = static_cast<float>(dpi) / 96.0f;
    RECT work = GetSafeMonitorWorkArea(hMon, scale);
    float maxWorkDip = static_cast<float>(work.bottom - work.top) / scale - 72.0f;
    float maxH = (std::max)(340.0f, (std::min)(kMaxClientH, maxWorkDip));

    float minH = (picker_.open) ? (kPickerH + 28.0f) : 0.0f;
    viewportHeightDip_ = (std::min)((std::max)(contentHeightDip_, minH), maxH);
    ClampScroll();

    if (recenter) {
        UiCenterWindowForClientDip(hwnd_, kWinClientW, viewportHeightDip_, ownerHwnd);
    } else {
        RECT rc{ 0, 0,
                 static_cast<LONG>(kWinClientW * scale + 0.5f),
                 static_cast<LONG>(viewportHeightDip_ * scale + 0.5f) };
        DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
        DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
        AdjustWindowRectExForDpi(&rc, style, FALSE, exStyle, dpi);
        SetWindowPos(hwnd_, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    if (rt_) {
        RECT cr{};
        GetClientRect(hwnd_, &cr);
        UINT32 w = static_cast<UINT32>((std::max)(1L, cr.right - cr.left));
        UINT32 h = static_cast<UINT32>((std::max)(1L, cr.bottom - cr.top));
        rt_->Resize(D2D1::SizeU(w, h));
    }
}

void KeyboardWindow::RefreshHardwareState() {
    if (!lighting_) return;
    if (lighting_->Kind() == KeyboardKind::WhiteOnly ||
        lighting_->Kind() == KeyboardKind::SpectrumBasic) {
        lighting_->GetBacklightLevel(whiteLevel_);
    }
    if (caps_.portsLight) lighting_->GetPortsLight(portsLightOn_);
    if (caps_.logoLight)  lighting_->GetLogoLight(logoLightOn_);
    if (caps_.powerLed)   lighting_->GetPowerLed(powerLedOn_);
    lastStream_ = lighting_->Streamer().Status();
}

KeyboardPresetData& KeyboardWindow::ActivePresetRef() {
    static KeyboardPresetData sFallback{};
    if (!cfg_) return sFallback;
    int idx = (cfg_->activeKbPreset >= 1 && cfg_->activeKbPreset <= 4) ? (cfg_->activeKbPreset - 1) : 0;
    return cfg_->kbPresets[idx];
}

const KeyboardPresetData& KeyboardWindow::ActivePresetRef() const {
    static const KeyboardPresetData sFallback{};
    if (!cfg_) return sFallback;
    int idx = (cfg_->activeKbPreset >= 1 && cfg_->activeKbPreset <= 4) ? (cfg_->activeKbPreset - 1) : 0;
    return cfg_->kbPresets[idx];
}

void KeyboardWindow::SaveAndApplyActive(bool showBacklightOsd) {
    if (!cfg_ || !lighting_) return;
    SaveConfig(*cfg_);
    if (!lighting_->ApplyActivePreset(*cfg_)) {
        if (cb_.onShowOsd) cb_.onShowOsd(cb_.user, true, L"Failed to apply keyboard lighting");
    }
    lastStream_ = lighting_->Streamer().Status();
    if (cb_.onStateChanged) cb_.onStateChanged(cb_.user, showBacklightOsd);
    UpdateWindowSizeAndCenter(nullptr, false);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void KeyboardWindow::AddHit(int id, const D2D1_RECT_F& r, bool enabled) {
    if (hitCount_ >= 32) return;
    hits_[hitCount_++] = HitRect{ id, r, enabled };
}

int KeyboardWindow::HitTestDip(float xDip, float yDip) const {
    float cy = yDip + scrollYDip_;
    for (int i = hitCount_ - 1; i >= 0; --i) {
        if (hits_[i].enabled && PointInRectF(xDip, cy, hits_[i].rect)) {
            return hits_[i].id;
        }
    }
    return HitNone;
}

int KeyboardWindow::HitTestDropDip(float xDip, float yDip) const {
    if (!dropdown_.open || !PointInRectF(xDip, yDip, dropdown_.boxRect)) return -1;
    float curY = dropdown_.boxRect.top + 4.0f;
    for (int i = 0; i < dropdown_.itemCount; ++i) {
        float h = dropdown_.items[i].isHeader ? kDropHeadH : kDropItemH;
        if (yDip >= curY && yDip < curY + h) {
            return dropdown_.items[i].isHeader ? -1 : i;
        }
        curY += h;
    }
    return -1;
}

void KeyboardWindow::OpenDropdown(DropTag tag, const D2D1_RECT_F& anchorContentRect, const DropItem* items, int count) {
    picker_.open = false;
    picker_.modeDropOpen = false;
    picker_.modeDropHover = -1;
    picker_.drag = ColorDrag::None;
    picker_.activeField = -1;
    HideColorEditControls();

    dropdown_.open = true;
    dropdown_.tag = tag;
    dropdown_.itemCount = (std::min)(count, 16);
    dropdown_.hoverIndex = -1;

    float boxH = 8.0f;
    for (int i = 0; i < dropdown_.itemCount; ++i) {
        dropdown_.items[i] = items[i];
        boxH += items[i].isHeader ? kDropHeadH : kDropItemH;
    }

    float anchorTopView = anchorContentRect.top - scrollYDip_;
    float anchorBotView = anchorContentRect.bottom - scrollYDip_;
    float boxW = (std::max)(anchorContentRect.right - anchorContentRect.left,
                            (tag == TagEffect) ? 236.0f : 136.0f);
    float left = anchorContentRect.right - boxW;
    if (left < kOuterPad) left = kOuterPad;
    if (left + boxW > kWinClientW - kOuterPad) left = kWinClientW - kOuterPad - boxW;

    float top = anchorBotView + 4.0f;
    if (top + boxH > viewportHeightDip_ - 8.0f) {
        float above = anchorTopView - 4.0f - boxH;
        if (above >= 8.0f) {
            top = above;
        } else {
            top = (std::max)(8.0f, viewportHeightDip_ - 8.0f - boxH);
        }
    }

    dropdown_.boxRect = D2D1::RectF(left, top, left + boxW, top + boxH);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void KeyboardWindow::LayoutColorPicker(const D2D1_RECT_F& anchorContentRect) {
    float anchorCenterX = (anchorContentRect.left + anchorContentRect.right) * 0.5f;
    float left = anchorCenterX - kPickerW * 0.5f;
    if (left < 12.0f) left = 12.0f;
    if (left + kPickerW > kWinClientW - 12.0f) left = kWinClientW - 12.0f - kPickerW;

    float anchorTopView = anchorContentRect.top - scrollYDip_;
    float top = anchorTopView - kPickerH - 8.0f;
    if (top < 12.0f) {
        top = (viewportHeightDip_ - kPickerH) * 0.5f;
        if (top < 10.0f) top = 10.0f;
    }
    if (top + kPickerH > viewportHeightDip_ - 10.0f) {
        top = (std::max)(10.0f, viewportHeightDip_ - 10.0f - kPickerH);
    }

    picker_.popupRect = D2D1::RectF(left, top, left + kPickerW, top + kPickerH);

    const float ix = left + 14.0f;
    const float iw = kPickerW - 28.0f; // 228 DIP

    picker_.closeRect = D2D1::RectF(left + kPickerW - 34.0f, top + 10.0f, left + kPickerW - 10.0f, top + 34.0f);
    picker_.svRect    = D2D1::RectF(ix, top + 42.0f, ix + iw, top + 168.0f);
    picker_.hueRect   = D2D1::RectF(ix, top + 182.0f, ix + iw, top + 194.0f);

    const float rowTop = top + 208.0f;
    const float rowBot = top + 236.0f;
    picker_.modeBtnRect = D2D1::RectF(ix, rowTop, ix + 64.0f, rowBot);
    const float modeDropH = 2.0f * kDropItemH + 8.0f;
    picker_.modeDropRect = D2D1::RectF(ix, rowBot + 4.0f, ix + 64.0f, rowBot + 4.0f + modeDropH);

    const float fieldsL = ix + 72.0f;
    const float fieldsW = iw - 72.0f; // 156 DIP
    const float boxW = fieldsW / 3.0f;
    for (int i = 0; i < 3; ++i) {
        picker_.rgbRects[i] = D2D1::RectF(fieldsL + boxW * static_cast<float>(i), rowTop,
                                          fieldsL + boxW * static_cast<float>(i + 1), rowBot);
    }
    picker_.hexRect = D2D1::RectF(fieldsL, rowTop, ix + iw, rowBot);

    picker_.addColorRect = D2D1::RectF(ix + iw - 22.0f, top + 244.0f, ix + iw, top + 266.0f);

    constexpr float kSwD = 18.0f;
    constexpr float kSwGap = 8.25f;
    const float swY = top + 271.0f;
    for (int i = 0; i < 9; ++i) {
        float sx = ix + static_cast<float>(i) * (kSwD + kSwGap);
        picker_.swatchRects[i] = D2D1::RectF(sx, swY, sx + kSwD, swY + kSwD);
    }
}

int KeyboardWindow::HitTestModeDropDip(float xDip, float yDip) const {
    if (!picker_.open || !picker_.modeDropOpen || !PointInRectF(xDip, yDip, picker_.modeDropRect)) {
        return -1;
    }
    float relY = yDip - (picker_.modeDropRect.top + 4.0f);
    int idx = static_cast<int>(relY / kDropItemH);
    return (idx >= 0 && idx < 2) ? idx : -1;
}

LRESULT CALLBACK KeyboardWindow::EditSubProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<KeyboardWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    int fieldIdx = GetDlgCtrlID(hwnd) - kEditIdBase;
    WNDPROC orig = (self && fieldIdx >= 0 && fieldIdx < 4) ? self->editOrigProcs_[fieldIdx] : nullptr;

    if (self && fieldIdx >= 0 && fieldIdx < 4) {
        if (msg == WM_KEYDOWN) {
            if ((wParam == 'A' || wParam == 'a') && (GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                SendMessageW(hwnd, EM_SETSEL, 0, -1);
                return 0;
            }
            if (wParam == VK_RETURN) {
                self->CommitColorEditField(fieldIdx, true);
                SetFocus(self->hwnd_);
                return 0;
            }
            if (wParam == VK_ESCAPE) {
                if (self->picker_.modeDropOpen) {
                    self->picker_.modeDropOpen = false;
                    self->picker_.modeDropHover = -1;
                    InvalidateRect(self->hwnd_, nullptr, FALSE);
                } else {
                    self->SyncColorEditTexts();
                    SetFocus(self->hwnd_);
                }
                return 0;
            }
            if (wParam == VK_TAB && self->picker_.mode == ColorInputMode::Rgb && fieldIdx < 3) {
                bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                int next = shift ? ((fieldIdx + 2) % 3) : ((fieldIdx + 1) % 3);
                self->CommitColorEditField(fieldIdx, true);
                if (self->editHwnds_[next]) {
                    SetFocus(self->editHwnds_[next]);
                    SendMessageW(self->editHwnds_[next], EM_SETSEL, 0, -1);
                }
                return 0;
            }
        } else if (msg == WM_CHAR) {
            wchar_t ch = static_cast<wchar_t>(wParam);
            // Suppress system beep on handled control keys (Ctrl+A, Tab, Enter, Esc)
            if (ch == 1 || ch == L'\t' || ch == L'\r' || ch == 27) {
                return 0;
            }
            if (ch >= 32) {
                if (fieldIdx < 3) {
                    if (ch < L'0' || ch > L'9') return 0;
                } else {
                    bool okHex = (ch == L'#') ||
                                 (ch >= L'0' && ch <= L'9') ||
                                 (ch >= L'a' && ch <= L'f') ||
                                 (ch >= L'A' && ch <= L'F');
                    if (!okHex) return 0;
                }
            }
        }
    }

    return orig ? CallWindowProcW(orig, hwnd, msg, wParam, lParam)
                : DefWindowProcW(hwnd, msg, wParam, lParam);
}

void KeyboardWindow::EnsureColorEditControls() {
    if (!hwnd_) return;
    if (!editBgBrush_) {
        editBgBrush_ = CreateSolidBrush(RGB(15, 15, 17));
    }
    for (int i = 0; i < 4; ++i) {
        if (editHwnds_[i]) continue;
        HWND hEdit = CreateWindowExW(
            0, L"EDIT", L"",
            WS_CHILD | ES_CENTER | ES_AUTOHSCROLL,
            0, 0, 32, 16,
            hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditIdBase + i)),
            hInst_, nullptr);
        if (!hEdit) continue;
        SendMessageW(hEdit, EM_SETLIMITTEXT, (i < 3) ? 3u : 7u, 0);
        SetWindowLongPtrW(hEdit, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        editOrigProcs_[i] = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(hEdit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&KeyboardWindow::EditSubProc)));
        editHwnds_[i] = hEdit;
    }
    UpdateColorEditFont();
}

void KeyboardWindow::UpdateColorEditFont() {
    if (!hwnd_) return;
    UINT dpi = GetDpiForWindow(hwnd_);
    if (dpi == 0) dpi = 96;
    if (editFont_ && editFontDpi_ == dpi) return;

    HFONT oldFont = editFont_;
    float scale = static_cast<float>(dpi) / 96.0f;
    int pxH = -static_cast<int>(12.5f * scale + 0.5f);
    editFont_ = CreateFontW(
        pxH, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    editFontDpi_ = dpi;
    for (int i = 0; i < 4; ++i) {
        if (editHwnds_[i] && editFont_) {
            SendMessageW(editHwnds_[i], WM_SETFONT, reinterpret_cast<WPARAM>(editFont_), TRUE);
        }
    }
    if (oldFont) DeleteObject(oldFont);
}

void KeyboardWindow::HideColorEditControls() {
    for (int i = 0; i < 4; ++i) {
        if (editHwnds_[i]) {
            ShowWindow(editHwnds_[i], SW_HIDE);
        }
    }
}

void KeyboardWindow::SyncColorEditLayout() {
    if (!hwnd_ || !picker_.open) {
        HideColorEditControls();
        return;
    }
    EnsureColorEditControls();
    UpdateColorEditFont();

    UINT dpi = GetDpiForWindow(hwnd_);
    if (dpi == 0) dpi = 96;
    float scale = static_cast<float>(dpi) / 96.0f;

    int lineH = static_cast<int>(16.0f * scale + 0.5f);
    if (HDC hdc = GetDC(hwnd_)) {
        HGDIOBJ old = editFont_ ? SelectObject(hdc, editFont_) : nullptr;
        TEXTMETRICW tm{};
        if (GetTextMetricsW(hdc, &tm) && tm.tmHeight > 0) {
            lineH = tm.tmHeight + 1;
        }
        if (old) SelectObject(hdc, old);
        ReleaseDC(hwnd_, hdc);
    }

    auto place = [&](int idx, const D2D1_RECT_F& r, bool visible) {
        HWND hEdit = editHwnds_[idx];
        if (!hEdit) return;
        if (!visible) {
            ShowWindow(hEdit, SW_HIDE);
            return;
        }
        int padX = static_cast<int>(3.0f * scale + 0.5f);
        int left = static_cast<int>(r.left * scale + 0.5f) + padX;
        int right = static_cast<int>(r.right * scale + 0.5f) - padX;
        int boxTop = static_cast<int>(r.top * scale + 0.5f);
        int boxBot = static_cast<int>(r.bottom * scale + 0.5f);
        int maxH = (std::max)(8, boxBot - boxTop - 4);
        int h = (std::min)(lineH, maxH);
        int y = boxTop + (boxBot - boxTop - h) / 2;
        MoveWindow(hEdit, left, y, (std::max)(12, right - left), h, TRUE);
        ShowWindow(hEdit, SW_SHOW);
    };

    bool isRgb = (picker_.mode == ColorInputMode::Rgb);
    for (int i = 0; i < 3; ++i) {
        place(i, picker_.rgbRects[i], isRgb);
    }
    place(3, picker_.hexRect, !isRgb);
}

void KeyboardWindow::SyncColorEditTexts(int skipField) {
    suppressEditChange_ = true;
    int vals[3] = {
        static_cast<int>((picker_.rgb >> 16) & 0xFFu),
        static_cast<int>((picker_.rgb >> 8) & 0xFFu),
        static_cast<int>(picker_.rgb & 0xFFu)
    };
    wchar_t buf[16] = {};
    for (int i = 0; i < 3; ++i) {
        if (i == skipField || !editHwnds_[i]) continue;
        swprintf_s(buf, 16, L"%d", vals[i]);
        SetWindowTextW(editHwnds_[i], buf);
    }
    if (skipField != 3 && editHwnds_[3]) {
        swprintf_s(buf, 16, L"#%06X", picker_.rgb & 0xFFFFFFu);
        SetWindowTextW(editHwnds_[3], buf);
    }
    suppressEditChange_ = false;
}

void KeyboardWindow::OnColorEditChange(int fieldIdx) {
    if (!picker_.open || fieldIdx < 0 || fieldIdx >= 4 || !editHwnds_[fieldIdx]) return;
    wchar_t buf[16] = {};
    GetWindowTextW(editHwnds_[fieldIdx], buf, 16);
    if (buf[0] == L'\0') return;

    if (fieldIdx < 3) {
        wchar_t* end = nullptr;
        long v = wcstol(buf, &end, 10);
        if (end == buf || *end != L'\0') return;
        int clamped = std::clamp(static_cast<int>(v), 0, 255);
        uint32_t r = (picker_.rgb >> 16) & 0xFFu;
        uint32_t g = (picker_.rgb >> 8) & 0xFFu;
        uint32_t b = picker_.rgb & 0xFFu;
        if (fieldIdx == 0) r = static_cast<uint32_t>(clamped);
        else if (fieldIdx == 1) g = static_cast<uint32_t>(clamped);
        else b = static_cast<uint32_t>(clamped);
        uint32_t newRgb = (r << 16) | (g << 8) | b;
        if (newRgb != picker_.rgb) {
            picker_.rgb = newRgb;
            RgbToHsv(picker_.rgb, picker_.h, picker_.s, picker_.v);
            SyncColorEditTexts(fieldIdx);
            ApplyPickerColorToZone(false);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    } else {
        uint32_t parsed = 0;
        if (ParseHex6(buf, parsed) && parsed != picker_.rgb) {
            picker_.rgb = parsed;
            RgbToHsv(picker_.rgb, picker_.h, picker_.s, picker_.v);
            SyncColorEditTexts(3);
            ApplyPickerColorToZone(false);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void KeyboardWindow::CommitColorEditField(int fieldIdx, bool saveToIni) {
    if (!picker_.open || fieldIdx < 0 || fieldIdx >= 4 || !editHwnds_[fieldIdx]) return;
    wchar_t buf[16] = {};
    GetWindowTextW(editHwnds_[fieldIdx], buf, 16);

    if (fieldIdx < 3) {
        if (buf[0] != L'\0') {
            wchar_t* end = nullptr;
            long v = wcstol(buf, &end, 10);
            if (end != buf) {
                int clamped = std::clamp(static_cast<int>(v), 0, 255);
                uint32_t r = (picker_.rgb >> 16) & 0xFFu;
                uint32_t g = (picker_.rgb >> 8) & 0xFFu;
                uint32_t b = picker_.rgb & 0xFFu;
                if (fieldIdx == 0) r = static_cast<uint32_t>(clamped);
                else if (fieldIdx == 1) g = static_cast<uint32_t>(clamped);
                else b = static_cast<uint32_t>(clamped);
                picker_.rgb = (r << 16) | (g << 8) | b;
                RgbToHsv(picker_.rgb, picker_.h, picker_.s, picker_.v);
            }
        }
    } else {
        uint32_t parsed = 0;
        if (ParseHex6(buf, parsed)) {
            picker_.rgb = parsed;
            RgbToHsv(picker_.rgb, picker_.h, picker_.s, picker_.v);
        }
    }
    SyncColorEditTexts();
    if (saveToIni) {
        ApplyPickerColorToZone(true);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void KeyboardWindow::CloseColorPicker(bool commitFinal) {
    if (!picker_.open) return;
    if (picker_.activeField >= 0 && picker_.activeField < 4) {
        CommitColorEditField(picker_.activeField, false);
    }
    picker_.open = false;
    picker_.modeDropOpen = false;
    picker_.modeDropHover = -1;
    picker_.drag = ColorDrag::None;
    picker_.activeField = -1;
    HideColorEditControls();
    if (GetFocus() != hwnd_) SetFocus(hwnd_);
    if (GetCapture() == hwnd_) ReleaseCapture();
    if (commitFinal) {
        ApplyPickerColorToZone(true);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void KeyboardWindow::ApplyPickerColorToZone(bool saveToIni) {
    if (!cfg_ || !lighting_) return;
    if (picker_.zoneIdx < 0 || picker_.zoneIdx > 3) return;
    ActivePresetRef().zones[picker_.zoneIdx] = picker_.rgb & 0xFFFFFFu;
    if (saveToIni) {
        SaveConfig(*cfg_);
    }
    lighting_->ApplyActivePreset(*cfg_);
    if (cb_.onStateChanged) cb_.onStateChanged(cb_.user, false);
}

void KeyboardWindow::UpdateColorFromPoint(float xDip, float yDip, bool applyNow) {
    if (picker_.drag == ColorDrag::SvField) {
        const D2D1_RECT_F& sv = picker_.svRect;
        picker_.s = std::clamp((xDip - sv.left) / (std::max)(1.0f, sv.right - sv.left), 0.0f, 1.0f);
        picker_.v = 1.0f - std::clamp((yDip - sv.top) / (std::max)(1.0f, sv.bottom - sv.top), 0.0f, 1.0f);
    } else if (picker_.drag == ColorDrag::HueBar) {
        const D2D1_RECT_F& hr = picker_.hueRect;
        float t = std::clamp((xDip - hr.left) / (std::max)(1.0f, hr.right - hr.left), 0.0f, 1.0f);
        picker_.h = t * 359.9f;
    }
    picker_.rgb = HsvToRgb(picker_.h, picker_.s, picker_.v);
    SyncColorEditTexts();

    ULONGLONG now = GetTickCount64();
    if (applyNow || (now - picker_.lastLiveApplyTick) >= 35ULL) {
        picker_.lastLiveApplyTick = now;
        ApplyPickerColorToZone(applyNow);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void KeyboardWindow::AddCurrentColorToSaved() {
    if (!cfg_) return;
    uint32_t col = picker_.rgb & 0xFFFFFFu;
    int count = std::clamp(cfg_->savedKbColorCount, 0, 9);
    for (int i = 0; i < count; ++i) {
        if ((cfg_->savedKbColors[i] & 0xFFFFFFu) == col) {
            return;
        }
    }
    if (count < 9) {
        cfg_->savedKbColors[count] = col;
        cfg_->savedKbColorCount = count + 1;
    } else {
        for (int i = 0; i < 8; ++i) {
            cfg_->savedKbColors[i] = cfg_->savedKbColors[i + 1];
        }
        cfg_->savedKbColors[8] = col;
    }
    SaveConfig(*cfg_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void KeyboardWindow::OnClickHit(int id) {
    if (!cfg_ || !lighting_) return;

    if (id == HitExperimentalToggle) {
        cfg_->experimentalKbEffects = !cfg_->experimentalKbEffects;
        SaveConfig(*cfg_);
        if ((lighting_->Kind() == KeyboardKind::FourZoneRgb || cfg_->forceEnableKb) && cfg_->activeKbPreset >= 1) {
            KbEffect curEff = ActivePresetRef().effect;
            if (KbEffectIsExperimental(curEff)) {
                if (!lighting_->ApplyActivePreset(*cfg_)) {
                    if (cb_.onShowOsd) cb_.onShowOsd(cb_.user, true, L"Failed to apply keyboard lighting");
                }
            }
        }
        lastStream_ = lighting_->Streamer().Status();
        if (cb_.onStateChanged) cb_.onStateChanged(cb_.user, false);
        UpdateWindowSizeAndCenter(nullptr, false);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    if (id >= HitPresetSegBase && id <= HitPresetSegBase + 4) {
        int seg = id - HitPresetSegBase;
        if (!lighting_->SetPresetAndApply(*cfg_, seg)) {
            if (cb_.onShowOsd) cb_.onShowOsd(cb_.user, true, L"Failed to apply keyboard preset");
        }
        SaveConfig(*cfg_);
        lastStream_ = lighting_->Streamer().Status();
        if (cb_.onStateChanged) cb_.onStateChanged(cb_.user, true);
        UpdateWindowSizeAndCenter(nullptr, false);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    if (id == HitBrightnessDrop) {
        const auto& p = ActivePresetRef();
        DropItem items[2] = {
            { L"Low",  0, p.brightness == 0, false },
            { L"High", 1, p.brightness == 1, false },
        };
        OpenDropdown(TagBrightness, brightDropRect_, items, 2);
        return;
    }

    if (id == HitEffectDrop) {
        const auto& p = ActivePresetRef();
        KbEffect eff = EffectiveEffect(p.effect, cfg_->experimentalKbEffects);
        if (!cfg_->experimentalKbEffects) {
            DropItem items[4] = {
                { L"Static", static_cast<int>(KbEffect::Static), eff == KbEffect::Static, false },
                { L"Breath", static_cast<int>(KbEffect::Breath), eff == KbEffect::Breath, false },
                { L"Smooth", static_cast<int>(KbEffect::Smooth), eff == KbEffect::Smooth, false },
                { L"Wave",   static_cast<int>(KbEffect::Wave),   eff == KbEffect::Wave,   false },
            };
            OpenDropdown(TagEffect, effectDropRect_, items, 4);
        } else {
            DropItem items[15] = {
                { L"STOCK (HARDWARE)",           -1, false, true },
                { L"Static",                     static_cast<int>(KbEffect::Static),      eff == KbEffect::Static,      false },
                { L"Breath",                     static_cast<int>(KbEffect::Breath),      eff == KbEffect::Breath,      false },
                { L"Smooth",                     static_cast<int>(KbEffect::Smooth),      eff == KbEffect::Smooth,      false },
                { L"Wave",                       static_cast<int>(KbEffect::Wave),        eff == KbEffect::Wave,        false },
                { L"EXPERIMENTAL (SOFTWARE)",    -2, false, true },
                { L"Lightning (Experimental)",   static_cast<int>(KbEffect::Lightning),   eff == KbEffect::Lightning,   false },
                { L"Ambient (Experimental)",     static_cast<int>(KbEffect::Ambient),     eff == KbEffect::Ambient,     false },
                { L"Smooth Wave (Experimental)", static_cast<int>(KbEffect::SmoothWave),  eff == KbEffect::SmoothWave,  false },
                { L"Swipe (Experimental)",       static_cast<int>(KbEffect::Swipe),       eff == KbEffect::Swipe,       false },
                { L"Disco (Experimental)",       static_cast<int>(KbEffect::Disco),       eff == KbEffect::Disco,       false },
                { L"Christmas (Experimental)",   static_cast<int>(KbEffect::Christmas),   eff == KbEffect::Christmas,   false },
                { L"Fade (Experimental)",        static_cast<int>(KbEffect::Fade),        eff == KbEffect::Fade,        false },
                { L"Ripple (Experimental)",      static_cast<int>(KbEffect::Ripple),      eff == KbEffect::Ripple,      false },
                { L"Temperature (Experimental)", static_cast<int>(KbEffect::Temperature), eff == KbEffect::Temperature, false },
            };
            OpenDropdown(TagEffect, effectDropRect_, items, 15);
        }
        return;
    }

    if (id == HitSpeedDrop) {
        const auto& p = ActivePresetRef();
        DropItem items[4] = {
            { L"1", 1, p.speed == 1, false },
            { L"2", 2, p.speed == 2, false },
            { L"3", 3, p.speed == 3, false },
            { L"4", 4, p.speed == 4, false },
        };
        OpenDropdown(TagSpeed, speedDropRect_, items, 4);
        return;
    }

    if (id == HitDirectionDrop) {
        const auto& p = ActivePresetRef();
        DropItem items[2] = {
            { L"Left",  0, p.direction == 0, false },
            { L"Right", 1, p.direction == 1, false },
        };
        OpenDropdown(TagDirection, dirDropRect_, items, 2);
        return;
    }

    if (id == HitTargetFpsDrop) {
        const auto& p = ActivePresetRef();
        DropItem items[3] = {
            { L"15 FPS", 15, p.targetFps == 15, false },
            { L"30 FPS", 30, p.targetFps == 30, false },
            { L"60 FPS", 60, p.targetFps == 60, false },
        };
        OpenDropdown(TagTargetFps, fpsDropRect_, items, 3);
        return;
    }

    if (id == HitPauseBatteryToggle) {
        ActivePresetRef().pauseOnBattery = !ActivePresetRef().pauseOnBattery;
        SaveAndApplyActive(false);
        return;
    }

    if (id >= HitZoneBase && id < HitZoneBase + 4) {
        OpenColorPicker(id - HitZoneBase);
        return;
    }

    if (id == HitSaveProfile) {
        HandleSaveProfile();
        return;
    }

    if (id == HitLoadProfile) {
        HandleLoadProfile();
        return;
    }

    if (id == HitWhiteBrightDrop) {
        if (caps_.whiteBacklightMaxLevel <= 1) {
            DropItem items[2] = {
                { L"Off", 0, whiteLevel_ == 0, false },
                { L"On",  1, whiteLevel_ >= 1, false },
            };
            OpenDropdown(TagWhiteLevel, whiteDropRect_, items, 2);
        } else {
            DropItem items[3] = {
                { L"Off",  0, whiteLevel_ == 0, false },
                { L"Low",  1, whiteLevel_ == 1, false },
                { L"High", 2, whiteLevel_ >= 2, false },
            };
            OpenDropdown(TagWhiteLevel, whiteDropRect_, items, 3);
        }
        return;
    }

    if (id == HitPortsLightToggle) {
        bool target = !portsLightOn_;
        if (lighting_->SetPortsLight(target)) {
            portsLightOn_ = target;
        } else {
            if (cb_.onShowOsd) cb_.onShowOsd(cb_.user, true, L"Failed to update Ports Backlight");
            lighting_->GetPortsLight(portsLightOn_);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    if (id == HitLogoLightToggle) {
        bool target = !logoLightOn_;
        if (lighting_->SetLogoLight(target)) {
            logoLightOn_ = target;
        } else {
            if (cb_.onShowOsd) cb_.onShowOsd(cb_.user, true, L"Failed to update Panel Logo Backlight");
            lighting_->GetLogoLight(logoLightOn_);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    if (id == HitPowerLedToggle) {
        bool target = !powerLedOn_;
        if (lighting_->SetPowerLed(target)) {
            powerLedOn_ = target;
        } else {
            if (cb_.onShowOsd) cb_.onShowOsd(cb_.user, true, L"Failed to update Power Button LED");
            lighting_->GetPowerLed(powerLedOn_);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
}

void KeyboardWindow::OnSelectDropdown(DropTag tag, int value) {
    if (!cfg_ || !lighting_) return;

    if (tag == TagWhiteLevel) {
        if (lighting_->SetBacklightLevel(value, cfg_)) {
            whiteLevel_ = value;
            if (cb_.onStateChanged) cb_.onStateChanged(cb_.user, true);
        } else {
            if (cb_.onShowOsd) cb_.onShowOsd(cb_.user, true, L"Failed to set keyboard backlight");
            lighting_->GetBacklightLevel(whiteLevel_);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    auto& p = ActivePresetRef();
    switch (tag) {
        case TagBrightness:
            p.brightness = (value == 0) ? 0 : 1;
            if (lighting_->Kind() == KeyboardKind::SpectrumBasic) {
                SaveConfig(*cfg_);
                int lvl = (cfg_->activeKbPreset == 0) ? 0 : (p.brightness == 0 ? 1 : 2);
                if (!lighting_->SetBacklightLevel(lvl, cfg_)) {
                    if (cb_.onShowOsd) cb_.onShowOsd(cb_.user, true, L"Failed to set keyboard brightness");
                }
                if (cb_.onStateChanged) cb_.onStateChanged(cb_.user, true);
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
            SaveAndApplyActive(true);
            return;

        case TagEffect:
            p.effect = static_cast<KbEffect>(value);
            SaveAndApplyActive(false);
            return;

        case TagSpeed:
            p.speed = (value < 1) ? 1 : (value > 4 ? 4 : value);
            SaveAndApplyActive(false);
            return;

        case TagDirection:
            p.direction = (value == 0) ? 0 : 1;
            SaveAndApplyActive(false);
            return;

        case TagTargetFps:
            p.targetFps = (value == 15 || value == 60) ? value : 30;
            SaveAndApplyActive(false);
            return;

        default:
            break;
    }
}

void KeyboardWindow::HandleSaveProfile() {
    if (!cfg_) return;
    wchar_t path[MAX_PATH] = L"keyboard_profile.ini";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Keyboard Profile (*.ini)\0*.ini\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"ini";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn)) {
        if (SaveKeyboardPresetFile(path, ActivePresetRef())) {
            if (cb_.onShowOsd) cb_.onShowOsd(cb_.user, false, L"Keyboard profile saved");
        } else {
            if (cb_.onShowOsd) cb_.onShowOsd(cb_.user, true, L"Failed to save keyboard profile");
        }
    }
}

void KeyboardWindow::HandleLoadProfile() {
    if (!cfg_) return;
    wchar_t path[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Keyboard Profile (*.ini)\0*.ini\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        KeyboardPresetData loaded = ActivePresetRef();
        if (!LoadKeyboardPresetFile(path, loaded)) {
            if (cb_.onShowOsd) cb_.onShowOsd(cb_.user, true, L"Invalid keyboard profile file");
            return;
        }
        if (cfg_->activeKbPreset == 0) {
            cfg_->activeKbPreset = 1;
        }
        if (KbEffectIsExperimental(loaded.effect) && !cfg_->experimentalKbEffects) {
            cfg_->experimentalKbEffects = true;
        }
        ActivePresetRef() = loaded;
        SaveAndApplyActive(true);
    }
}

void KeyboardWindow::DrawDropdownButton(
    const D2D1_RECT_F& r,
    const wchar_t* label,
    bool hovered,
    bool open,
    bool enabled,
    ID2D1SolidColorBrush* bFill,
    ID2D1SolidColorBrush* bFillHover,
    ID2D1SolidColorBrush* bBorder,
    ID2D1SolidColorBrush* bBorderHover,
    ID2D1SolidColorBrush* bText,
    ID2D1SolidColorBrush* bMuted) {
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, 6.0f, 6.0f);
    rt_->FillRoundedRectangle(rr, (enabled && (hovered || open)) ? bFillHover : bFill);
    rt_->DrawRoundedRectangle(rr, (enabled && (hovered || open)) ? bBorderHover : bBorder, 0.9f);

    D2D1_RECT_F textR = D2D1::RectF(r.left + 12.0f, r.top, r.right - 26.0f, r.bottom);
    rt_->DrawTextW(label, static_cast<UINT32>(wcslen(label)), labelFmt_, textR, enabled ? bText : bMuted);
    icons_.Draw(d2dFactory_, rt_, open ? LucideIcon::ChevronUp : LucideIcon::ChevronDown,
                r.right - 20.0f, (r.top + r.bottom - 12.0f) * 0.5f, 12.0f,
                enabled ? bMuted : bBorder, 1.6f);
}

void KeyboardWindow::DrawToggleSwitch(
    const D2D1_RECT_F& r,
    bool on,
    bool enabled,
    ID2D1SolidColorBrush* bTrackOff,
    ID2D1SolidColorBrush* bTrackOn,
    ID2D1SolidColorBrush* bBorder,
    ID2D1SolidColorBrush* bKnobOff,
    ID2D1SolidColorBrush* bKnobOn) {
    float h = r.bottom - r.top;
    float rad = h * 0.5f;
    D2D1_ROUNDED_RECT track = D2D1::RoundedRect(r, rad, rad);
    rt_->FillRoundedRectangle(track, (on && enabled) ? bTrackOn : bTrackOff);
    rt_->DrawRoundedRectangle(track, (on && enabled) ? bTrackOn : bBorder, 0.9f);

    float knobR = rad - 3.0f;
    float cx = on ? (r.right - rad) : (r.left + rad);
    float cy = (r.top + r.bottom) * 0.5f;
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), knobR, knobR),
                     (on && enabled) ? bKnobOn : bKnobOff);
}

void KeyboardWindow::RenderColorPicker(
    ID2D1SolidColorBrush* bFg,
    ID2D1SolidColorBrush* bSubText,
    ID2D1SolidColorBrush* bMuted,
    ID2D1SolidColorBrush* bRow,
    ID2D1SolidColorBrush* bHover,
    ID2D1SolidColorBrush* bBorder,
    ID2D1SolidColorBrush* bBorderHov) {
    if (!picker_.open) return;

    auto makeBrush = [&](UINT32 rgb, float a = 1.0f) -> ID2D1SolidColorBrush* {
        ID2D1SolidColorBrush* b = nullptr;
        rt_->CreateSolidColorBrush(D2D1::ColorF(rgb, a), &b);
        return b;
    };

    const D2D1_RECT_F& r = picker_.popupRect;
    ID2D1SolidColorBrush* bShadow = makeBrush(0x000000, 0.62f);
    ID2D1SolidColorBrush* bPopBg  = makeBrush(0x161619, 1.0f);
    ID2D1SolidColorBrush* bPillBg = makeBrush(0x222228, 1.0f);
    ID2D1SolidColorBrush* bWhite  = makeBrush(0xFFFFFF, 1.0f);

    if (bShadow) {
        rt_->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(r.left - 2.0f, r.top + 3.0f, r.right + 2.0f, r.bottom + 7.0f), 11.0f, 11.0f),
            bShadow);
    }
    if (bPopBg) {
        rt_->FillRoundedRectangle(D2D1::RoundedRect(r, 10.0f, 10.0f), bPopBg);
    }
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(r, 10.0f, 10.0f), bBorderHov, 1.0f);

    // Title & close X
    rt_->DrawTextW(L"Color Picker", 12, cardTitleFmt_,
                   D2D1::RectF(r.left + 14.0f, r.top + 10.0f, picker_.closeRect.left - 6.0f, r.top + 34.0f), bFg);
    if (picker_.hoverClose) {
        rt_->FillRoundedRectangle(D2D1::RoundedRect(picker_.closeRect, 5.0f, 5.0f), bHover);
    }
    icons_.Draw(d2dFactory_, rt_, LucideIcon::X,
                picker_.closeRect.left + 5.0f, picker_.closeRect.top + 5.0f, 14.0f,
                picker_.hoverClose ? bFg : bSubText, 1.7f);

    // 2D SV Gradient Field (rounded)
    {
        const D2D1_RECT_F& sv = picker_.svRect;
        ID2D1RoundedRectangleGeometry* svGeo = nullptr;
        if (SUCCEEDED(d2dFactory_->CreateRoundedRectangleGeometry(D2D1::RoundedRect(sv, 8.0f, 8.0f), &svGeo)) && svGeo) {
            uint32_t pureHue = HsvToRgb(picker_.h, 1.0f, 1.0f);
            ID2D1SolidColorBrush* hueB = makeBrush(pureHue);
            if (hueB) {
                rt_->FillGeometry(svGeo, hueB);
                hueB->Release();
            }

            D2D1_GRADIENT_STOP wStops[2] = {
                { 0.0f, D2D1::ColorF(0xFFFFFF, 1.0f) },
                { 1.0f, D2D1::ColorF(0xFFFFFF, 0.0f) },
            };
            ID2D1GradientStopCollection* wCol = nullptr;
            if (SUCCEEDED(rt_->CreateGradientStopCollection(wStops, 2, &wCol)) && wCol) {
                ID2D1LinearGradientBrush* wGrad = nullptr;
                if (SUCCEEDED(rt_->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(D2D1::Point2F(sv.left, sv.top), D2D1::Point2F(sv.right, sv.top)),
                        wCol, &wGrad)) && wGrad) {
                    rt_->FillGeometry(svGeo, wGrad);
                    wGrad->Release();
                }
                wCol->Release();
            }

            D2D1_GRADIENT_STOP kStops[2] = {
                { 0.0f, D2D1::ColorF(0x000000, 0.0f) },
                { 1.0f, D2D1::ColorF(0x000000, 1.0f) },
            };
            ID2D1GradientStopCollection* kCol = nullptr;
            if (SUCCEEDED(rt_->CreateGradientStopCollection(kStops, 2, &kCol)) && kCol) {
                ID2D1LinearGradientBrush* kGrad = nullptr;
                if (SUCCEEDED(rt_->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(D2D1::Point2F(sv.left, sv.top), D2D1::Point2F(sv.left, sv.bottom)),
                        kCol, &kGrad)) && kGrad) {
                    rt_->FillGeometry(svGeo, kGrad);
                    kGrad->Release();
                }
                kCol->Release();
            }

            rt_->DrawGeometry(svGeo, bBorder, 0.8f);
            svGeo->Release();
        }

        // White circular ring thumb
        float tx = sv.left + picker_.s * (sv.right - sv.left);
        float ty = sv.top + (1.0f - picker_.v) * (sv.bottom - sv.top);
        if (bShadow) {
            rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(tx, ty + 0.8f), 6.8f, 6.8f), bShadow, 2.2f);
        }
        if (bWhite) {
            rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(tx, ty), 6.2f, 6.2f), bWhite, 2.4f);
        }
    }

    // Rainbow Hue Slider Pill
    {
        const D2D1_RECT_F& hr = picker_.hueRect;
        float rad = (hr.bottom - hr.top) * 0.5f;
        ID2D1RoundedRectangleGeometry* hueGeo = nullptr;
        if (SUCCEEDED(d2dFactory_->CreateRoundedRectangleGeometry(D2D1::RoundedRect(hr, rad, rad), &hueGeo)) && hueGeo) {
            D2D1_GRADIENT_STOP hStops[7] = {
                { 0.000f, D2D1::ColorF(0xFF0000, 1.0f) },
                { 0.167f, D2D1::ColorF(0xFFFF00, 1.0f) },
                { 0.333f, D2D1::ColorF(0x00FF00, 1.0f) },
                { 0.500f, D2D1::ColorF(0x00FFFF, 1.0f) },
                { 0.667f, D2D1::ColorF(0x0000FF, 1.0f) },
                { 0.833f, D2D1::ColorF(0xFF00FF, 1.0f) },
                { 1.000f, D2D1::ColorF(0xFF0000, 1.0f) },
            };
            ID2D1GradientStopCollection* hCol = nullptr;
            if (SUCCEEDED(rt_->CreateGradientStopCollection(hStops, 7, &hCol)) && hCol) {
                ID2D1LinearGradientBrush* hGrad = nullptr;
                if (SUCCEEDED(rt_->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(D2D1::Point2F(hr.left, hr.top), D2D1::Point2F(hr.right, hr.top)),
                        hCol, &hGrad)) && hGrad) {
                    rt_->FillGeometry(hueGeo, hGrad);
                    hGrad->Release();
                }
                hCol->Release();
            }
            hueGeo->Release();
        }

        float ht = std::clamp(picker_.h / 360.0f, 0.0f, 1.0f);
        float hx = hr.left + ht * (hr.right - hr.left);
        float hy = (hr.top + hr.bottom) * 0.5f;
        uint32_t pureHue = HsvToRgb(picker_.h, 1.0f, 1.0f);
        ID2D1SolidColorBrush* thumbFill = makeBrush(pureHue);
        if (bShadow) {
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(hx, hy + 0.8f), 8.2f, 8.2f), bShadow);
        }
        if (bWhite) {
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(hx, hy), 7.6f, 7.6f), bWhite);
        }
        if (thumbFill) {
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(hx, hy), 4.8f, 4.8f), thumbFill);
            thumbFill->Release();
        }
    }

    // Mode Dropdown Trigger (RGB / HEX) + Native Selectable Value Inputs
    {
        bool modeHot = picker_.hoverMode || picker_.modeDropOpen;
        D2D1_ROUNDED_RECT modeRR = D2D1::RoundedRect(picker_.modeBtnRect, 6.0f, 6.0f);
        rt_->FillRoundedRectangle(modeRR, modeHot ? bHover : bPillBg);
        rt_->DrawRoundedRectangle(modeRR, modeHot ? bBorderHov : bBorder, 0.9f);
        const wchar_t* modeLbl = (picker_.mode == ColorInputMode::Rgb) ? L"RGB" : L"HEX";
        rt_->DrawTextW(modeLbl, 3, btnFmt_,
                       D2D1::RectF(picker_.modeBtnRect.left + 10.0f, picker_.modeBtnRect.top,
                                   picker_.modeBtnRect.right - 20.0f, picker_.modeBtnRect.bottom),
                       bFg);
        icons_.Draw(d2dFactory_, rt_,
                    picker_.modeDropOpen ? LucideIcon::ChevronUp : LucideIcon::ChevronDown,
                    picker_.modeBtnRect.right - 18.0f,
                    (picker_.modeBtnRect.top + picker_.modeBtnRect.bottom - 11.0f) * 0.5f,
                    11.0f, bSubText, 1.6f);

        if (picker_.mode == ColorInputMode::Rgb) {
            D2D1_RECT_F groupR = D2D1::RectF(picker_.rgbRects[0].left, picker_.rgbRects[0].top,
                                             picker_.rgbRects[2].right, picker_.rgbRects[2].bottom);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(groupR, 6.0f, 6.0f), bRow);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(groupR, 6.0f, 6.0f), bBorder, 0.9f);

            int vals[3] = {
                static_cast<int>((picker_.rgb >> 16) & 0xFFu),
                static_cast<int>((picker_.rgb >> 8) & 0xFFu),
                static_cast<int>(picker_.rgb & 0xFFu)
            };
            for (int i = 0; i < 3; ++i) {
                if (i > 0) {
                    rt_->DrawLine(D2D1::Point2F(picker_.rgbRects[i].left, groupR.top + 4.0f),
                                  D2D1::Point2F(picker_.rgbRects[i].left, groupR.bottom - 4.0f),
                                  bBorder, 0.8f);
                }
                if (picker_.activeField == i) {
                    rt_->DrawRoundedRectangle(D2D1::RoundedRect(picker_.rgbRects[i], 5.0f, 5.0f), bFg, 1.1f);
                }
                if (!editHwnds_[i] || !IsWindowVisible(editHwnds_[i])) {
                    wchar_t txt[16] = {};
                    swprintf_s(txt, 16, L"%d", vals[i]);
                    rt_->DrawTextW(txt, static_cast<UINT32>(wcslen(txt)), labelCenterFmt_, picker_.rgbRects[i], bFg);
                }
            }
        } else {
            D2D1_ROUNDED_RECT hexRR = D2D1::RoundedRect(picker_.hexRect, 6.0f, 6.0f);
            rt_->FillRoundedRectangle(hexRR, bRow);
            rt_->DrawRoundedRectangle(hexRR, picker_.activeField == 3 ? bFg : bBorder, picker_.activeField == 3 ? 1.1f : 0.9f);
            if (!editHwnds_[3] || !IsWindowVisible(editHwnds_[3])) {
                wchar_t txt[16] = {};
                swprintf_s(txt, 16, L"#%06X", picker_.rgb & 0xFFFFFFu);
                rt_->DrawTextW(txt, static_cast<UINT32>(wcslen(txt)), labelCenterFmt_, picker_.hexRect, bFg);
            }
        }
    }

    // Saved Colors Row + Lucide Plus (+)
    {
        const float ix = r.left + 14.0f;
        rt_->DrawTextW(L"Saved Colors", 12, labelFmt_,
                       D2D1::RectF(ix, r.top + 245.0f, picker_.addColorRect.left - 6.0f, r.top + 265.0f), bSubText);
        if (picker_.hoverAdd) {
            rt_->FillRoundedRectangle(D2D1::RoundedRect(picker_.addColorRect, 4.0f, 4.0f), bHover);
        }
        icons_.Draw(d2dFactory_, rt_, LucideIcon::Plus,
                    picker_.addColorRect.left + 4.5f, picker_.addColorRect.top + 4.5f, 13.0f,
                    picker_.hoverAdd ? bFg : bSubText, 1.7f);

        int count = cfg_ ? std::clamp(cfg_->savedKbColorCount, 0, 9) : 0;
        for (int i = 0; i < count; ++i) {
            const D2D1_RECT_F& sr = picker_.swatchRects[i];
            float cx = (sr.left + sr.right) * 0.5f;
            float cy = (sr.top + sr.bottom) * 0.5f;
            uint32_t col = cfg_->savedKbColors[i] & 0xFFFFFFu;
            bool selected = (col == (picker_.rgb & 0xFFFFFFu));
            bool hov = (picker_.hoverSwatch == i);

            if (selected) {
                rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 10.2f, 10.2f), bFg, 1.5f);
            } else if (hov) {
                rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 9.8f, 9.8f), bBorderHov, 1.2f);
            }

            ID2D1SolidColorBrush* swB = makeBrush(col);
            if (swB) {
                rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), selected ? 7.6f : 8.6f, selected ? 7.6f : 8.6f), swB);
                swB->Release();
            }
        }
    }

    // Inline RGB / HEX Dropdown Menu (on top of Saved Colors row)
    if (picker_.modeDropOpen) {
        const D2D1_RECT_F& dr = picker_.modeDropRect;
        if (bShadow) {
            rt_->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(dr.left + 1.5f, dr.top + 2.5f, dr.right + 1.5f, dr.bottom + 3.0f), 7.0f, 7.0f),
                bShadow);
        }
        ID2D1SolidColorBrush* bDropBg  = makeBrush(0x141416, 1.0f);
        ID2D1SolidColorBrush* bDropHov = makeBrush(0x222227, 1.0f);
        if (bDropBg) {
            rt_->FillRoundedRectangle(D2D1::RoundedRect(dr, 7.0f, 7.0f), bDropBg);
        }
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(dr, 7.0f, 7.0f), bBorderHov, 1.0f);

        static const wchar_t* kModes[2] = { L"RGB", L"HEX" };
        const int selIdx = (picker_.mode == ColorInputMode::Rgb) ? 0 : 1;
        for (int i = 0; i < 2; ++i) {
            float iy = dr.top + 4.0f + static_cast<float>(i) * kDropItemH;
            D2D1_RECT_F itemR = D2D1::RectF(dr.left + 4.0f, iy, dr.right - 4.0f, iy + kDropItemH);
            bool hov = (picker_.modeDropHover == i);
            bool sel = (selIdx == i);
            if (hov && bDropHov) {
                rt_->FillRoundedRectangle(D2D1::RoundedRect(itemR, 5.0f, 5.0f), bDropHov);
            }
            if (sel) {
                icons_.Draw(d2dFactory_, rt_, LucideIcon::Check,
                            itemR.left + 5.0f, itemR.top + (kDropItemH - 11.0f) * 0.5f, 11.0f, bFg, 1.8f);
            }
            rt_->DrawTextW(kModes[i], 3, labelFmt_,
                           D2D1::RectF(itemR.left + 20.0f, itemR.top, itemR.right - 4.0f, itemR.bottom),
                           (hov || sel) ? bFg : bSubText);
        }
        UiSafeRelease(bDropBg);
        UiSafeRelease(bDropHov);
    }

    UiSafeRelease(bShadow);
    UiSafeRelease(bPopBg);
    UiSafeRelease(bPillBg);
    UiSafeRelease(bWhite);
    (void)bMuted;
}

void KeyboardWindow::Render() {
    if (!EnsureD2D()) return;

    hitCount_ = 0;

    rt_->BeginDraw();
    rt_->Clear(D2D1::ColorF(0x0B0B0C));

    auto makeBrush = [&](UINT32 rgb, float a = 1.0f) -> ID2D1SolidColorBrush* {
        ID2D1SolidColorBrush* b = nullptr;
        rt_->CreateSolidColorBrush(D2D1::ColorF(rgb, a), &b);
        return b;
    };

    ID2D1SolidColorBrush* bFg         = makeBrush(0xF4F4F5);
    ID2D1SolidColorBrush* bSubText    = makeBrush(0xA1A1AA);
    ID2D1SolidColorBrush* bMuted      = makeBrush(0x71717A);
    ID2D1SolidColorBrush* bCard       = makeBrush(0x141416);
    ID2D1SolidColorBrush* bRow        = makeBrush(0x0F0F11);
    ID2D1SolidColorBrush* bHover      = makeBrush(0x1D1D21);
    ID2D1SolidColorBrush* bBorder     = makeBrush(0x26262B);
    ID2D1SolidColorBrush* bBorderHov  = makeBrush(0x3F3F46);
    ID2D1SolidColorBrush* bInvFill    = makeBrush(0xF4F4F5);
    ID2D1SolidColorBrush* bInvText    = makeBrush(0x0B0B0C);
    ID2D1SolidColorBrush* bWarn       = makeBrush(0xF59E0B);
    ID2D1SolidColorBrush* bDropBg     = makeBrush(0x141416);
    ID2D1SolidColorBrush* bDropHover  = makeBrush(0x222227);

    D2D1::Matrix3x2F scrollTx = D2D1::Matrix3x2F::Translation(0.0f, -scrollYDip_);
    rt_->SetTransform(scrollTx);

    const float cardL = kOuterPad;
    const float cardR = kWinClientW - kOuterPad;
    const float innerL = cardL + kCardPad;
    const float innerR = cardR - kCardPad;
    const float innerW = innerR - innerL;
    float y = kOuterPad;

    KeyboardKind kind = lighting_ ? lighting_->Kind() : KeyboardKind::None;
    if (cfg_ && cfg_->forceEnableKb && kind == KeyboardKind::None) {
        kind = KeyboardKind::FourZoneRgb;
    }

    // 1. Keyboard Backlight Card
    if (kind == KeyboardKind::None) {
        float cardH = kCardPad + kHeaderH + 8.0f + 20.0f + kCardPad;
        D2D1_ROUNDED_RECT cardRR = D2D1::RoundedRect(D2D1::RectF(cardL, y, cardR, y + cardH), 8.0f, 8.0f);
        rt_->FillRoundedRectangle(cardRR, bCard);
        rt_->DrawRoundedRectangle(cardRR, bBorder, 0.9f);
        float cy = y + kCardPad;
        rt_->DrawTextW(L"Keyboard Backlight", 18, cardTitleFmt_,
                       D2D1::RectF(innerL, cy, innerR, cy + kHeaderH), bFg);
        cy += kHeaderH + 8.0f;
        const wchar_t* noneMsg = L"No controllable keyboard backlight detected on this system.";
        rt_->DrawTextW(noneMsg, static_cast<UINT32>(wcslen(noneMsg)), labelFmt_,
                       D2D1::RectF(innerL, cy, innerR, cy + 20.0f), bMuted);
        y += cardH;
    } else if (kind == KeyboardKind::WhiteOnly) {
        float cardH = kCardPad + kHeaderH + kRowGap + kRowH + kCardPad;
        D2D1_ROUNDED_RECT cardRR = D2D1::RoundedRect(D2D1::RectF(cardL, y, cardR, y + cardH), 8.0f, 8.0f);
        rt_->FillRoundedRectangle(cardRR, bCard);
        rt_->DrawRoundedRectangle(cardRR, bBorder, 0.9f);
        float cy = y + kCardPad;
        rt_->DrawTextW(L"Keyboard Backlight", 18, cardTitleFmt_,
                       D2D1::RectF(innerL, cy, innerR, cy + kHeaderH), bFg);
        cy += kHeaderH + kRowGap;

        D2D1_RECT_F rowR = D2D1::RectF(innerL, cy, innerR, cy + kRowH);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(rowR, 6.0f, 6.0f), bRow);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(rowR, 6.0f, 6.0f), bBorder, 0.9f);
        icons_.Draw(d2dFactory_, rt_, LucideIcon::Sun, rowR.left + 12.0f, rowR.top + 12.0f, 16.0f, bSubText, 1.6f);
        rt_->DrawTextW(L"Brightness", 10, labelFmt_,
                       D2D1::RectF(rowR.left + 36.0f, rowR.top, rowR.right - 160.0f, rowR.bottom), bFg);
        whiteDropRect_ = D2D1::RectF(rowR.right - 140.0f, rowR.top + 5.0f, rowR.right - 6.0f, rowR.bottom - 5.0f);
        const wchar_t* lbl = (whiteLevel_ == 0) ? L"Off"
                           : ((caps_.whiteBacklightMaxLevel <= 1) ? L"On"
                              : (whiteLevel_ == 1 ? L"Low" : L"High"));
        DrawDropdownButton(whiteDropRect_, lbl, hoverId_ == HitWhiteBrightDrop,
                           dropdown_.open && dropdown_.tag == TagWhiteLevel, true,
                           bCard, bHover, bBorder, bBorderHov, bFg, bMuted);
        AddHit(HitWhiteBrightDrop, whiteDropRect_, true);
        y += cardH;
    } else if (kind == KeyboardKind::SpectrumBasic) {
        float cardH = kCardPad + kHeaderH + kRowGap + kSegH + kRowGap + kRowH + kCardPad;
        D2D1_ROUNDED_RECT cardRR = D2D1::RoundedRect(D2D1::RectF(cardL, y, cardR, y + cardH), 8.0f, 8.0f);
        rt_->FillRoundedRectangle(cardRR, bCard);
        rt_->DrawRoundedRectangle(cardRR, bBorder, 0.9f);
        float cy = y + kCardPad;
        rt_->DrawTextW(L"Keyboard Backlight", 18, cardTitleFmt_,
                       D2D1::RectF(innerL, cy, innerR, cy + kHeaderH), bFg);
        cy += kHeaderH + kRowGap;

        static const wchar_t* kPresets[5] = { L"Off", L"Preset 1", L"Preset 2", L"Preset 3", L"Preset 4" };
        D2D1_RECT_F segR = D2D1::RectF(innerL, cy, innerR, cy + kSegH);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(segR, 6.0f, 6.0f), bRow);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(segR, 6.0f, 6.0f), bBorder, 0.9f);
        float segW = (innerW - 6.0f) / 5.0f;
        int activePreset = cfg_ ? cfg_->activeKbPreset : 0;
        for (int i = 0; i < 5; ++i) {
            D2D1_RECT_F itemR = D2D1::RectF(segR.left + 3.0f + segW * static_cast<float>(i), segR.top + 3.0f,
                                            segR.left + 3.0f + segW * static_cast<float>(i + 1), segR.bottom - 3.0f);
            bool act = (activePreset == i);
            bool hov = (hoverId_ == HitPresetSegBase + i);
            if (act) rt_->FillRoundedRectangle(D2D1::RoundedRect(itemR, 4.0f, 4.0f), bInvFill);
            else if (hov) rt_->FillRoundedRectangle(D2D1::RoundedRect(itemR, 4.0f, 4.0f), bHover);
            rt_->DrawTextW(kPresets[i], static_cast<UINT32>(wcslen(kPresets[i])), segFmt_, itemR,
                           act ? bInvText : (hov ? bFg : bSubText));
            AddHit(HitPresetSegBase + i, itemR, true);
        }
        cy += kSegH + kRowGap;

        bool isOff = (activePreset == 0);
        const auto& p = ActivePresetRef();
        D2D1_RECT_F rowR = D2D1::RectF(innerL, cy, innerR, cy + kRowH);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(rowR, 6.0f, 6.0f), bRow);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(rowR, 6.0f, 6.0f), bBorder, 0.9f);
        icons_.Draw(d2dFactory_, rt_, LucideIcon::Sun, rowR.left + 12.0f, rowR.top + 12.0f, 16.0f,
                    isOff ? bMuted : bSubText, 1.6f);
        rt_->DrawTextW(L"Brightness", 10, labelFmt_,
                       D2D1::RectF(rowR.left + 36.0f, rowR.top, rowR.right - 160.0f, rowR.bottom),
                       isOff ? bMuted : bFg);
        brightDropRect_ = D2D1::RectF(rowR.right - 140.0f, rowR.top + 5.0f, rowR.right - 6.0f, rowR.bottom - 5.0f);
        DrawDropdownButton(brightDropRect_, p.brightness == 0 ? L"Low" : L"High",
                           hoverId_ == HitBrightnessDrop,
                           dropdown_.open && dropdown_.tag == TagBrightness, !isOff,
                           bCard, bHover, bBorder, bBorderHov, bFg, bMuted);
        AddHit(HitBrightnessDrop, brightDropRect_, !isOff);
        y += cardH;
    } else {
        // ---- FourZoneRgb (Landscape Layout Matching img3) ----
        const int activePreset = cfg_ ? cfg_->activeKbPreset : 0;
        const bool isOff = (activePreset == 0);
        const bool expOn = (cfg_ && cfg_->experimentalKbEffects);
        const auto& p = ActivePresetRef();
        const KbEffect eff = EffectiveEffect(p.effect, expOn);
        const bool isExpEff = expOn && KbEffectIsExperimental(eff);
        const bool showExpStatus = isExpEff && !isOff;
        const bool showDirection = KeyboardLighting::EffectSupportsDirection(eff);
        const bool speedEnabled = !isOff && KeyboardLighting::EffectSupportsSpeed(eff);
        const bool zonesEnabled = !isOff && KeyboardLighting::EffectUsesZoneColors(eff);

        float cardH = kCardPad + kHeaderH + kRowGap + kSegH + kRowGap + kRowH + kRowGap + kRowH;
        cardH += kRowGap + kRowH; // Speed (+ Direction)
        if (isExpEff) cardH += kRowGap + kRowH; // Target FPS + Pause on Battery
        cardH += kRowGap + kZoneH; // Zone 1..4
        cardH += kRowGap + kFootH; // Footer
        cardH += kCardPad;

        D2D1_ROUNDED_RECT cardRR = D2D1::RoundedRect(D2D1::RectF(cardL, y, cardR, y + cardH), 8.0f, 8.0f);
        rt_->FillRoundedRectangle(cardRR, bCard);
        rt_->DrawRoundedRectangle(cardRR, bBorder, 0.9f);

        float cy = y + kCardPad;

        // Card header: title left, Experimental toggle right
        rt_->DrawTextW(L"Keyboard Backlight", 18, cardTitleFmt_,
                       D2D1::RectF(innerL, cy, innerR - 150.0f, cy + kHeaderH), bFg);
        D2D1_RECT_F expToggleR = D2D1::RectF(innerR - 38.0f, cy + 2.0f, innerR, cy + 22.0f);
        rt_->DrawTextW(L"Experimental", 12, labelRightFmt_,
                       D2D1::RectF(innerR - 140.0f, cy, expToggleR.left - 10.0f, cy + kHeaderH), bSubText);
        DrawToggleSwitch(expToggleR, expOn, true, bRow, bInvFill, bBorderHov, bSubText, bInvText);
        AddHit(HitExperimentalToggle, expToggleR, true);
        cy += kHeaderH + kRowGap;

        // Segmented preset strip
        static const wchar_t* kPresets[5] = { L"Off", L"Preset 1", L"Preset 2", L"Preset 3", L"Preset 4" };
        D2D1_RECT_F segR = D2D1::RectF(innerL, cy, innerR, cy + kSegH);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(segR, 6.0f, 6.0f), bRow);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(segR, 6.0f, 6.0f), bBorder, 0.9f);
        float segW = (innerW - 6.0f) / 5.0f;
        for (int i = 0; i < 5; ++i) {
            D2D1_RECT_F itemR = D2D1::RectF(segR.left + 3.0f + segW * static_cast<float>(i), segR.top + 3.0f,
                                            segR.left + 3.0f + segW * static_cast<float>(i + 1), segR.bottom - 3.0f);
            bool act = (activePreset == i);
            bool hov = (hoverId_ == HitPresetSegBase + i);
            if (act) rt_->FillRoundedRectangle(D2D1::RoundedRect(itemR, 4.0f, 4.0f), bInvFill);
            else if (hov) rt_->FillRoundedRectangle(D2D1::RoundedRect(itemR, 4.0f, 4.0f), bHover);
            rt_->DrawTextW(kPresets[i], static_cast<UINT32>(wcslen(kPresets[i])), segFmt_, itemR,
                           act ? bInvText : (hov ? bFg : bSubText));
            AddHit(HitPresetSegBase + i, itemR, true);
        }
        cy += kSegH + kRowGap;

        // Brightness row
        {
            D2D1_RECT_F rowR = D2D1::RectF(innerL, cy, innerR, cy + kRowH);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(rowR, 6.0f, 6.0f), bRow);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(rowR, 6.0f, 6.0f), bBorder, 0.9f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::Sun, rowR.left + 12.0f, rowR.top + 12.0f, 16.0f,
                        isOff ? bMuted : bSubText, 1.6f);
            rt_->DrawTextW(L"Brightness", 10, labelFmt_,
                           D2D1::RectF(rowR.left + 36.0f, rowR.top, rowR.right - 160.0f, rowR.bottom),
                           isOff ? bMuted : bFg);
            brightDropRect_ = D2D1::RectF(rowR.right - 140.0f, rowR.top + 5.0f, rowR.right - 6.0f, rowR.bottom - 5.0f);
            DrawDropdownButton(brightDropRect_, p.brightness == 0 ? L"Low" : L"High",
                               hoverId_ == HitBrightnessDrop,
                               dropdown_.open && dropdown_.tag == TagBrightness, !isOff,
                               bCard, bHover, bBorder, bBorderHov, bFg, bMuted);
            AddHit(HitBrightnessDrop, brightDropRect_, !isOff);
            cy += kRowH + kRowGap;
        }

        // Effect row
        {
            D2D1_RECT_F rowR = D2D1::RectF(innerL, cy, innerR, cy + kRowH);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(rowR, 6.0f, 6.0f), bRow);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(rowR, 6.0f, 6.0f), bBorder, 0.9f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::SlidersHorizontal, rowR.left + 12.0f, rowR.top + 12.0f, 16.0f,
                        isOff ? bMuted : bSubText, 1.6f);
            rt_->DrawTextW(L"Effect", 6, labelFmt_,
                           D2D1::RectF(rowR.left + 36.0f, rowR.top, rowR.right - 260.0f, rowR.bottom),
                           isOff ? bMuted : bFg);
            float dropW = isExpEff ? 236.0f : 140.0f;
            effectDropRect_ = D2D1::RectF(rowR.right - dropW - 6.0f, rowR.top + 5.0f, rowR.right - 6.0f, rowR.bottom - 5.0f);
            DrawDropdownButton(effectDropRect_, KeyboardLighting::EffectMenuLabel(eff),
                               hoverId_ == HitEffectDrop,
                               dropdown_.open && dropdown_.tag == TagEffect, !isOff,
                               bCard, bHover, bBorder, bBorderHov, bFg, bMuted);
            AddHit(HitEffectDrop, effectDropRect_, !isOff);
            cy += kRowH + kRowGap;
        }

        // Speed (+ optional Direction side-by-side)
        if (showDirection) {
            float halfW = (innerW - kRowGap) * 0.5f;
            D2D1_RECT_F sR = D2D1::RectF(innerL, cy, innerL + halfW, cy + kRowH);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(sR, 6.0f, 6.0f), bRow);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(sR, 6.0f, 6.0f), bBorder, 0.9f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::Gauge, sR.left + 12.0f, sR.top + 12.0f, 16.0f,
                        speedEnabled ? bSubText : bMuted, 1.6f);
            rt_->DrawTextW(L"Speed", 5, labelFmt_,
                           D2D1::RectF(sR.left + 36.0f, sR.top, sR.right - 104.0f, sR.bottom),
                           speedEnabled ? bFg : bMuted);
            speedDropRect_ = D2D1::RectF(sR.right - 96.0f, sR.top + 5.0f, sR.right - 6.0f, sR.bottom - 5.0f);
            wchar_t spdBuf[8] = {};
            if (speedEnabled) swprintf_s(spdBuf, L"%d", p.speed);
            else wcscpy_s(spdBuf, L"-");
            DrawDropdownButton(speedDropRect_, spdBuf, hoverId_ == HitSpeedDrop,
                               dropdown_.open && dropdown_.tag == TagSpeed, speedEnabled,
                               bCard, bHover, bBorder, bBorderHov, bFg, bMuted);
            AddHit(HitSpeedDrop, speedDropRect_, speedEnabled);

            D2D1_RECT_F dR = D2D1::RectF(innerL + halfW + kRowGap, cy, innerR, cy + kRowH);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(dR, 6.0f, 6.0f), bRow);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(dR, 6.0f, 6.0f), bBorder, 0.9f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::ArrowRight, dR.left + 12.0f, dR.top + 12.0f, 16.0f,
                        isOff ? bMuted : bSubText, 1.6f);
            rt_->DrawTextW(L"Direction", 9, labelFmt_,
                           D2D1::RectF(dR.left + 36.0f, dR.top, dR.right - 116.0f, dR.bottom),
                           isOff ? bMuted : bFg);
            dirDropRect_ = D2D1::RectF(dR.right - 108.0f, dR.top + 5.0f, dR.right - 6.0f, dR.bottom - 5.0f);
            DrawDropdownButton(dirDropRect_, p.direction == 0 ? L"Left" : L"Right",
                               hoverId_ == HitDirectionDrop,
                               dropdown_.open && dropdown_.tag == TagDirection, !isOff,
                               bCard, bHover, bBorder, bBorderHov, bFg, bMuted);
            AddHit(HitDirectionDrop, dirDropRect_, !isOff);
            cy += kRowH + kRowGap;
        } else {
            D2D1_RECT_F sR = D2D1::RectF(innerL, cy, innerR, cy + kRowH);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(sR, 6.0f, 6.0f), bRow);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(sR, 6.0f, 6.0f), bBorder, 0.9f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::Gauge, sR.left + 12.0f, sR.top + 12.0f, 16.0f,
                        speedEnabled ? bSubText : bMuted, 1.6f);
            rt_->DrawTextW(L"Speed", 5, labelFmt_,
                           D2D1::RectF(sR.left + 36.0f, sR.top, sR.right - 160.0f, sR.bottom),
                           speedEnabled ? bFg : bMuted);
            speedDropRect_ = D2D1::RectF(sR.right - 140.0f, sR.top + 5.0f, sR.right - 6.0f, sR.bottom - 5.0f);
            wchar_t spdBuf[8] = {};
            if (speedEnabled) swprintf_s(spdBuf, L"%d", p.speed);
            else wcscpy_s(spdBuf, L"-");
            DrawDropdownButton(speedDropRect_, spdBuf, hoverId_ == HitSpeedDrop,
                               dropdown_.open && dropdown_.tag == TagSpeed, speedEnabled,
                               bCard, bHover, bBorder, bBorderHov, bFg, bMuted);
            AddHit(HitSpeedDrop, speedDropRect_, speedEnabled);
            cy += kRowH + kRowGap;
        }

        // Target FPS + Pause on Battery (experimental effects only)
        if (isExpEff) {
            float halfW = (innerW - kRowGap) * 0.5f;
            D2D1_RECT_F fR = D2D1::RectF(innerL, cy, innerL + halfW, cy + kRowH);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(fR, 6.0f, 6.0f), bRow);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(fR, 6.0f, 6.0f), bBorder, 0.9f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::Cpu, fR.left + 12.0f, fR.top + 12.0f, 16.0f,
                        isOff ? bMuted : bSubText, 1.6f);
            rt_->DrawTextW(L"Target FPS", 10, labelFmt_,
                           D2D1::RectF(fR.left + 36.0f, fR.top, fR.right - 116.0f, fR.bottom),
                           isOff ? bMuted : bFg);
            fpsDropRect_ = D2D1::RectF(fR.right - 108.0f, fR.top + 5.0f, fR.right - 6.0f, fR.bottom - 5.0f);
            wchar_t fpsBuf[16] = {};
            swprintf_s(fpsBuf, L"%d FPS", p.targetFps);
            DrawDropdownButton(fpsDropRect_, fpsBuf, hoverId_ == HitTargetFpsDrop,
                               dropdown_.open && dropdown_.tag == TagTargetFps, !isOff,
                               bCard, bHover, bBorder, bBorderHov, bFg, bMuted);
            AddHit(HitTargetFpsDrop, fpsDropRect_, !isOff);

            D2D1_RECT_F bR = D2D1::RectF(innerL + halfW + kRowGap, cy, innerR, cy + kRowH);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(bR, 6.0f, 6.0f), bRow);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(bR, 6.0f, 6.0f), bBorder, 0.9f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::BatteryCharging, bR.left + 12.0f, bR.top + 12.0f, 16.0f,
                        isOff ? bMuted : bSubText, 1.6f);
            rt_->DrawTextW(L"Pause on Battery", 16, labelFmt_,
                           D2D1::RectF(bR.left + 36.0f, bR.top, bR.right - 56.0f, bR.bottom),
                           isOff ? bMuted : bFg);
            D2D1_RECT_F togR = D2D1::RectF(bR.right - 48.0f, bR.top + 10.0f, bR.right - 10.0f, bR.top + 30.0f);
            DrawToggleSwitch(togR, p.pauseOnBattery, !isOff, bCard, bInvFill, bBorderHov, bSubText, bInvText);
            AddHit(HitPauseBatteryToggle, togR, !isOff);
            cy += kRowH + kRowGap;
        }

        // Zone 1..4 swatches
        {
            float zW = (innerW - kRowGap * 3.0f) / 4.0f;
            static const wchar_t* kZoneNames[4] = { L"Zone 1", L"Zone 2", L"Zone 3", L"Zone 4" };
            for (int i = 0; i < 4; ++i) {
                float zl = innerL + static_cast<float>(i) * (zW + kRowGap);
                D2D1_RECT_F zR = D2D1::RectF(zl, cy, zl + zW, cy + kZoneH);
                zoneRects_[i] = zR;
                bool hov = zonesEnabled && (hoverId_ == HitZoneBase + i || (picker_.open && picker_.zoneIdx == i));
                rt_->FillRoundedRectangle(D2D1::RoundedRect(zR, 6.0f, 6.0f), hov ? bHover : bRow);
                rt_->DrawRoundedRectangle(D2D1::RoundedRect(zR, 6.0f, 6.0f), hov ? bBorderHov : bBorder, 0.9f);
                rt_->DrawTextW(kZoneNames[i], 6, labelFmt_,
                               D2D1::RectF(zR.left + 12.0f, zR.top, zR.right - 38.0f, zR.bottom),
                               zonesEnabled ? bFg : bMuted);
                D2D1_RECT_F swR = D2D1::RectF(zR.right - 31.0f, zR.top + 10.0f, zR.right - 9.0f, zR.top + 32.0f);
                ID2D1SolidColorBrush* swBrush = makeBrush(p.zones[i], zonesEnabled ? 1.0f : 0.30f);
                if (swBrush) {
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(swR, 5.0f, 5.0f), swBrush);
                    swBrush->Release();
                }
                rt_->DrawRoundedRectangle(D2D1::RoundedRect(swR, 5.0f, 5.0f), bBorderHov, 0.9f);
                AddHit(HitZoneBase + i, zR, zonesEnabled);
            }
            cy += kZoneH + kRowGap;
        }

        // Footer row: Bottom-left plain amber Experimental status (no box) + Bottom-right Save/Load Profile
        {
            D2D1_RECT_F loadR = D2D1::RectF(innerR - 116.0f, cy, innerR, cy + kFootH);
            D2D1_RECT_F saveR = D2D1::RectF(loadR.left - 124.0f, cy, loadR.left - 8.0f, cy + kFootH);

            if (showExpStatus) {
                StreamerStatus st = lighting_ ? lighting_->Streamer().Status() : StreamerStatus{};
                lastStream_ = st;
                wchar_t msg[128] = {};
                if (st.running && st.pausedOnBattery) {
                    wcscpy_s(msg, L"Experimental \u00B7 Paused on battery");
                } else if (st.running && st.pausedOther) {
                    wcscpy_s(msg, L"Experimental \u00B7 Paused");
                } else if (st.running) {
                    int fps = st.actualFps > 0 ? st.actualFps : p.targetFps;
                    swprintf_s(msg, L"Experimental \u00B7 Streaming at %d FPS", fps);
                } else {
                    wcscpy_s(msg, L"Experimental \u00B7 Paused");
                }
                icons_.Draw(d2dFactory_, rt_, LucideIcon::TriangleAlert,
                            innerL + 2.0f, cy + (kFootH - 14.0f) * 0.5f, 14.0f, bWarn, 1.6f);
                rt_->DrawTextW(msg, static_cast<UINT32>(wcslen(msg)), labelFmt_,
                               D2D1::RectF(innerL + 22.0f, cy, saveR.left - 12.0f, cy + kFootH), bWarn);
            }

            bool saveHov = (hoverId_ == HitSaveProfile);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(saveR, 6.0f, 6.0f), saveHov ? bHover : bRow);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(saveR, 6.0f, 6.0f), saveHov ? bBorderHov : bBorder, 0.9f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::Save, saveR.left + 12.0f, saveR.top + 9.0f, 14.0f,
                        saveHov ? bFg : bSubText, 1.6f);
            rt_->DrawTextW(L"Save Profile", 12, btnFmt_,
                           D2D1::RectF(saveR.left + 32.0f, saveR.top, saveR.right - 6.0f, saveR.bottom),
                           saveHov ? bFg : bSubText);
            AddHit(HitSaveProfile, saveR, true);

            bool loadHov = (hoverId_ == HitLoadProfile);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(loadR, 6.0f, 6.0f), loadHov ? bHover : bRow);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(loadR, 6.0f, 6.0f), loadHov ? bBorderHov : bBorder, 0.9f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::Folder, loadR.left + 12.0f, loadR.top + 9.0f, 14.0f,
                        loadHov ? bFg : bSubText, 1.6f);
            rt_->DrawTextW(L"Load Profile", 12, btnFmt_,
                           D2D1::RectF(loadR.left + 32.0f, loadR.top, loadR.right - 6.0f, loadR.bottom),
                           loadHov ? bFg : bSubText);
            AddHit(HitLoadProfile, loadR, true);
        }

        y += cardH;
    }

    // 2. Chassis LEDs Card (Ports, Logo & Power Button LEDs)
    if (caps_.HasAnyChassisLed()) {
        y += 12.0f;
        int rows = (caps_.portsLight ? 1 : 0) + (caps_.logoLight ? 1 : 0) + (caps_.powerLed ? 1 : 0);
        float cardH = kCardPad + kHeaderH + 6.0f + static_cast<float>(rows) * 40.0f + 8.0f;

        D2D1_ROUNDED_RECT cardRR = D2D1::RoundedRect(D2D1::RectF(cardL, y, cardR, y + cardH), 8.0f, 8.0f);
        rt_->FillRoundedRectangle(cardRR, bCard);
        rt_->DrawRoundedRectangle(cardRR, bBorder, 0.9f);

        float cy = y + kCardPad;
        rt_->DrawTextW(L"Ports, Logo & Power Button LEDs", 31, cardTitleFmt_,
                       D2D1::RectF(innerL, cy, innerR, cy + kHeaderH), bFg);
        cy += kHeaderH + 6.0f;

        int drawn = 0;
        auto drawLedRow = [&](LucideIcon icon, const wchar_t* label, bool on, int hitId) {
            if (drawn > 0) {
                rt_->DrawLine(D2D1::Point2F(innerL, cy), D2D1::Point2F(innerR, cy), bBorder, 0.8f);
            }
            icons_.Draw(d2dFactory_, rt_, icon, innerL + 2.0f, cy + 12.0f, 16.0f, bSubText, 1.6f);
            rt_->DrawTextW(label, static_cast<UINT32>(wcslen(label)), labelFmt_,
                           D2D1::RectF(innerL + 26.0f, cy, innerR - 56.0f, cy + 40.0f), bFg);
            D2D1_RECT_F togR = D2D1::RectF(innerR - 38.0f, cy + 10.0f, innerR, cy + 30.0f);
            DrawToggleSwitch(togR, on, true, bRow, bInvFill, bBorderHov, bSubText, bInvText);
            AddHit(hitId, togR, true);
            cy += 40.0f;
            ++drawn;
        };

        if (caps_.portsLight) drawLedRow(LucideIcon::Usb,    L"Ports Backlight",      portsLightOn_, HitPortsLightToggle);
        if (caps_.logoLight)  drawLedRow(LucideIcon::Laptop, L"Panel Logo Backlight", logoLightOn_,  HitLogoLightToggle);
        if (caps_.powerLed)   drawLedRow(LucideIcon::Power,  L"Power Button LED",     powerLedOn_,   HitPowerLedToggle);
        y += cardH;
    }

    // Reset transform for viewport-space overlays (Dropdown & Color Picker)
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());

    if (dropdown_.open && dropdown_.itemCount > 0) {
        ID2D1SolidColorBrush* bShadow = makeBrush(0x000000, 0.55f);
        if (bShadow) {
            D2D1_ROUNDED_RECT sh = D2D1::RoundedRect(
                D2D1::RectF(dropdown_.boxRect.left + 2.0f, dropdown_.boxRect.top + 3.0f,
                            dropdown_.boxRect.right + 2.0f, dropdown_.boxRect.bottom + 3.0f),
                7.0f, 7.0f);
            rt_->FillRoundedRectangle(sh, bShadow);
            bShadow->Release();
        }
        D2D1_ROUNDED_RECT boxRR = D2D1::RoundedRect(dropdown_.boxRect, 7.0f, 7.0f);
        rt_->FillRoundedRectangle(boxRR, bDropBg);
        rt_->DrawRoundedRectangle(boxRR, bBorderHov, 1.0f);

        float itemY = dropdown_.boxRect.top + 4.0f;
        for (int i = 0; i < dropdown_.itemCount; ++i) {
            const DropItem& item = dropdown_.items[i];
            float h = item.isHeader ? kDropHeadH : kDropItemH;
            D2D1_RECT_F itemR = D2D1::RectF(dropdown_.boxRect.left + 4.0f, itemY,
                                            dropdown_.boxRect.right - 4.0f, itemY + h);
            if (item.isHeader) {
                rt_->DrawTextW(item.label, static_cast<UINT32>(wcslen(item.label)), headerFmt_,
                               D2D1::RectF(itemR.left + 8.0f, itemR.top, itemR.right - 8.0f, itemR.bottom),
                               bMuted);
            } else {
                if (i == dropdown_.hoverIndex) {
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(itemR, 5.0f, 5.0f), bDropHover);
                }
                if (item.selected) {
                    icons_.Draw(d2dFactory_, rt_, LucideIcon::Check,
                                itemR.left + 6.0f, itemR.top + (h - 12.0f) * 0.5f, 12.0f, bFg, 1.8f);
                }
                rt_->DrawTextW(item.label, static_cast<UINT32>(wcslen(item.label)), labelFmt_,
                               D2D1::RectF(itemR.left + 22.0f, itemR.top, itemR.right - 8.0f, itemR.bottom),
                               (i == dropdown_.hoverIndex || item.selected) ? bFg : bSubText);
            }
            itemY += h;
        }
    }

    if (picker_.open) {
        RenderColorPicker(bFg, bSubText, bMuted, bRow, bHover, bBorder, bBorderHov);
    }

    if (contentHeightDip_ > viewportHeightDip_ + 1.0f) {
        float trackH = viewportHeightDip_ - 12.0f;
        float thumbH = (std::max)(28.0f, trackH * (viewportHeightDip_ / contentHeightDip_));
        float maxScroll = contentHeightDip_ - viewportHeightDip_;
        float thumbY = 6.0f + (trackH - thumbH) * (scrollYDip_ / maxScroll);
        D2D1_ROUNDED_RECT thumb = D2D1::RoundedRect(
            D2D1::RectF(kWinClientW - 6.0f, thumbY, kWinClientW - 3.0f, thumbY + thumbH), 1.5f, 1.5f);
        rt_->FillRoundedRectangle(thumb, bBorderHov);
    }

    UiSafeRelease(bFg);
    UiSafeRelease(bSubText);
    UiSafeRelease(bMuted);
    UiSafeRelease(bCard);
    UiSafeRelease(bRow);
    UiSafeRelease(bHover);
    UiSafeRelease(bBorder);
    UiSafeRelease(bBorderHov);
    UiSafeRelease(bInvFill);
    UiSafeRelease(bInvText);
    UiSafeRelease(bWarn);
    UiSafeRelease(bDropBg);
    UiSafeRelease(bDropHover);

    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) {
        ReleaseD2D();
    }
}

LRESULT CALLBACK KeyboardWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    KeyboardWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<KeyboardWindow*>(cs->lpCreateParams);
        if (self) self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<KeyboardWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->HandleMessage(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT KeyboardWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto toDip = [&](LPARAM lp, float& xDip, float& yDip) {
        UINT dpi = GetDpiForWindow(hwnd);
        if (dpi == 0) dpi = 96;
        float scale = static_cast<float>(dpi) / 96.0f;
        xDip = static_cast<float>(GET_X_LPARAM(lp)) / scale;
        yDip = static_cast<float>(GET_Y_LPARAM(lp)) / scale;
    };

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

        case WM_SIZE:
            if (rt_) {
                UINT32 w = static_cast<UINT32>(LOWORD(lParam));
                UINT32 h = static_cast<UINT32>(HIWORD(lParam));
                if (w > 0 && h > 0) rt_->Resize(D2D1::SizeU(w, h));
            }
            return 0;

        case WM_DPICHANGED: {
            UiHandleDpiChanged(hwnd, rt_, wParam, lParam);
            if (picker_.open) {
                SyncColorEditLayout();
            }
            return 0;
        }

        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(244, 244, 245));
            SetBkColor(hdc, RGB(15, 15, 17));
            if (!editBgBrush_) {
                editBgBrush_ = CreateSolidBrush(RGB(15, 15, 17));
            }
            return reinterpret_cast<LRESULT>(editBgBrush_);
        }

        case WM_COMMAND: {
            int ctrlId = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (ctrlId >= kEditIdBase && ctrlId < kEditIdBase + 4) {
                int fieldIdx = ctrlId - kEditIdBase;
                if (code == EN_SETFOCUS) {
                    picker_.activeField = fieldIdx;
                    if (picker_.modeDropOpen) {
                        picker_.modeDropOpen = false;
                        picker_.modeDropHover = -1;
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (code == EN_KILLFOCUS) {
                    CommitColorEditField(fieldIdx, true);
                    if (picker_.activeField == fieldIdx) {
                        picker_.activeField = -1;
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (code == EN_CHANGE && !suppressEditChange_) {
                    OnColorEditChange(fieldIdx);
                }
                return 0;
            }
            break;
        }

        case WM_TIMER:
            if (wParam == kTimerStreamPoll && lighting_) {
                StreamerStatus st = lighting_->Streamer().Status();
                if (st.running != lastStream_.running ||
                    st.pausedOnBattery != lastStream_.pausedOnBattery ||
                    st.pausedOther != lastStream_.pausedOther ||
                    st.actualFps != lastStream_.actualFps ||
                    st.effect != lastStream_.effect) {
                    lastStream_ = st;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;

        case WM_MOUSEWHEEL: {
            if (dropdown_.open) {
                dropdown_.open = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (picker_.open) {
                return 0;
            }
            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            scrollYDip_ -= static_cast<float>(delta) * (36.0f / 120.0f);
            ClampScroll();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONDOWN: {
            float xDip = 0.0f, yDip = 0.0f;
            toDip(lParam, xDip, yDip);

            if (picker_.open) {
                if (picker_.modeDropOpen) {
                    if (!PointInRectF(xDip, yDip, picker_.modeDropRect) &&
                        !PointInRectF(xDip, yDip, picker_.modeBtnRect)) {
                        picker_.modeDropOpen = false;
                        picker_.modeDropHover = -1;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                    return 0;
                }
                if (!PointInRectF(xDip, yDip, picker_.popupRect)) {
                    CloseColorPicker(true);
                    return 0;
                }
                // Click on box padding around centered native EDIT control focuses & selects it
                if (picker_.mode == ColorInputMode::Rgb) {
                    for (int i = 0; i < 3; ++i) {
                        if (PointInRectF(xDip, yDip, picker_.rgbRects[i]) && editHwnds_[i]) {
                            SetFocus(editHwnds_[i]);
                            SendMessageW(editHwnds_[i], EM_SETSEL, 0, -1);
                            return 0;
                        }
                    }
                } else if (PointInRectF(xDip, yDip, picker_.hexRect) && editHwnds_[3]) {
                    SetFocus(editHwnds_[3]);
                    SendMessageW(editHwnds_[3], EM_SETSEL, 0, -1);
                    return 0;
                }

                if (GetFocus() != hwnd) {
                    SetFocus(hwnd);
                }

                if (PointInRectF(xDip, yDip, picker_.svRect)) {
                    picker_.drag = ColorDrag::SvField;
                    SetCapture(hwnd);
                    UpdateColorFromPoint(xDip, yDip, false);
                    return 0;
                }
                D2D1_RECT_F hueHit = D2D1::RectF(picker_.hueRect.left - 4.0f, picker_.hueRect.top - 5.0f,
                                                 picker_.hueRect.right + 4.0f, picker_.hueRect.bottom + 5.0f);
                if (PointInRectF(xDip, yDip, hueHit)) {
                    picker_.drag = ColorDrag::HueBar;
                    SetCapture(hwnd);
                    UpdateColorFromPoint(xDip, yDip, false);
                    return 0;
                }
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!trackingMouse_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                trackingMouse_ = true;
            }
            float xDip = 0.0f, yDip = 0.0f;
            toDip(lParam, xDip, yDip);

            if (picker_.open) {
                if (picker_.drag != ColorDrag::None) {
                    UpdateColorFromPoint(xDip, yDip, false);
                    return 0;
                }
                if (picker_.modeDropOpen) {
                    int mh = HitTestModeDropDip(xDip, yDip);
                    bool hm = PointInRectF(xDip, yDip, picker_.modeBtnRect);
                    if (mh != picker_.modeDropHover || hm != picker_.hoverMode) {
                        picker_.modeDropHover = mh;
                        picker_.hoverMode = hm;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                    return 0;
                }
                bool hc = PointInRectF(xDip, yDip, picker_.closeRect);
                bool hm = PointInRectF(xDip, yDip, picker_.modeBtnRect);
                bool ha = PointInRectF(xDip, yDip, picker_.addColorRect);
                int hs = -1;
                int count = cfg_ ? std::clamp(cfg_->savedKbColorCount, 0, 9) : 0;
                for (int i = 0; i < count; ++i) {
                    if (PointInRectF(xDip, yDip, picker_.swatchRects[i])) {
                        hs = i;
                        break;
                    }
                }
                if (hc != picker_.hoverClose || hm != picker_.hoverMode ||
                    ha != picker_.hoverAdd || hs != picker_.hoverSwatch) {
                    picker_.hoverClose = hc;
                    picker_.hoverMode = hm;
                    picker_.hoverAdd = ha;
                    picker_.hoverSwatch = hs;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }

            if (dropdown_.open) {
                int newHover = HitTestDropDip(xDip, yDip);
                if (newHover != dropdown_.hoverIndex) {
                    dropdown_.hoverIndex = newHover;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }

            int newHit = HitTestDip(xDip, yDip);
            if (newHit != hoverId_) {
                hoverId_ = newHit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            if (hoverId_ != HitNone || dropdown_.hoverIndex != -1 ||
                picker_.hoverClose || picker_.hoverMode || picker_.hoverAdd ||
                picker_.hoverSwatch != -1 || picker_.modeDropHover != -1) {
                hoverId_ = HitNone;
                dropdown_.hoverIndex = -1;
                picker_.hoverClose = false;
                picker_.hoverMode = false;
                picker_.hoverAdd = false;
                picker_.hoverSwatch = -1;
                picker_.modeDropHover = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONUP: {
            float xDip = 0.0f, yDip = 0.0f;
            toDip(lParam, xDip, yDip);

            if (picker_.open) {
                if (picker_.drag != ColorDrag::None) {
                    UpdateColorFromPoint(xDip, yDip, true);
                    picker_.drag = ColorDrag::None;
                    if (GetCapture() == hwnd) ReleaseCapture();
                    return 0;
                }
                if (picker_.modeDropOpen) {
                    int hit = HitTestModeDropDip(xDip, yDip);
                    picker_.modeDropOpen = false;
                    picker_.modeDropHover = -1;
                    if (hit == 0 || hit == 1) {
                        ColorInputMode newMode = (hit == 0) ? ColorInputMode::Rgb : ColorInputMode::Hex;
                        if (newMode != picker_.mode) {
                            picker_.mode = newMode;
                            SyncColorEditLayout();
                            SyncColorEditTexts();
                        }
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                if (PointInRectF(xDip, yDip, picker_.closeRect)) {
                    CloseColorPicker(true);
                    return 0;
                }
                if (PointInRectF(xDip, yDip, picker_.modeBtnRect)) {
                    if (GetFocus() != hwnd) SetFocus(hwnd);
                    picker_.modeDropOpen = true;
                    picker_.modeDropHover = -1;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                if (PointInRectF(xDip, yDip, picker_.addColorRect)) {
                    if (GetFocus() != hwnd) SetFocus(hwnd);
                    AddCurrentColorToSaved();
                    return 0;
                }
                int count = cfg_ ? std::clamp(cfg_->savedKbColorCount, 0, 9) : 0;
                for (int i = 0; i < count; ++i) {
                    if (PointInRectF(xDip, yDip, picker_.swatchRects[i])) {
                        if (GetFocus() != hwnd) SetFocus(hwnd);
                        picker_.rgb = cfg_->savedKbColors[i] & 0xFFFFFFu;
                        RgbToHsv(picker_.rgb, picker_.h, picker_.s, picker_.v);
                        SyncColorEditTexts();
                        ApplyPickerColorToZone(true);
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                }
                return 0;
            }

            if (dropdown_.open) {
                int dropHit = HitTestDropDip(xDip, yDip);
                DropTag tag = dropdown_.tag;
                dropdown_.open = false;
                dropdown_.tag = TagNone;
                dropdown_.hoverIndex = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
                if (dropHit >= 0) {
                    OnSelectDropdown(tag, dropdown_.items[dropHit].value);
                }
                return 0;
            }

            int hit = HitTestDip(xDip, yDip);
            if (hit != HitNone) {
                OnClickHit(hit);
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
            picker_.drag = ColorDrag::None;
            return 0;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                if (picker_.open) {
                    if (picker_.modeDropOpen) {
                        picker_.modeDropOpen = false;
                        picker_.modeDropHover = -1;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else {
                        CloseColorPicker(true);
                    }
                } else if (dropdown_.open) {
                    dropdown_.open = false;
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else {
                    Hide();
                }
                return 0;
            }
            if (picker_.open && wParam == VK_RETURN) {
                CloseColorPicker(true);
                return 0;
            }
            break;

        case WM_CLOSE:
            Hide();
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
