#include "about.h"
#include "config.h"
#include "energy_driver.h"
#include "features.h"
#include "flyout.h"
#include "keyboard_lighting.h"
#include "keyboard_rgb_hid.h"
#include "keyboard_window.h"
#include "listeners.h"
#include "onboarding.h"
#include "osd.h"
#include "rgb_effect_streamer.h"
#include "smart_fn_lock.h"
#include "software_disabler.h"
#include "wmi_client.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wtsapi32.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <cstdint>

namespace {

constexpr wchar_t kWindowClass[]     = L"TrayLTWindowClass";
constexpr wchar_t kMutexName[]       = L"Local\\TrayLT_SingleInstance";
constexpr UINT WM_TRAYICON           = WM_APP + 1;
constexpr UINT WM_APP_CHECK_LOCK_KEY = WM_APP + 15;
constexpr UINT WM_APP_CLOSE_MENU     = WM_APP + 16;
constexpr UINT WM_APP_OPEN_SETUP     = WM_APP + 20;
constexpr UINT WM_ITS_CHANGED        = WM_APP + 31;
constexpr UINT kTrayIconId           = 1;
constexpr UINT_PTR kTimerTpRead      = 101;
constexpr UINT_PTR kTimerKbRead      = 102;
constexpr UINT_PTR kConfirmMode      = 112;

enum MenuId : UINT {
    IDM_OPEN_PANEL       = 1000,
    IDM_ENABLE_SMART     = 1010,
    IDM_TRIG_CTRL        = 1011,
    IDM_TRIG_ALT         = 1012,
    IDM_TRIG_SHIFT       = 1013,
    IDM_THRESH_0         = 1020,
    IDM_THRESH_30        = 1021,
    IDM_THRESH_80        = 1022,
    IDM_THRESH_180       = 1023,

    IDM_OSD_ENABLE       = 1030,
    IDM_OSD_LOCK_KEYS    = 1031,
    IDM_OSD_POS_BR       = 1032,
    IDM_OSD_POS_BC       = 1033,
    IDM_OSD_POS_TR       = 1034,
    IDM_OSD_POS_TC       = 1035,
    IDM_ALLOW_BATT_PERF  = 1040,
    IDM_SYNC_WIN_POWER   = 1041,
    IDM_TRAY_ICON_MONO   = 1045,
    IDM_TRAY_ICON_ACCENT = 1046,
    IDM_TRAY_ICON_BADGE  = 1047,

    IDM_PROBE_DIALOG     = 1050,
    IDM_RUN_ONBOARDING   = 1051,
    IDM_RUN_STARTUP      = 1052,
    IDM_OPEN_INI         = 1053,
    IDM_ABOUT_DIALOG     = 1054,
    IDM_MODE_INFO        = 1098,
    IDM_EXIT             = 1099,
    IDM_MODE_NOW         = 1110,
    IDM_MODE_BATTERY     = 1120,
    IDM_MODE_AC          = 1130,
};

enum class KbSimMode : int {
    Auto = 0,
    White2,
    White1,
    Spectrum,
    Unsupported,
};

struct AppState {
    HINSTANCE hInst = nullptr;
    AppConfig cfg;
    MachineSummary machine;
    EnergyDriverClient driver;
    WmiClient wmi;
    FeatureManager features{driver, wmi, machine};
    KeyboardRgbHid kbHid;
    RgbEffectStreamer kbStreamer{kbHid};
    KeyboardLighting kbLighting{features, kbHid, kbStreamer};
    SmartFnLockEngine engine{driver};
    HardwareListeners listeners{wmi};
    OsdPopup osd;
    FlyoutWindow flyout;
    KeyboardWindow kbWindow;
    OnboardingWindow onboarding;
    AboutWindow about;
    FeatureSnapshot snap{};
    int whiteKbLevel = 0;
    int spectrumProfile = 1;
    KbSimMode simKbMode = KbSimMode::Auto;
    bool simKbHidden = false;
    bool simSpectrumBasic = false;

    HWND hwnd = nullptr;
    HHOOK kbHook = nullptr;
    HPOWERNOTIFY displayNotify = nullptr;
    bool wtsRegistered = false;
    HICON trayIcon = nullptr;
    HICON modeIcon = nullptr;
    UINT wmTaskbarCreated = 0;
    bool trayAdded = false;
    ULONGLONG lastSelfWinKeyTick = 0;
    ULONGLONG lastMicHotkeyTick = 0;
    ULONGLONG lastFnSpaceTick = 0;
    bool lastCapsLockOn = false;
    bool lastNumLockOn = false;
    bool inContextMenu = false;
    HMENU switchModeMenu = nullptr; // Borrowed only while TrackPopupMenuEx runs.
    int lastSource = -1;
    int requestedMode = -1;
    HKEY slider = nullptr;
    HANDLE changed = nullptr;
    HANDLE wait = nullptr;
    int renderedMode = -99;
    TrayIconStyle renderedStyle = TrayIconStyle::Monochrome;
    bool renderedLightTheme = false;
};

AppState* g_app = nullptr;

bool IsTaskbarLightTheme() {
    DWORD val = 0;
    DWORD bytes = sizeof(val);
    if (RegGetValueW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"SystemUsesLightTheme",
            RRF_RT_REG_DWORD,
            nullptr,
            &val,
            &bytes) == ERROR_SUCCESS) {
        return val != 0;
    }
    return false;
}

float DistPointToSeg(float px, float py, float ax, float ay, float bx, float by) {
    float vx = bx - ax;
    float vy = by - ay;
    float wx = px - ax;
    float wy = py - ay;
    float c1 = vx * wx + vy * wy;
    if (c1 <= 0.0f) return std::hypotf(px - ax, py - ay);
    float c2 = vx * vx + vy * vy;
    if (c2 <= c1) return std::hypotf(px - bx, py - by);
    float t = c1 / c2;
    return std::hypotf(px - (ax + t * vx), py - (ay + t * vy));
}

struct ModeAccentStyle {
    uint32_t accentRgb = 0x71717A;
    bool hasGlow = false;
};

ModeAccentStyle GetModeAccentStyle(int mode, bool lightTaskbar) {
    switch (static_cast<PowerModeState>(mode)) {
        case PowerModeState::Quiet:
            return { lightTaskbar ? 0x0284C7u : 0x38BDF8u, true };
        case PowerModeState::Balance:
            return { lightTaskbar ? 0x2563EBu : 0xE4E4E7u, true };
        case PowerModeState::Performance:
            return { lightTaskbar ? 0xDC2626u : 0xEF4444u, true };
        case PowerModeState::Extreme:
            return { lightTaskbar ? 0x9333EAu : 0xA855F7u, true };
        case PowerModeState::Custom:
            return { lightTaskbar ? 0x0D9488u : 0x14B8A6u, true };
        default:
            return { 0x71717Au, false };
    }
}

HICON CreateIconFromBgraPixels(int size, const uint32_t* pixels) {
    if (size < 16 || !pixels) return nullptr;

    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = size;
    bi.bV5Height = -size;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask  = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    HDC screenDc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP colorBmp = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);
    if (!colorBmp || !bits) {
        if (colorBmp) DeleteObject(colorBmp);
        return nullptr;
    }

    memcpy(bits, pixels, static_cast<size_t>(size) * static_cast<size_t>(size) * sizeof(uint32_t));

    HBITMAP maskBmp = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = maskBmp;
    ii.hbmColor = colorBmp;
    HICON icon = (maskBmp != nullptr) ? CreateIconIndirect(&ii) : nullptr;

    if (maskBmp) DeleteObject(maskBmp);
    DeleteObject(colorBmp);
    return icon;
}

HICON CreateLAndDotTrayIcon(int size, bool accentStyle, int mode) {
    if (size < 16) size = 16;
    if (size > 128) size = 128;

    const bool lightTaskbar = IsTaskbarLightTheme();
    uint32_t rgb = lightTaskbar ? 0x18181Bu : 0xF4F4F5u;
    bool withGlow = false;
    if (accentStyle) {
        ModeAccentStyle pal = GetModeAccentStyle(mode, lightTaskbar);
        rgb = pal.accentRgb;
        withGlow = pal.hasGlow;
    }

    const uint8_t r = static_cast<uint8_t>((rgb >> 16) & 0xFFu);
    const uint8_t g = static_cast<uint8_t>((rgb >> 8) & 0xFFu);
    const uint8_t b = static_cast<uint8_t>(rgb & 0xFFu);

    uint32_t pixels[128 * 128]{};
    const float invSize = 1.0f / static_cast<float>(size);

    // Borderless "L" + dot matching TrayLLT silhouette without outer box.
    const float left   = 0.23f;
    const float right  = 0.77f;
    const float top    = 0.19f;
    const float bottom = 0.79f;
    const float strokeR = 0.095f;
    const float dotX   = 0.72f;
    const float dotY   = 0.25f;
    const float dotR   = 0.115f;
    const float glowReach = 0.16f;

    auto shapeSdf = [&](float nx, float ny) -> float {
        float dVert  = DistPointToSeg(nx, ny, left, top, left, bottom) - strokeR;
        float dHoriz = DistPointToSeg(nx, ny, left, bottom, right, bottom) - strokeR;
        float dDot   = std::hypotf(nx - dotX, ny - dotY) - dotR;
        return std::min(dVert, std::min(dHoriz, dDot));
    };

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            int hits = 0;
            for (int sy = 0; sy < 4; ++sy) {
                float ny = (static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * 0.25f) * invSize;
                for (int sx = 0; sx < 4; ++sx) {
                    float nx = (static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) * 0.25f) * invSize;
                    if (shapeSdf(nx, ny) <= 0.0f) {
                        ++hits;
                    }
                }
            }

            float fgA = static_cast<float>(hits) * (1.0f / 16.0f);
            float outA = fgA;
            if (withGlow && fgA < 1.0f) {
                float cx = (static_cast<float>(x) + 0.5f) * invSize;
                float cy = (static_cast<float>(y) + 0.5f) * invSize;
                float sdf = shapeSdf(cx, cy);
                if (sdf > 0.0f && sdf < glowReach) {
                    float edgeDist = 0.5f - std::max(std::fabs(cx - 0.5f), std::fabs(cy - 0.5f));
                    float edgeFade = std::clamp(edgeDist / 0.10f, 0.0f, 1.0f);
                    float t = 1.0f - (sdf / glowReach);
                    float glowA = (lightTaskbar ? 0.28f : 0.42f) * t * t * edgeFade;
                    outA = fgA + glowA * (1.0f - fgA);
                }
            }

            uint8_t alpha = static_cast<uint8_t>(std::clamp(std::lround(outA * 255.0f), 0L, 255L));
            pixels[y * size + x] = (static_cast<uint32_t>(alpha) << 24) |
                                   (static_cast<uint32_t>(r) << 16) |
                                   (static_cast<uint32_t>(g) << 8) |
                                   static_cast<uint32_t>(b);
        }
    }

    return CreateIconFromBgraPixels(size, pixels);
}

// PR #1 (2A) opaque 5x7 glyphs remain distinct at small notification-area sizes.
HICON CreateLetterBadgeTrayIcon(int mode) {
    struct Glyph {
        uint32_t color;
        uint8_t rows[7];
    };
    Glyph glyph{ 0xFF666666u, { 14, 17, 1, 6, 4, 0, 4 } };
    switch (static_cast<PowerModeState>(mode)) {
        case PowerModeState::Quiet:       glyph = { 0xFF16803Cu, { 14, 17, 17, 17, 21, 18, 13 } }; break;
        case PowerModeState::Balance:     glyph = { 0xFF245DC1u, { 30, 17, 17, 30, 17, 17, 30 } }; break;
        case PowerModeState::Performance: glyph = { 0xFFC62828u, { 30, 17, 17, 30, 16, 16, 16 } }; break;
        case PowerModeState::Extreme:     glyph = { 0xFF7935ADu, { 31, 16, 16, 30, 16, 16, 31 } }; break;
        case PowerModeState::Custom:      glyph = { 0xFF087E8Bu, { 15, 16, 16, 16, 16, 16, 15 } }; break;
        default: break;
    }

    uint32_t pixels[32 * 32]{};
    std::fill_n(pixels, 32 * 32, glyph.color);
    for (int y = 0; y < 28; ++y) {
        for (int x = 0; x < 20; ++x) {
            if ((glyph.rows[y / 4] & (16 >> (x / 4))) != 0) {
                pixels[(y + 2) * 32 + 6 + x] = 0xFFFFFFFFu;
            }
        }
    }
    return CreateIconFromBgraPixels(32, pixels);
}

HICON CreateBorderlessTrayIcon(int size) {
    return CreateLAndDotTrayIcon(size, false, -1);
}

void EnableDarkMenus() {
    HMODULE hUx = LoadLibraryW(L"uxtheme.dll");
    if (!hUx) return;
    using PfnSetPreferredAppMode = int(WINAPI*)(int);
    using PfnFlushMenuThemes = void(WINAPI*)();
    auto pSet = reinterpret_cast<PfnSetPreferredAppMode>(GetProcAddress(hUx, MAKEINTRESOURCEA(135)));
    auto pFlush = reinterpret_cast<PfnFlushMenuThemes>(GetProcAddress(hUx, MAKEINTRESOURCEA(136)));
    if (pSet) pSet(2 /*ForceDark*/);
    if (pFlush) pFlush();
}

bool IsPointInsidePopupMenu(POINT pt) {
    HWND hMenu = nullptr;
    while ((hMenu = FindWindowExW(nullptr, hMenu, L"#32768", nullptr)) != nullptr) {
        if (!IsWindowVisible(hMenu)) continue;
        RECT rc{};
        if (GetWindowRect(hMenu, &rc) && PtInRect(&rc, pt)) {
            return true;
        }
    }
    return false;
}

LRESULT CALLBACK ContextMenuMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_app && g_app->inContextMenu) {
        if (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN ||
            wParam == WM_NCLBUTTONDOWN || wParam == WM_NCRBUTTONDOWN) {
            const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
            if (!IsPointInsidePopupMenu(ms->pt)) {
                PostMessageW(g_app->hwnd, WM_APP_CLOSE_MENU, 0, 0);
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

void CALLBACK SliderChanged(void* context, BOOLEAN) {
    PostMessageW(static_cast<HWND>(context), WM_ITS_CHANGED, 0, 0);
}

void StopSliderWatch(AppState& app) {
    if (app.wait) UnregisterWaitEx(app.wait, INVALID_HANDLE_VALUE);
    if (app.slider) RegCloseKey(app.slider);
    if (app.changed) CloseHandle(app.changed);
    app.wait = nullptr;
    app.slider = nullptr;
    app.changed = nullptr;
}

void WatchSlider(AppState& app) {
    StopSliderWatch(app);
    if (!app.features.Capabilities().useThinkBookIts ||
        RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      app.features.Capabilities().legacyIts ? kLegacySlider : kItsSlider,
                      0, KEY_NOTIFY, &app.slider) != ERROR_SUCCESS) {
        return;
    }
    app.changed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!app.changed ||
        RegNotifyChangeKeyValue(app.slider, FALSE, REG_NOTIFY_CHANGE_LAST_SET, app.changed, TRUE) != ERROR_SUCCESS ||
        !RegisterWaitForSingleObject(&app.wait, app.changed, SliderChanged, app.hwnd, INFINITE, WT_EXECUTEONLYONCE)) {
        StopSliderWatch(app);
    }
}

void RefreshHardwareListeners(AppState& app, bool driverReopened = false) {
    const bool wasIts = app.features.Capabilities().useThinkBookIts;
    app.features.DetectCapabilities();
    WatchSlider(app);
    if (!driverReopened && wasIts == app.features.Capabilities().useThinkBookIts) return;
    app.listeners.Stop();
    app.listeners.Start(app.hwnd, !app.features.Capabilities().useThinkBookIts);
}

void RebuildTrayIcon(AppState& app) {
    HICON newIcon = CreateBorderlessTrayIcon(GetSystemMetrics(SM_CXSMICON));
    if (newIcon) {
        if (app.trayIcon) DestroyIcon(app.trayIcon);
        app.trayIcon = newIcon;
    }
    app.renderedMode = -99;
}

void WriteConsoleLine(HANDLE hOut, const wchar_t* text) {
    if (!hOut || hOut == INVALID_HANDLE_VALUE || !text) return;
    DWORD mode = 0;
    if (GetConsoleMode(hOut, &mode)) {
        DWORD written = 0;
        WriteConsoleW(hOut, text, static_cast<DWORD>(wcslen(text)), &written, nullptr);
    } else {
        char utf8[2048] = {};
        int bytes = WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof(utf8), nullptr, nullptr);
        if (bytes > 1) {
            DWORD written = 0;
            WriteFile(hOut, utf8, static_cast<DWORD>(bytes - 1), &written, nullptr);
        }
    }
}

void ShowAppOsd(AppState& app, OsdIcon icon, const wchar_t* text) {
    if (!app.cfg.showNotifications) return;
    app.osd.Show(icon, text, app.cfg.notificationDurationMs, app.cfg.notificationPosition);
}

OsdIcon IconForPowerMode(PowerModeState m) {
    switch (m) {
        case PowerModeState::Quiet:       return OsdIcon::PowerQuiet;
        case PowerModeState::Performance: return OsdIcon::PowerPerformance;
        case PowerModeState::Extreme:     return OsdIcon::PowerExtreme;
        case PowerModeState::Custom:      return OsdIcon::PowerCustom;
        default:                          return OsdIcon::PowerBalance;
    }
}

FeatureCapabilities EffectiveFlyoutCaps(const AppState& app) {
    FeatureCapabilities c = app.features.Capabilities();
    if (app.simKbMode == KbSimMode::White2) {
        c.whiteBacklight = true;
        c.whiteBacklightMaxLevel = 2;
    } else if (app.simKbMode == KbSimMode::White1) {
        c.whiteBacklight = true;
        c.whiteBacklightMaxLevel = 1;
    }
    return c;
}

KeyboardKind EffectiveKbKind(const AppState& app) {
    if (app.simKbMode == KbSimMode::White2 || app.simKbMode == KbSimMode::White1) {
        return KeyboardKind::WhiteOnly;
    }
    if (app.simKbMode == KbSimMode::Spectrum) {
        return KeyboardKind::SpectrumBasic;
    }
    if (app.simKbMode == KbSimMode::Unsupported) {
        return KeyboardKind::None;
    }
    return app.kbLighting.Kind();
}

FlyoutKbMode ResolveFlyoutKbMode(const AppState& app) {
    if (app.simKbMode != KbSimMode::Auto) {
        if (app.simKbHidden) return FlyoutKbMode::Hidden;
        if (app.simKbMode == KbSimMode::Unsupported) return FlyoutKbMode::Unsupported;
        if (app.simKbMode == KbSimMode::Spectrum) {
            return app.simSpectrumBasic ? FlyoutKbMode::SpectrumBasic : FlyoutKbMode::SpectrumPrompt;
        }
        return FlyoutKbMode::SimpleBacklight;
    }
    if (app.cfg.hideKbTile) return FlyoutKbMode::Hidden;
    if (app.kbLighting.Kind() == KeyboardKind::FourZoneRgb || app.cfg.forceEnableKb) {
        return FlyoutKbMode::FullRgb;
    }
    if (app.kbLighting.Kind() == KeyboardKind::SpectrumBasic) {
        return app.cfg.spectrumBasicMode ? FlyoutKbMode::SpectrumBasic : FlyoutKbMode::SpectrumPrompt;
    }
    if (app.kbLighting.Kind() == KeyboardKind::WhiteOnly) {
        return FlyoutKbMode::SimpleBacklight;
    }
    return FlyoutKbMode::Unsupported;
}

int ActiveFlyoutKbValue(const AppState& app) {
    return (ResolveFlyoutKbMode(app) == FlyoutKbMode::SpectrumBasic)
        ? app.spectrumProfile
        : app.whiteKbLevel;
}

void RefreshSnapshotAndFlyout(AppState& app) {
    app.snap = app.features.ReadSnapshot(app.engine.IsDriverConnected(), app.engine.IsCachedFnLockOn());
    if (app.kbLighting.Kind() == KeyboardKind::WhiteOnly) {
        app.kbLighting.GetBacklightLevel(app.whiteKbLevel);
    } else if (app.kbLighting.Kind() == KeyboardKind::SpectrumBasic) {
        app.kbLighting.GetSpectrumProfile(app.spectrumProfile);
    }
    app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected(), ActiveFlyoutKbValue(app));
}

void ShowBacklightOsd(AppState& app) {
    const FlyoutKbMode mode = ResolveFlyoutKbMode(app);
    if (mode == FlyoutKbMode::SpectrumBasic) {
        wchar_t msg[32] = {};
        swprintf_s(msg, 32, L"Profile %d", std::clamp(app.spectrumProfile, 1, 6));
        ShowAppOsd(app, OsdIcon::BacklightHigh, msg);
        return;
    }

    if (app.simKbMode == KbSimMode::Auto &&
        (app.kbLighting.Kind() == KeyboardKind::FourZoneRgb || app.cfg.forceEnableKb)) {
        int preset = std::clamp(app.cfg.activeKbPreset, 0, 4);
        if (preset == 0) {
            ShowAppOsd(app, OsdIcon::BacklightOff, L"Backlight Off");
        } else {
            const auto& p = app.cfg.kbPresets[preset - 1];
            OsdIcon icon = (p.brightness == 0) ? OsdIcon::BacklightLow : OsdIcon::BacklightHigh;
            wchar_t msg[32] = {};
            swprintf_s(msg, 32, L"Preset %d", preset);
            ShowAppOsd(app, icon, msg);
        }
        return;
    }

    int lvl = std::clamp(app.whiteKbLevel, 0, 2);
    const bool isOneStep = (app.simKbMode == KbSimMode::White1) ||
        (app.simKbMode == KbSimMode::Auto &&
         app.kbLighting.Kind() == KeyboardKind::WhiteOnly &&
         app.features.Capabilities().whiteBacklightMaxLevel <= 1);
    if (lvl == 0) {
        ShowAppOsd(app, OsdIcon::BacklightOff, L"Backlight Off");
    } else if (isOneStep) {
        ShowAppOsd(app, OsdIcon::BacklightHigh, L"Backlight On");
    } else if (lvl == 1) {
        ShowAppOsd(app, OsdIcon::BacklightLow, L"Backlight Low");
    } else {
        ShowAppOsd(app, OsdIcon::BacklightHigh, L"Backlight High");
    }
}

void RefreshModeChecks(AppState& app) {
    HMENU menu = app.switchModeMenu;
    if (!menu) return;
    const auto& caps = app.features.Capabilities();
    bool changed = false;
    for (int i = 0; i < caps.powerModeCount; ++i) {
        const UINT id = IDM_MODE_NOW + static_cast<UINT>(i) + 1u;
        const UINT state = GetMenuState(menu, id, MF_BYCOMMAND);
        if (state == static_cast<UINT>(-1)) continue;
        const bool selected = app.snap.powerModeKnown && caps.powerModes[i] == app.snap.powerMode;
        if (((state & MF_CHECKED) != 0) == selected) continue;
        CheckMenuItem(menu, id, MF_BYCOMMAND | (selected ? MF_CHECKED : MF_UNCHECKED));
        changed = true;
    }
    if (!changed) return;

    // Refresh visible native popups without closing the menu or moving focus.
    HWND popup = nullptr;
    while ((popup = FindWindowExW(nullptr, popup, L"#32768", nullptr)) != nullptr) {
        if (GetWindowThreadProcessId(popup, nullptr) == GetCurrentThreadId()) {
            InvalidateRect(popup, nullptr, TRUE);
        }
    }
}

void UpdateTrayIcon(AppState& app, bool modifyOnly) {
    RefreshModeChecks(app);
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = app.hwnd;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    nid.uCallbackMessage = WM_TRAYICON;

    const int mode = app.snap.powerModeKnown ? static_cast<int>(app.snap.powerMode) : -1;
    const TrayIconStyle style = app.cfg.trayIconStyle;
    const bool lightTheme = IsTaskbarLightTheme();
    if (style != TrayIconStyle::Monochrome && app.features.Capabilities().powerMode) {
        if (app.renderedMode != mode || app.renderedStyle != style || app.renderedLightTheme != lightTheme || !app.modeIcon) {
            if (app.modeIcon) {
                DestroyIcon(app.modeIcon);
                app.modeIcon = nullptr;
            }
            app.modeIcon = (style == TrayIconStyle::LetterBadge)
                ? CreateLetterBadgeTrayIcon(mode)
                : CreateLAndDotTrayIcon(GetSystemMetrics(SM_CXSMICON), true, mode);
            app.renderedMode = mode;
            app.renderedStyle = style;
            app.renderedLightTheme = lightTheme;
        }
        nid.hIcon = app.modeIcon ? app.modeIcon : app.trayIcon;
    } else {
        nid.hIcon = app.trayIcon;
    }

    const wchar_t* smartStr = !app.engine.IsDriverConnected()
        ? L"No Driver"
        : (app.cfg.smartFnEnabled ? L"On" : L"Off");
    const wchar_t* fnStr = app.engine.IsOverridden()
        ? L"Hold Off"
        : (app.engine.IsCachedFnLockOn() ? L"On" : L"Off");

    if (app.features.Capabilities().powerMode) {
        swprintf_s(nid.szTip, 128, L"TrayLT | %ls | FnLock: %ls | SmartFn: %ls",
                   app.snap.powerModeKnown ? FeatureManager::PowerModeLabel(app.snap.powerMode) : L"Unknown",
                   fnStr, smartStr);
    } else {
        swprintf_s(nid.szTip, 128, L"TrayLT | FnLock: %ls | SmartFn: %ls", fnStr, smartStr);
    }

    DWORD msg = (modifyOnly && app.trayAdded) ? NIM_MODIFY : NIM_ADD;
    if (Shell_NotifyIconW(msg, &nid)) {
        app.trayAdded = true;
    } else if (modifyOnly && Shell_NotifyIconW(NIM_ADD, &nid)) {
        app.trayAdded = true;
    }
}

void RemoveTrayIcon(AppState& app) {
    if (!app.trayAdded) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = app.hwnd;
    nid.uID = kTrayIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    app.trayAdded = false;
}

void FormatProbeSummary(AppState& app, wchar_t* outBuf, size_t cap, bool includeBenchmark) {
    const FeatureCapabilities& c = app.features.Capabilities();
    const FeatureSnapshot& s = app.snap;

    const wchar_t* tpBackend = (c.touchpad == TouchpadBackend::Precision) ? L"Precision"
        : (c.touchpad == TouchpadBackend::Wmi) ? L"WMI" : L"Unsupported";
    const wchar_t* ibBackend = (c.instantBoot == InstantBootBackend::Capability) ? L"Capability"
        : (c.instantBoot == InstantBootBackend::Flags) ? L"Flags" : L"Unsupported";
    const wchar_t* fsBackend = (c.flipToStart == FlipToStartBackend::Capability) ? L"Capability"
        : (c.flipToStart == FlipToStartBackend::Uefi) ? L"UEFI" : L"Unsupported";
    const wchar_t* igpuBackend = (c.igpuBackend == IgpuBackend::Capability) ? L"Capability"
        : (c.igpuBackend == IgpuBackend::Flags) ? L"Flags"
        : (c.igpuBackend == IgpuBackend::Gamezone) ? L"GameZone" : L"Unsupported";

    wchar_t bmBuf[256] = {};
    if (includeBenchmark) {
        DriverBenchmarkResult bm = app.driver.RunBenchmark(10);
        if (bm.ok) {
            swprintf_s(bmBuf, 256,
                       L"\r\nDriver IOCTL Benchmark (10x):\r\n"
                       L"  Read : min %.3f ms | avg %.3f ms | max %.3f ms\r\n"
                       L"  Write: min %.3f ms | avg %.3f ms | max %.3f ms\r\n",
                       bm.readMinMs, bm.readAvgMs, bm.readMaxMs,
                       bm.writeMinMs, bm.writeAvgMs, bm.writeMaxMs);
        }
    }

    swprintf_s(outBuf, cap,
               L"Machine: %ls | Family: %ls\r\n"
               L"Admin: %ls | EnergyDrv: %ls | WMI GameZone: %ls | FnLock Inverted: %ls\r\n\r\n"
               L"Microphone      : %ls\r\n"
               L"Touchpad Lock   : %ls (%ls)\r\n"
               L"Fn Lock         : %ls\r\n"
               L"Windows Key Lock: %ls\r\n"
               L"Power Mode      : %ls (%d modes)\r\n"
               L"Battery Mode    : %ls\r\n"
               L"Night Charge    : %ls\r\n"
               L"Always on USB   : %ls\r\n"
               L"Instant Boot    : %ls (%ls)\r\n"
               L"Flip To Start   : %ls (%ls)\r\n"
               L"GPU Working Mode: %ls (GSync=%ls, iGPU=%ls, UMA=%ls)\r\n"
               L"%ls",
               app.machine.productName[0] ? app.machine.productName : L"(unknown)",
               app.machine.family[0] ? app.machine.family : L"(unknown)",
               IsUserAnAdmin() ? L"Yes" : L"No",
               c.energyDriver ? L"Connected" : L"Unavailable",
               c.wmiGameZone ? L"Available" : L"Unavailable",
               app.driver.IsInverted() ? L"Yes" : L"No",
               c.microphone ? (s.micOn ? L"On" : L"Muted") : L"Unsupported",
               c.touchpad != TouchpadBackend::None ? (s.touchpadLocked ? L"Locked" : L"Unlocked") : L"Unsupported",
               tpBackend,
               c.fnLock ? (s.fnLockOn ? L"On" : L"Off") : L"Unsupported",
               c.winKeyLock ? (s.winKeyLocked ? L"Locked" : L"Unlocked") : L"Unsupported",
               !c.powerMode ? L"Unsupported" : (s.powerModeKnown ? FeatureManager::PowerModeLabel(s.powerMode) : L"Unknown"),
               c.powerModeCount,
               c.batteryMode ? FeatureManager::BatteryModeLabel(s.batteryMode) : L"Unsupported",
               c.nightCharge ? (s.nightChargeOn ? L"On" : L"Off") : L"Unsupported",
               c.alwaysOnUsb ? FeatureManager::AlwaysOnUsbLabel(s.alwaysOnUsb) : L"Unsupported",
               c.instantBoot != InstantBootBackend::None ? FeatureManager::InstantBootLabel(s.instantBoot) : L"Unsupported",
               ibBackend,
               c.flipToStart != FlipToStartBackend::None ? (s.flipToStartOn ? L"On" : L"Off") : L"Unsupported",
               fsBackend,
               c.IsGpuModeSupported() ? FeatureManager::GpuModeLabel(s.gpuMode) : L"Unsupported",
               c.gsyncSupported ? L"Yes" : L"No",
               igpuBackend,
               c.biosUmaSupported ? L"Yes" : L"No",
               bmBuf);
}

int RunProbeCli() {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    bool attached = false;
    if (!hOut || hOut == INVALID_HANDLE_VALUE || GetFileType(hOut) == FILE_TYPE_UNKNOWN) {
        attached = AttachConsole(ATTACH_PARENT_PROCESS) != FALSE;
        hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CoInitializeSecurity(nullptr, -1, nullptr, nullptr,
                         RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE,
                         nullptr, EOAC_NONE, nullptr);

    AppState probeApp;
    probeApp.cfg = LoadConfig();
    probeApp.machine = DetectMachineSummary();
    bool inverted = (probeApp.cfg.invertHardwareState == 1) ||
                    (probeApp.cfg.invertHardwareState == -1 && probeApp.machine.autoInverted);
    probeApp.driver.SetInverted(inverted);
    probeApp.features.DetectCapabilities();
    probeApp.snap = probeApp.features.ReadSnapshot(false, false);

    wchar_t report[2048] = {};
    FormatProbeSummary(probeApp, report, 2048, true);
    WriteConsoleLine(hOut, L"TrayLT Hardware Probe\r\n=====================\r\n");
    WriteConsoleLine(hOut, report);

    if (attached) FreeConsole();
    CoUninitialize();
    return 0;
}

void HandleFlyoutToggle(void* user, FlyoutRowId id) {
    auto& app = *static_cast<AppState*>(user);
    bool ok = false;

    switch (id) {
        case FlyoutRowId::Microphone: {
            bool target = !app.snap.micOn;
            ok = app.features.SetMicrophoneOn(target);
            if (ok) {
                app.snap.micOn = target;
                ShowAppOsd(app, target ? OsdIcon::MicOn : OsdIcon::MicOff,
                           target ? L"Microphone On" : L"Microphone Muted");
            }
            break;
        }
        case FlyoutRowId::TouchpadLock: {
            bool target = !app.snap.touchpadLocked;
            ok = app.features.SetTouchpadLocked(target);
            if (ok) {
                app.snap.touchpadLocked = target;
                ShowAppOsd(app, target ? OsdIcon::TouchpadOff : OsdIcon::TouchpadOn,
                           target ? L"Touchpad Locked" : L"Touchpad Unlocked");
            }
            break;
        }
        case FlyoutRowId::FnLock: {
            bool target = !app.snap.fnLockOn;
            ok = app.driver.SetFnLockState(target);
            if (ok) {
                app.engine.NotifyExternalFnLockChange(target);
                app.snap.fnLockOn = target;
                ShowAppOsd(app, target ? OsdIcon::FnLockOn : OsdIcon::FnLockOff,
                           target ? L"Fn Lock On" : L"Fn Lock Off");
            }
            break;
        }
        case FlyoutRowId::WinKeyLock: {
            bool target = !app.snap.winKeyLocked;
            app.lastSelfWinKeyTick = GetTickCount64();
            ok = app.features.SetWinKeyLocked(target);
            if (ok) {
                app.snap.winKeyLocked = target;
                ShowAppOsd(app, target ? OsdIcon::WinKeyOn : OsdIcon::WinKeyOff,
                           target ? L"Windows Key Locked" : L"Windows Key Unlocked");
            }
            break;
        }
        case FlyoutRowId::NightCharge: {
            bool target = !app.snap.nightChargeOn;
            ok = app.features.SetNightChargeOn(target);
            if (ok) {
                app.snap.nightChargeOn = target;
                ShowAppOsd(app, OsdIcon::NightCharge,
                           target ? L"Overnight Charging On" : L"Overnight Charging Off");
            }
            break;
        }
        case FlyoutRowId::FlipToStart: {
            bool target = !app.snap.flipToStartOn;
            ok = app.features.SetFlipToStartOn(target);
            if (ok) {
                app.snap.flipToStartOn = target;
                ShowAppOsd(app, OsdIcon::FlipToStart,
                           target ? L"Flip To Start On" : L"Flip To Start Off");
            }
            break;
        }
        case FlyoutRowId::SmartFnLock: {
            app.cfg.smartFnEnabled = !app.cfg.smartFnEnabled;
            SaveConfig(app.cfg);
            app.engine.ApplyConfig(app.cfg);
            ok = true;
            ShowAppOsd(app, app.cfg.smartFnEnabled ? OsdIcon::FnLockOn : OsdIcon::FnLockOff,
                       app.cfg.smartFnEnabled ? L"Smart Fn Lock On" : L"Smart Fn Lock Off");
            break;
        }
        default:
            break;
    }

    if (ok) {
        app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected(), app.whiteKbLevel);
        UpdateTrayIcon(app, true);
    } else {
        ShowAppOsd(app, OsdIcon::Warning, L"Failed to apply setting");
        RefreshSnapshotAndFlyout(app);
    }
}

void HandleFlyoutSelectKbPreset(void* user, int segIndex) {
    auto& app = *static_cast<AppState*>(user);
    const FlyoutKbMode mode = ResolveFlyoutKbMode(app);
    if (mode == FlyoutKbMode::SpectrumBasic) {
        int targetProfile = std::clamp(segIndex + 1, 1, 6);
        if (app.simKbMode == KbSimMode::Spectrum) {
            app.spectrumProfile = targetProfile;
            ShowBacklightOsd(app);
        } else if (app.kbLighting.SetSpectrumProfile(targetProfile)) {
            app.spectrumProfile = targetProfile;
            ShowBacklightOsd(app);
        } else {
            ShowAppOsd(app, OsdIcon::Warning, L"Failed to switch Spectrum profile");
            app.kbLighting.GetSpectrumProfile(app.spectrumProfile);
        }
        app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected(), ActiveFlyoutKbValue(app));
        return;
    }

    if (app.simKbMode == KbSimMode::White2 || app.simKbMode == KbSimMode::White1) {
        app.whiteKbLevel = segIndex;
        ShowBacklightOsd(app);
    } else if (mode == FlyoutKbMode::SimpleBacklight) {
        if (app.kbLighting.SetBacklightLevel(segIndex, &app.cfg)) {
            app.whiteKbLevel = segIndex;
            ShowBacklightOsd(app);
        } else {
            ShowAppOsd(app, OsdIcon::Warning, L"Failed to set keyboard backlight");
            app.kbLighting.GetBacklightLevel(app.whiteKbLevel);
        }
    } else {
        if (app.kbLighting.SetPresetAndApply(app.cfg, segIndex) || app.cfg.forceEnableKb) {
            ShowBacklightOsd(app);
        } else {
            ShowAppOsd(app, OsdIcon::Warning, L"Failed to apply keyboard preset");
        }
        SaveConfig(app.cfg);
    }
    app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected(), ActiveFlyoutKbValue(app));
    app.kbWindow.RefreshFromExternal();
}

void HandleOpenKeyboardSettings(void* user) {
    auto& app = *static_cast<AppState*>(user);
    if (app.simKbMode != KbSimMode::Auto) return;
    if (app.kbLighting.Kind() != KeyboardKind::FourZoneRgb && !app.cfg.forceEnableKb) return;
    app.kbWindow.Show(app.cfg, app.kbLighting, app.features.Capabilities(), nullptr);
}

void HandleUseBasicKb(void* user) {
    auto& app = *static_cast<AppState*>(user);
    if (app.simKbMode == KbSimMode::Spectrum) {
        app.simSpectrumBasic = true;
    } else {
        app.cfg.spectrumBasicMode = true;
        SaveConfig(app.cfg);
        app.kbLighting.GetSpectrumProfile(app.spectrumProfile);
    }
    app.flyout.SetHardwareContext(app.machine, EffectiveFlyoutCaps(app), EffectiveKbKind(app), ResolveFlyoutKbMode(app));
    app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected(), ActiveFlyoutKbValue(app));
}

void HandleHideKbTile(void* user) {
    auto& app = *static_cast<AppState*>(user);
    if (app.simKbMode != KbSimMode::Auto) {
        app.simKbHidden = true;
    } else {
        app.cfg.hideKbTile = true;
        SaveConfig(app.cfg);
    }
    app.flyout.SetHardwareContext(app.machine, EffectiveFlyoutCaps(app), EffectiveKbKind(app), ResolveFlyoutKbMode(app));
    app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected(), ActiveFlyoutKbValue(app));
}

void HandleFlyoutSelectOption(void* user, FlyoutRowId id, int optionValue) {
    auto& app = *static_cast<AppState*>(user);
    wchar_t osdMsg[128] = {};

    switch (id) {
        case FlyoutRowId::PowerMode: {
            auto target = static_cast<PowerModeState>(optionValue);
            PowerModeState resolved = target;
            if (app.features.ResolvePowerMode(target, resolved)) {
                target = resolved;
            }
            FeatureSetStatus st = app.features.SetPowerMode(target, app.cfg);
            if (st == FeatureSetStatus::Ok) {
                if (app.features.Capabilities().useThinkBookIts) {
                    app.requestedMode = static_cast<int>(target);
                    SetTimer(app.hwnd, kConfirmMode, 5000, nullptr);
                    break;
                }
                app.snap.powerModeKnown = true;
                app.snap.powerMode = target;
                ShowAppOsd(app, IconForPowerMode(target), FeatureManager::PowerModeLabel(target));
            } else if (st == FeatureSetStatus::AcRequired) {
                ShowAppOsd(app, OsdIcon::Warning, L"Plug in AC adapter for this mode");
            } else {
                ShowAppOsd(app, OsdIcon::Warning, L"Failed to set Power Mode");
            }
            break;
        }
        case FlyoutRowId::BatteryMode: {
            auto target = static_cast<BatteryModeState>(optionValue);
            if (app.features.SetBatteryMode(target)) {
                app.snap.batteryMode = target;
                swprintf_s(osdMsg, 128, L"Battery: %ls", FeatureManager::BatteryModeLabel(target));
                ShowAppOsd(app, OsdIcon::Battery, osdMsg);
            } else {
                ShowAppOsd(app, OsdIcon::Warning, L"Failed to set Battery Mode");
            }
            break;
        }
        case FlyoutRowId::AlwaysOnUsb: {
            auto target = static_cast<AlwaysOnUsbState>(optionValue);
            if (app.features.SetAlwaysOnUsb(target)) {
                app.snap.alwaysOnUsb = target;
                swprintf_s(osdMsg, 128, L"Always on USB: %ls", FeatureManager::AlwaysOnUsbLabel(target));
                ShowAppOsd(app, OsdIcon::Usb, osdMsg);
            } else {
                ShowAppOsd(app, OsdIcon::Warning, L"Failed to set Always on USB");
            }
            break;
        }
        case FlyoutRowId::InstantBoot: {
            auto target = static_cast<InstantBootState>(optionValue);
            if (app.features.SetInstantBoot(target)) {
                app.snap.instantBoot = target;
                swprintf_s(osdMsg, 128, L"Instant Boot: %ls", FeatureManager::InstantBootLabel(target));
                ShowAppOsd(app, OsdIcon::InstantBoot, osdMsg);
            } else {
                ShowAppOsd(app, OsdIcon::Warning, L"Failed to set Instant Boot");
            }
            break;
        }
        case FlyoutRowId::GpuWorkingMode: {
            auto target = static_cast<GpuWorkingModeState>(optionValue);
            GpuWorkingModeState resolved = target;
            if (app.features.ResolveGpuMode(target, resolved)) {
                target = resolved;
            }
            FeatureSetStatus st = app.features.SetGpuWorkingMode(target);
            if (st == FeatureSetStatus::Ok) {
                app.snap.gpuMode = target;
                swprintf_s(osdMsg, 128, L"GPU Mode: %ls", FeatureManager::GpuModeLabel(target));
                ShowAppOsd(app, OsdIcon::GpuMode, osdMsg);
            } else if (st == FeatureSetStatus::RebootRequired) {
                app.snap.gpuMode = target;
                swprintf_s(osdMsg, 128, L"GPU Mode: %ls (Reboot required)", FeatureManager::GpuModeLabel(target));
                ShowAppOsd(app, OsdIcon::GpuMode, osdMsg);
            } else if (st == FeatureSetStatus::DgpuActiveWarning) {
                ShowAppOsd(app, OsdIcon::Warning, L"Close apps using dGPU first");
            } else {
                ShowAppOsd(app, OsdIcon::Warning, L"Failed to change GPU Mode");
            }
            break;
        }
        default:
            break;
    }

    app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected());
    UpdateTrayIcon(app, true);
}

int PowerSource() {
    SYSTEM_POWER_STATUS status{};
    return (GetSystemPowerStatus(&status) && status.ACLineStatus <= 1) ? static_cast<int>(status.ACLineStatus) : -1;
}

void ReadSlider(AppState& app) {
    auto& snap = app.snap;
    const auto previous = snap.powerMode;
    const bool wasKnown = snap.powerModeKnown;
    snap.powerModeKnown = app.features.GetPowerMode(snap.powerMode);
    if (snap.powerModeKnown) {
        if (app.requestedMode == static_cast<int>(snap.powerMode)) {
            app.requestedMode = -1;
            KillTimer(app.hwnd, kConfirmMode);
        }
        if (!wasKnown || previous != snap.powerMode) {
            app.features.SyncWindowsPowerMode(snap.powerMode, app.cfg.syncWindowsPowerMode);
            ShowAppOsd(app, IconForPowerMode(snap.powerMode), FeatureManager::PowerModeLabel(snap.powerMode));
        }
    }
    app.flyout.UpdateState(snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected(), app.whiteKbLevel);
    UpdateTrayIcon(app, true);
}

bool Allowed(const AppState& app, int source, PowerModeState mode) {
    return source != 0 || app.cfg.allowAllPowerModesOnBattery ||
           mode == PowerModeState::Quiet || mode == PowerModeState::Balance;
}

void ApplySource(AppState& app, bool force = false) {
    int source = PowerSource();
    if (source < 0 || (!force && app.lastSource == source)) return;
    app.lastSource = source;
    app.snap.acConnected = (source == 1);
    app.kbLighting.OnPowerSourceChanged(source == 1);
    app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected(), app.whiteKbLevel);
    int targetRaw = source ? app.cfg.acDefault : app.cfg.batteryDefault;
    if (targetRaw < 0) return;

    PowerModeState resolved{};
    if (!app.features.ResolvePowerMode(static_cast<PowerModeState>(targetRaw), resolved)) return;
    if (!Allowed(app, source, resolved)) {
        if (!app.features.ResolvePowerMode(PowerModeState::Balance, resolved) || !Allowed(app, source, resolved)) {
            return;
        }
    }

    PowerModeState current{};
    if (!app.features.GetPowerMode(current) || current != resolved || app.requestedMode >= 0) {
        HandleFlyoutSelectOption(&app, FlyoutRowId::PowerMode, static_cast<int>(resolved));
    } else {
        app.snap.powerMode = current;
        app.snap.powerModeKnown = true;
        UpdateTrayIcon(app, true);
    }
}

HMENU BuildModeSubmenu(const AppState& app, UINT base, int selected, int sourceFilter, bool includeUnchanged) {
    const auto& caps = app.features.Capabilities();
    HMENU sub = CreatePopupMenu();
    if (!sub) return nullptr;
    if (includeUnchanged) {
        AppendMenuW(sub, MF_STRING | (selected == -1 ? MF_CHECKED : MF_UNCHECKED), base, L"Unchanged");
    }
    for (int i = 0; i < caps.powerModeCount; ++i) {
        PowerModeState mode = caps.powerModes[i];
        UINT flags = MF_STRING | (selected == static_cast<int>(mode) ? MF_CHECKED : MF_UNCHECKED);
        if (!Allowed(app, sourceFilter, mode)) flags |= MF_GRAYED;
        AppendMenuW(sub, flags, base + static_cast<UINT>(i) + 1u, FeatureManager::PowerModeLabel(mode));
    }
    return sub;
}

void ShowContextMenu(AppState& app, POINT pt) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    wchar_t header[128] = {};
    swprintf_s(header, 128, L"TrayLT (%ls)",
               app.machine.productName[0] ? app.machine.productName : L"Lenovo");
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, header);
    AppendMenuW(menu, MF_STRING, IDM_OPEN_PANEL, L"Open Quick Panel");
    SetMenuDefaultItem(menu, IDM_OPEN_PANEL, FALSE);

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    const auto& caps = app.features.Capabilities();
    const int source = PowerSource();
    HMENU currentMenu = nullptr;
    if (caps.powerMode) {
        int currentModeVal = app.snap.powerModeKnown ? static_cast<int>(app.snap.powerMode) : -1;
        if (HMENU switchSub = BuildModeSubmenu(app, IDM_MODE_NOW, currentModeVal, source, false)) {
            if (AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(switchSub), L"Switch Mode")) {
                currentMenu = switchSub;
            } else {
                DestroyMenu(switchSub);
            }
        }
    }

    if (HMENU powOptSub = CreatePopupMenu()) {
        if (caps.powerMode) {
            AppendMenuW(powOptSub, MF_STRING | MF_GRAYED, 0,
                        source == 1 ? L"Plugged in" : (source == 0 ? L"On battery" : L"Power source unknown"));
            if (HMENU batSub = BuildModeSubmenu(app, IDM_MODE_BATTERY, app.cfg.batteryDefault, 0, true)) {
                if (!AppendMenuW(powOptSub, MF_POPUP, reinterpret_cast<UINT_PTR>(batSub), L"Battery Default")) {
                    DestroyMenu(batSub);
                }
            }
            if (HMENU acSub = BuildModeSubmenu(app, IDM_MODE_AC, app.cfg.acDefault, 1, true)) {
                if (!AppendMenuW(powOptSub, MF_POPUP, reinterpret_cast<UINT_PTR>(acSub), L"Plugged-in Default")) {
                    DestroyMenu(acSub);
                }
            }
            AppendMenuW(powOptSub, MF_SEPARATOR, 0, nullptr);
        }
        AppendMenuW(powOptSub, MF_STRING | (app.cfg.syncWindowsPowerMode ? MF_CHECKED : MF_UNCHECKED),
                    IDM_SYNC_WIN_POWER, L"Sync Windows Power Mode");
        AppendMenuW(powOptSub, MF_STRING | (app.cfg.allowAllPowerModesOnBattery ? MF_CHECKED : MF_UNCHECKED),
                    IDM_ALLOW_BATT_PERF, L"Allow Performance on Battery");
        if (caps.powerMode) {
            AppendMenuW(powOptSub, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(powOptSub, MF_STRING, IDM_MODE_INFO, L"Power Mode Diagnostics...");
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(powOptSub), L"Power Options");
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    if (HMENU smartSub = CreatePopupMenu()) {
        AppendMenuW(smartSub, MF_STRING | (app.cfg.smartFnEnabled ? MF_CHECKED : MF_UNCHECKED),
                    IDM_ENABLE_SMART, L"Enable Smart Fn Lock");
        AppendMenuW(smartSub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(smartSub, MF_STRING | (app.cfg.triggerCtrl ? MF_CHECKED : MF_UNCHECKED),
                    IDM_TRIG_CTRL, L"Trigger: Ctrl");
        AppendMenuW(smartSub, MF_STRING | (app.cfg.triggerAlt ? MF_CHECKED : MF_UNCHECKED),
                    IDM_TRIG_ALT, L"Trigger: Alt");
        AppendMenuW(smartSub, MF_STRING | (app.cfg.triggerShift ? MF_CHECKED : MF_UNCHECKED),
                    IDM_TRIG_SHIFT, L"Trigger: Shift");

        if (HMENU threshSub = CreatePopupMenu()) {
            auto addThresh = [&](UINT id, const wchar_t* label, int val) {
                AppendMenuW(threshSub, MF_STRING | (app.cfg.holdThresholdMs == val ? MF_CHECKED : MF_UNCHECKED), id, label);
            };
            addThresh(IDM_THRESH_0,   L"0 ms (Instant)",     0);
            addThresh(IDM_THRESH_30,  L"30 ms (Ultra Fast)", 30);
            addThresh(IDM_THRESH_80,  L"80 ms (Balanced)",   80);
            addThresh(IDM_THRESH_180, L"180 ms (LLT Default)", 180);
            AppendMenuW(smartSub, MF_POPUP, reinterpret_cast<UINT_PTR>(threshSub), L"Hold Threshold");
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(smartSub), L"Smart Fn Lock");
    }

    if (HMENU osdSub = CreatePopupMenu()) {
        AppendMenuW(osdSub, MF_STRING | (app.cfg.showNotifications ? MF_CHECKED : MF_UNCHECKED),
                    IDM_OSD_ENABLE, L"Show OSD Notifications");
        AppendMenuW(osdSub, MF_STRING | (app.cfg.capsNumLockNotifications ? MF_CHECKED : MF_UNCHECKED),
                    IDM_OSD_LOCK_KEYS, L"Caps Lock & Num Lock");
        if (HMENU posSub = CreatePopupMenu()) {
            auto addPos = [&](UINT id, const wchar_t* label, OsdPosition pos) {
                AppendMenuW(posSub, MF_STRING | (app.cfg.notificationPosition == pos ? MF_CHECKED : MF_UNCHECKED), id, label);
            };
            addPos(IDM_OSD_POS_BC, L"Bottom Center", OsdPosition::BottomCenter);
            addPos(IDM_OSD_POS_BR, L"Bottom Right",  OsdPosition::BottomRight);
            addPos(IDM_OSD_POS_TC, L"Top Center",    OsdPosition::TopCenter);
            addPos(IDM_OSD_POS_TR, L"Top Right",     OsdPosition::TopRight);
            AppendMenuW(osdSub, MF_POPUP, reinterpret_cast<UINT_PTR>(posSub), L"Position");
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(osdSub), L"Notifications");
    }

    if (caps.powerMode) {
        if (HMENU traySub = CreatePopupMenu()) {
            AppendMenuW(traySub, MF_STRING, IDM_TRAY_ICON_MONO, L"Monochrome (Off)");
            AppendMenuW(traySub, MF_STRING, IDM_TRAY_ICON_ACCENT, L"Accent");
            AppendMenuW(traySub, MF_STRING, IDM_TRAY_ICON_BADGE, L"Letter Badge");
            UINT radioSel = (app.cfg.trayIconStyle == TrayIconStyle::Accent) ? IDM_TRAY_ICON_ACCENT
                : (app.cfg.trayIconStyle == TrayIconStyle::LetterBadge) ? IDM_TRAY_ICON_BADGE
                : IDM_TRAY_ICON_MONO;
            CheckMenuRadioItem(traySub, IDM_TRAY_ICON_MONO, IDM_TRAY_ICON_BADGE, radioSel, MF_BYCOMMAND);
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(traySub), L"Tray Icon");
        }
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_RUN_ONBOARDING, L"Setup Assistant...");
    AppendMenuW(menu, MF_STRING | (IsRunAtStartupEnabled() ? MF_CHECKED : MF_UNCHECKED),
                IDM_RUN_STARTUP, L"Run at Windows Startup");
    if (HMENU advSub = CreatePopupMenu()) {
        AppendMenuW(advSub, MF_STRING, IDM_PROBE_DIALOG, L"Hardware Probe && Benchmark...");
        AppendMenuW(advSub, MF_STRING, IDM_OPEN_INI, L"Open Config (TrayLT.ini)");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(advSub), L"Advanced");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_ABOUT_DIALOG, L"About TrayLT");
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Exit");

    SetForegroundWindow(app.hwnd);
    if (app.flyout.IsVisible()) {
        app.flyout.Hide();
    }

    app.inContextMenu = true;
    HHOOK mouseHook = SetWindowsHookExW(WH_MOUSE_LL, ContextMenuMouseProc, app.hInst, 0);
    app.switchModeMenu = currentMenu;
    RefreshModeChecks(app);
    TrackPopupMenuEx(menu, TPM_RIGHTALIGN | TPM_BOTTOMALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, app.hwnd, nullptr);
    app.switchModeMenu = nullptr;
    if (mouseHook) {
        UnhookWindowsHookEx(mouseHook);
    }
    app.inContextMenu = false;
    PostMessageW(app.hwnd, WM_NULL, 0, 0);

    DestroyMenu(menu);
}

void HandleOpenSettingsMenu(void* user, POINT screenPt) {
    auto& app = *static_cast<AppState*>(user);
    ShowContextMenu(app, screenPt);
}

void HandleMenuCommand(AppState& app, UINT cmdId) {
    if (cmdId >= IDM_MODE_NOW && cmdId < IDM_MODE_AC + 10) {
        UINT base = (cmdId >= IDM_MODE_AC) ? IDM_MODE_AC
            : (cmdId >= IDM_MODE_BATTERY) ? IDM_MODE_BATTERY : IDM_MODE_NOW;
        int index = static_cast<int>(cmdId - base) - 1;
        const auto& caps = app.features.Capabilities();
        if (index >= caps.powerModeCount) return;
        int mode = (index < 0) ? -1 : static_cast<int>(caps.powerModes[index]);
        if (base == IDM_MODE_NOW) {
            if (mode >= 0) {
                HandleFlyoutSelectOption(&app, FlyoutRowId::PowerMode, mode);
            }
        } else {
            bool ac = (base == IDM_MODE_AC);
            (ac ? app.cfg.acDefault : app.cfg.batteryDefault) = mode;
            SaveConfig(app.cfg);
            if (PowerSource() == static_cast<int>(ac)) {
                ApplySource(app, true);
            }
        }
        return;
    }

    switch (cmdId) {
        case IDM_MODE_INFO: {
            wchar_t text[512]{};
            app.features.DescribePowerMode(text, 512);
            wcscat_s(text, 512, app.features.Capabilities().useThinkBookIts
                ? L"\r\nEnergyDrv key listener: off (Lenovo handles Fn+Q)"
                : L"\r\nEnergyDrv key listener: enabled");
            MessageBoxW(app.hwnd, text, L"TrayLT - Power Mode Diagnostics", MB_OK | MB_ICONINFORMATION);
            break;
        }
        case IDM_TRAY_ICON_MONO:
        case IDM_TRAY_ICON_ACCENT:
        case IDM_TRAY_ICON_BADGE:
            app.cfg.trayIconStyle = (cmdId == IDM_TRAY_ICON_ACCENT) ? TrayIconStyle::Accent
                : (cmdId == IDM_TRAY_ICON_BADGE) ? TrayIconStyle::LetterBadge
                : TrayIconStyle::Monochrome;
            app.renderedMode = -99;
            SaveConfig(app.cfg);
            UpdateTrayIcon(app, true);
            break;
        case IDM_OPEN_PANEL: {
            POINT pt{};
            GetCursorPos(&pt);
            RefreshSnapshotAndFlyout(app);
            app.flyout.ShowAtTray(pt, true);
            break;
        }
        case IDM_ENABLE_SMART:
            app.cfg.smartFnEnabled = !app.cfg.smartFnEnabled;
            SaveConfig(app.cfg);
            app.engine.ApplyConfig(app.cfg);
            RefreshSnapshotAndFlyout(app);
            UpdateTrayIcon(app, true);
            break;

        case IDM_TRIG_CTRL:
            app.cfg.triggerCtrl = !app.cfg.triggerCtrl;
            SaveConfig(app.cfg);
            app.engine.ApplyConfig(app.cfg);
            break;

        case IDM_TRIG_ALT:
            app.cfg.triggerAlt = !app.cfg.triggerAlt;
            SaveConfig(app.cfg);
            app.engine.ApplyConfig(app.cfg);
            break;

        case IDM_TRIG_SHIFT:
            app.cfg.triggerShift = !app.cfg.triggerShift;
            SaveConfig(app.cfg);
            app.engine.ApplyConfig(app.cfg);
            break;

        case IDM_THRESH_0:
        case IDM_THRESH_30:
        case IDM_THRESH_80:
        case IDM_THRESH_180:
            app.cfg.holdThresholdMs = (cmdId == IDM_THRESH_0) ? 0
                : (cmdId == IDM_THRESH_30) ? 30
                : (cmdId == IDM_THRESH_80) ? 80 : 180;
            SaveConfig(app.cfg);
            app.engine.ApplyConfig(app.cfg);
            break;

        case IDM_OSD_ENABLE:
            app.cfg.showNotifications = !app.cfg.showNotifications;
            SaveConfig(app.cfg);
            break;

        case IDM_OSD_LOCK_KEYS:
            app.cfg.capsNumLockNotifications = !app.cfg.capsNumLockNotifications;
            SaveConfig(app.cfg);
            break;

        case IDM_OSD_POS_BR:
        case IDM_OSD_POS_BC:
        case IDM_OSD_POS_TR:
        case IDM_OSD_POS_TC:
            app.cfg.notificationPosition = (cmdId == IDM_OSD_POS_BR) ? OsdPosition::BottomRight
                : (cmdId == IDM_OSD_POS_TR) ? OsdPosition::TopRight
                : (cmdId == IDM_OSD_POS_TC) ? OsdPosition::TopCenter : OsdPosition::BottomCenter;
            SaveConfig(app.cfg);
            ShowAppOsd(app, OsdIcon::Info, L"Notification position updated");
            break;

        case IDM_SYNC_WIN_POWER:
            app.cfg.syncWindowsPowerMode = !app.cfg.syncWindowsPowerMode;
            SaveConfig(app.cfg);
            break;

        case IDM_ALLOW_BATT_PERF:
            app.cfg.allowAllPowerModesOnBattery = !app.cfg.allowAllPowerModesOnBattery;
            SaveConfig(app.cfg);
            break;

        case IDM_PROBE_DIALOG: {
            RefreshSnapshotAndFlyout(app);
            wchar_t report[2048] = {};
            FormatProbeSummary(app, report, 2048, true);
            MessageBoxW(app.hwnd, report, L"TrayLT Hardware Probe", MB_OK | MB_ICONINFORMATION);
            UpdateTrayIcon(app, true);
            break;
        }

        case IDM_RUN_ONBOARDING: {
            SoftwareDisablerReport swReport = ProbeLenovoSoftware();
            app.onboarding.Show(app.machine, app.cfg, swReport, OnboardingStep::Start);
            break;
        }

        case IDM_RUN_STARTUP:
            if (!SetRunAtStartup(!IsRunAtStartupEnabled())) {
                MessageBoxW(app.hwnd, L"Failed to update Windows Task Scheduler startup entry.",
                            L"TrayLT", MB_OK | MB_ICONWARNING);
            }
            break;

        case IDM_OPEN_INI: {
            wchar_t iniPath[MAX_PATH] = {};
            GetIniPath(iniPath, MAX_PATH);
            SaveConfig(app.cfg);
            ShellExecuteW(app.hwnd, L"open", iniPath, nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }

        case IDM_ABOUT_DIALOG:
            app.about.Show(nullptr);
            break;

        case IDM_EXIT:
            DestroyWindow(app.hwnd);
            break;
    }
}

void ToggleMicrophoneFromHotkey(AppState& app) {
    ULONGLONG now = GetTickCount64();
    if (now - app.lastMicHotkeyTick < 250) return;
    app.lastMicHotkeyTick = now;

    bool curOn = true;
    if (app.features.GetMicrophoneOn(curOn)) {
        bool target = !curOn;
        if (app.features.SetMicrophoneOn(target)) {
            app.snap.micOn = target;
            app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected());
            ShowAppOsd(app, target ? OsdIcon::MicOn : OsdIcon::MicOff,
                       target ? L"Microphone On" : L"Microphone Muted");
        }
    }
}

void CycleFourZoneFromHotkey(AppState& app) {
    ULONGLONG now = GetTickCount64();
    if (app.lastFnSpaceTick != 0 && (now - app.lastFnSpaceTick) < 150ULL) {
        return;
    }
    app.lastFnSpaceTick = now;

    if (app.simKbMode != KbSimMode::Auto) return;
    if (app.kbLighting.Kind() != KeyboardKind::FourZoneRgb) return;

    app.kbLighting.ClaimLightOwner();
    int nextPreset = (app.cfg.activeKbPreset + 1) % 5;
    app.kbLighting.SetPresetAndApply(app.cfg, nextPreset);
    SaveConfig(app.cfg);
    app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected(), app.whiteKbLevel);
    app.kbWindow.RefreshFromExternal();
    ShowBacklightOsd(app);
}

void HandleLightProfileEvent(AppState& app) {
    if (app.features.IsLenovoFnKeysRunning()) return;
    if (app.kbLighting.Kind() == KeyboardKind::FourZoneRgb) {
        CycleFourZoneFromHotkey(app);
    }
}

void HandleDriverKeyEvent(AppState& app, uint32_t keyMask) {
    bool fnKeysRunning = app.features.IsLenovoFnKeysRunning();

    if ((keyMask & DRIVER_KEY_FN_F4) && !fnKeysRunning && app.features.Capabilities().microphone) {
        ToggleMicrophoneFromHotkey(app);
    }

    if ((keyMask & DRIVER_KEY_FN_F10) && !app.features.ConsumeExpectedTouchpadEcho()) {
        if (app.features.Capabilities().touchpad == TouchpadBackend::Precision) {
            // Precision Touchpad registry updates right after Windows handles the hotkey.
            SetTimer(app.hwnd, kTimerTpRead, 60, nullptr);
        } else if (app.features.Capabilities().touchpad == TouchpadBackend::Wmi) {
            bool locked = false;
            if (app.features.GetTouchpadLocked(locked)) {
                app.snap.touchpadLocked = locked;
                app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected(), app.whiteKbLevel);
                ShowAppOsd(app, locked ? OsdIcon::TouchpadOff : OsdIcon::TouchpadOn,
                           locked ? L"Touchpad Locked" : L"Touchpad Unlocked");
            }
        }
    }

    if ((keyMask & DRIVER_KEY_FN_SPACE) && !fnKeysRunning) {
        if (app.kbLighting.Kind() == KeyboardKind::FourZoneRgb) {
            CycleFourZoneFromHotkey(app);
        } else if (app.kbLighting.Kind() == KeyboardKind::WhiteOnly) {
            SetTimer(app.hwnd, kTimerKbRead, 120, nullptr);
        }
    }
}

void HandleUtilityEvent(AppState& app, int32_t val) {
    if (val == UTILITY_FN_LOCK_ON || val == UTILITY_FN_LOCK_OFF) {
        bool isOn = (val == UTILITY_FN_LOCK_ON);
        app.engine.NotifyExternalFnLockChange(isOn);
        app.snap.fnLockOn = isOn;
        app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected());
        UpdateTrayIcon(app, true);
        if (!app.engine.ShouldSuppressFnLockOsd()) {
            ShowAppOsd(app, isOn ? OsdIcon::FnLockOn : OsdIcon::FnLockOff,
                       isOn ? L"Fn Lock On" : L"Fn Lock Off");
        }
        return;
    }

    if (val == UTILITY_CAMERA_ON || val == UTILITY_CAMERA_OFF) {
        bool isOn = (val == UTILITY_CAMERA_ON);
        ShowAppOsd(app, isOn ? OsdIcon::CameraOn : OsdIcon::CameraOff,
                   isOn ? L"Camera On" : L"Camera Off");
        return;
    }

    if (app.features.IsLenovoFnKeysRunning()) return;

    if (val == UTILITY_FN_F4 && app.features.Capabilities().microphone) {
        ToggleMicrophoneFromHotkey(app);
    } else if (val == UTILITY_FN_F8_TB && app.features.Capabilities().touchpad == TouchpadBackend::Precision) {
        bool locked = false;
        if (app.features.GetTouchpadLocked(locked)) {
            bool target = !locked;
            app.features.SetTouchpadLocked(target);
            SetTimer(app.hwnd, kTimerTpRead, 60, nullptr);
        }
    }
}

void HandleThermalEvent(AppState& app, int32_t rawMode) {
    if (app.features.Capabilities().useThinkBookIts) {
        ReadSlider(app);
        return;
    }
    PowerModeState mode = PowerModeState::Balance;
    switch (rawMode - 1) {
        case 0:   mode = PowerModeState::Quiet; break;
        case 1:   mode = PowerModeState::Balance; break;
        case 2:   mode = PowerModeState::Performance; break;
        case 223: mode = PowerModeState::Extreme; break;
        case 254: mode = PowerModeState::Custom; break;
        default:  return;
    }

    app.snap.powerModeKnown = true;
    app.snap.powerMode = mode;
    app.features.SyncWindowsPowerMode(mode, app.cfg.syncWindowsPowerMode);
    app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected());
    UpdateTrayIcon(app, true);

    if (!app.features.ConsumeSuppressedThermalEvent()) {
        ShowAppOsd(app, IconForPowerMode(mode), FeatureManager::PowerModeLabel(mode));
    }
}

void HandleLockKeyCheck(AppState& app, WPARAM vkCode) {
    if (vkCode == VK_CAPITAL) {
        bool isOn = (GetKeyState(VK_CAPITAL) & 0x1) != 0;
        if (isOn != app.lastCapsLockOn) {
            app.lastCapsLockOn = isOn;
            if (app.cfg.capsNumLockNotifications) {
                ShowAppOsd(app, isOn ? OsdIcon::CapsLockOn : OsdIcon::CapsLockOff,
                           isOn ? L"Caps Lock On" : L"Caps Lock Off");
            }
        }
    } else if (vkCode == VK_NUMLOCK) {
        bool isOn = (GetKeyState(VK_NUMLOCK) & 0x1) != 0;
        if (isOn != app.lastNumLockOn) {
            app.lastNumLockOn = isOn;
            if (app.cfg.capsNumLockNotifications) {
                ShowAppOsd(app, isOn ? OsdIcon::NumLockOn : OsdIcon::NumLockOff,
                           isOn ? L"Num Lock On" : L"Num Lock Off");
            }
        }
    }
}

void HandleWinKeyEvent(AppState& app, int32_t lockedVal) {
    if (!app.features.Capabilities().winKeyLock) return;

    // LENOVO_GAMEZONE_KEYLOCK_STATUS_EVENT (KeyLockState) is a shared EC bitmask
    // fired for both Win Key lock (0x02) and Touchpad lock (0x04). Query the
    // authoritative Win Key status so Touchpad lock never flips the Win Key tile.
    bool locked = false;
    if (!app.features.GetWinKeyLocked(locked)) {
        locked = (lockedVal & 0x02) != 0;
    }

    if (locked == app.snap.winKeyLocked) {
        return;
    }

    app.snap.winKeyLocked = locked;
    app.flyout.UpdateState(app.snap, app.cfg, app.engine.IsOverridden(), app.engine.IsDriverConnected(), app.whiteKbLevel);

    if (app.lastSelfWinKeyTick != 0 && (GetTickCount64() - app.lastSelfWinKeyTick) < 600ULL) {
        return;
    }
    ShowAppOsd(app, locked ? OsdIcon::WinKeyOn : OsdIcon::WinKeyOff,
               locked ? L"Windows Key Locked" : L"Windows Key Unlocked");
}

LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_app) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        bool isUp   = (wParam == WM_KEYUP   || wParam == WM_SYSKEYUP);
        if (isDown || isUp) {
            GetKeyTap().OnKey(kb->vkCode, kb->flags, isDown);
            g_app->engine.OnKeyEvent(kb->vkCode, isDown);
            if (isUp && (kb->vkCode == VK_CAPITAL || kb->vkCode == VK_NUMLOCK) && g_app->hwnd) {
                PostMessageW(g_app->hwnd, WM_APP_CHECK_LOCK_KEY, static_cast<WPARAM>(kb->vkCode), 0);
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (!g_app) {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    if (msg == g_app->wmTaskbarCreated && g_app->wmTaskbarCreated != 0) {
        g_app->trayAdded = false;
        UpdateTrayIcon(*g_app, false);
        return 0;
    }

    switch (msg) {
        case WM_TRAYICON:
            if (lParam == WM_LBUTTONUP) {
                if (g_app->flyout.IsVisible()) {
                    g_app->flyout.Hide();
                } else {
                    POINT pt{};
                    GetCursorPos(&pt);
                    RefreshSnapshotAndFlyout(*g_app);
                    g_app->flyout.ShowAtTray(pt);
                }
            } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                POINT pt{};
                GetCursorPos(&pt);
                ShowContextMenu(*g_app, pt);
            }
            return 0;

        case WM_COMMAND:
            HandleMenuCommand(*g_app, LOWORD(wParam));
            return 0;

        case WM_APP_FNLOCK_CHANGED:
            g_app->snap.fnLockOn = g_app->engine.IsCachedFnLockOn();
            g_app->flyout.UpdateState(g_app->snap, g_app->cfg, g_app->engine.IsOverridden(), g_app->engine.IsDriverConnected(), g_app->whiteKbLevel);
            UpdateTrayIcon(*g_app, true);
            return 0;

        case WM_APP_DRIVER_KEY:
            HandleDriverKeyEvent(*g_app, static_cast<uint32_t>(wParam));
            return 0;

        case WM_APP_UTILITY_EVENT:
            HandleUtilityEvent(*g_app, static_cast<int32_t>(wParam));
            return 0;

        case WM_APP_THERMAL_EVENT:
            HandleThermalEvent(*g_app, static_cast<int32_t>(wParam));
            return 0;

        case WM_APP_WINKEY_EVENT:
            HandleWinKeyEvent(*g_app, static_cast<int32_t>(wParam));
            return 0;

        case WM_APP_LIGHT_PROFILE_EVENT:
            HandleLightProfileEvent(*g_app);
            return 0;

        case WM_APP_CHECK_LOCK_KEY:
            HandleLockKeyCheck(*g_app, wParam);
            return 0;

        case WM_APP_CLOSE_MENU:
            EndMenu();
            return 0;

        case WM_APP_OPEN_SETUP: {
            SoftwareDisablerReport swReport = ProbeLenovoSoftware();
            g_app->onboarding.Show(g_app->machine, g_app->cfg, swReport, OnboardingStep::Start);
            return 0;
        }

        case WM_SETTINGCHANGE:
            if (lParam && _wcsicmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0) {
                RebuildTrayIcon(*g_app);
                UpdateTrayIcon(*g_app, true);
            }
            return 0;

        case WM_ITS_CHANGED:
            WatchSlider(*g_app);
            ReadSlider(*g_app);
            return 0;

        case WM_TIMER:
            if (wParam == kConfirmMode) {
                KillTimer(hwnd, kConfirmMode);
                ReadSlider(*g_app);
                if (g_app->requestedMode >= 0) {
                    ShowAppOsd(*g_app, OsdIcon::Warning, L"Mode change not confirmed");
                }
                g_app->requestedMode = -1;
                return 0;
            }
            if (wParam == kTimerTpRead) {
                KillTimer(hwnd, kTimerTpRead);
                bool locked = false;
                if (g_app->features.GetTouchpadLocked(locked)) {
                    g_app->snap.touchpadLocked = locked;
                    g_app->flyout.UpdateState(g_app->snap, g_app->cfg, g_app->engine.IsOverridden(), g_app->engine.IsDriverConnected(), g_app->whiteKbLevel);
                    ShowAppOsd(*g_app, locked ? OsdIcon::TouchpadOff : OsdIcon::TouchpadOn,
                               locked ? L"Touchpad Locked" : L"Touchpad Unlocked");
                }
                return 0;
            }
            if (wParam == kTimerKbRead) {
                KillTimer(hwnd, kTimerKbRead);
                if (g_app->kbLighting.GetBacklightLevel(g_app->whiteKbLevel)) {
                    g_app->flyout.UpdateState(g_app->snap, g_app->cfg, g_app->engine.IsOverridden(), g_app->engine.IsDriverConnected(), g_app->whiteKbLevel);
                    ShowBacklightOsd(*g_app);
                }
                return 0;
            }
            return 0;

        case WM_WTSSESSION_CHANGE:
            if (wParam == WTS_SESSION_LOCK) {
                g_app->kbLighting.OnSessionLock(true);
            } else if (wParam == WTS_SESSION_UNLOCK) {
                g_app->kbLighting.OnSessionLock(false);
            }
            return 0;

        case WM_POWERBROADCAST:
            if (wParam == PBT_APMSUSPEND) {
                g_app->kbLighting.OnSuspend();
            } else if (wParam == PBT_POWERSETTINGCHANGE && lParam) {
                const auto* ps = reinterpret_cast<const POWERBROADCAST_SETTING*>(lParam);
                if (IsEqualGUID(ps->PowerSetting, GUID_CONSOLE_DISPLAY_STATE) && ps->DataLength >= sizeof(DWORD)) {
                    DWORD state = *reinterpret_cast<const DWORD*>(ps->Data);
                    g_app->kbLighting.OnDisplayState(state != 0);
                }
            } else if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
                g_app->engine.OnPowerResume();
                g_app->listeners.OnPowerResume();
                g_app->kbLighting.OnResume(g_app->cfg);
                WatchSlider(*g_app);
                RefreshSnapshotAndFlyout(*g_app);
                UpdateTrayIcon(*g_app, true);
            }
            if (wParam == PBT_APMPOWERSTATUSCHANGE || wParam == PBT_APMRESUMEAUTOMATIC ||
                wParam == PBT_APMRESUMESUSPEND) {
                ApplySource(*g_app);
            }
            return TRUE;

        case WM_QUERYENDSESSION:
            return TRUE;

        case WM_ENDSESSION:
            if (wParam) {
                StopSliderWatch(*g_app);
                g_app->listeners.Stop();
                g_app->kbLighting.Shutdown();
                g_app->engine.Stop();
                RemoveTrayIcon(*g_app);
            }
            return 0;

        case WM_DESTROY:
            if (g_app->kbHook) {
                UnhookWindowsHookEx(g_app->kbHook);
                g_app->kbHook = nullptr;
            }
            if (g_app->displayNotify) {
                UnregisterPowerSettingNotification(g_app->displayNotify);
                g_app->displayNotify = nullptr;
            }
            if (g_app->wtsRegistered) {
                WTSUnRegisterSessionNotification(hwnd);
                g_app->wtsRegistered = false;
            }
            StopSliderWatch(*g_app);
            g_app->listeners.Stop();
            g_app->kbLighting.Shutdown();
            g_app->engine.Stop();
            g_app->kbWindow.Shutdown();
            g_app->about.Shutdown();
            g_app->onboarding.Shutdown();
            g_app->flyout.Shutdown();
            g_app->osd.Shutdown();
            RemoveTrayIcon(*g_app);
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int) {
    const wchar_t* cmdLine = GetCommandLineW();
    if (cmdLine && (wcsstr(cmdLine, L"--probe") || wcsstr(cmdLine, L"--test-driver"))) {
        return RunProbeCli();
    }
    const bool forceSetup = cmdLine && wcsstr(cmdLine, L"--setup") != nullptr;

    HANDLE mutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (forceSetup) {
            if (HWND existing = FindWindowW(kWindowClass, nullptr)) {
                PostMessageW(existing, WM_APP_OPEN_SETUP, 0, 0);
            }
        }
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CoInitializeSecurity(nullptr, -1, nullptr, nullptr,
                         RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE,
                         nullptr, EOAC_NONE, nullptr);

    AppState app;
    app.hInst = hInstance;
    if (cmdLine) {
        if (wcsstr(cmdLine, L"--sim-kb=white2")) app.simKbMode = KbSimMode::White2;
        else if (wcsstr(cmdLine, L"--sim-kb=white1")) app.simKbMode = KbSimMode::White1;
        else if (wcsstr(cmdLine, L"--sim-kb=spectrum")) app.simKbMode = KbSimMode::Spectrum;
        else if (wcsstr(cmdLine, L"--sim-kb=none")) app.simKbMode = KbSimMode::Unsupported;
    }
    g_app = &app;

    bool isFirstRun = false;
    bool hasOnboardingKey = false;
    app.cfg = LoadConfig(&isFirstRun, &hasOnboardingKey);
    MigrateLegacyAutorunIfNeeded();
    SoftwareDisablerReport swReport = ProbeLenovoSoftware();
    if (!isFirstRun && !hasOnboardingKey && !swReport.HasAnyActiveConflict()) {
        app.cfg.onboardingCompleted = true;
        SaveConfig(app.cfg);
    }
    app.machine = DetectMachineSummary();
    bool inverted = (app.cfg.invertHardwareState == 1) ||
                    (app.cfg.invertHardwareState == -1 && app.machine.autoInverted);
    app.driver.SetInverted(inverted);

    app.features.DetectCapabilities();
    app.kbLighting.Detect();
    app.snap = app.features.ReadSnapshot(false, false);
    if (app.kbLighting.Kind() == KeyboardKind::WhiteOnly) {
        app.kbLighting.GetBacklightLevel(app.whiteKbLevel);
    } else if (app.kbLighting.Kind() == KeyboardKind::SpectrumBasic) {
        app.kbLighting.GetSpectrumProfile(app.spectrumProfile);
    }

    app.trayIcon = CreateBorderlessTrayIcon(GetSystemMetrics(SM_CXSMICON));
    app.wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    app.lastCapsLockOn = (GetKeyState(VK_CAPITAL) & 0x1) != 0;
    app.lastNumLockOn = (GetKeyState(VK_NUMLOCK) & 0x1) != 0;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
    wc.hIconSm = app.trayIcon;
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);

    // Visible 1x1 layered transparent toolwindow so SetForegroundWindow & WM_POWERBROADCAST work reliably.
    EnableDarkMenus();
    app.hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT,
        kWindowClass, L"TrayLT", WS_POPUP | WS_VISIBLE,
        0, 0, 1, 1, nullptr, nullptr, hInstance, nullptr);
    if (app.hwnd) {
        SetLayeredWindowAttributes(app.hwnd, 0, 0, LWA_ALPHA);
        app.displayNotify = RegisterPowerSettingNotification(app.hwnd, &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);
        app.wtsRegistered = (WTSRegisterSessionNotification(app.hwnd, NOTIFY_FOR_THIS_SESSION) != FALSE);
    }

    if (!app.hwnd) {
        if (app.trayIcon) DestroyIcon(app.trayIcon);
        CoUninitialize();
        CloseHandle(mutex);
        return 1;
    }

    app.osd.Init(hInstance);

    FlyoutCallbacks cb{};
    cb.user = &app;
    cb.onToggle = HandleFlyoutToggle;
    cb.onSelectOption = HandleFlyoutSelectOption;
    cb.onOpenSettingsMenu = HandleOpenSettingsMenu;
    cb.onSelectKbPreset = HandleFlyoutSelectKbPreset;
    cb.onOpenKeyboardSettings = HandleOpenKeyboardSettings;
    cb.onHideKbTile = HandleHideKbTile;
    cb.onUseBasicKb = HandleUseBasicKb;
    app.flyout.Init(hInstance, cb);
    app.flyout.SetHardwareContext(app.machine, EffectiveFlyoutCaps(app), EffectiveKbKind(app), ResolveFlyoutKbMode(app));
    app.flyout.UpdateState(app.snap, app.cfg, false, app.driver.IsConnected(), ActiveFlyoutKbValue(app));

    KeyboardWindowCallbacks kbCb{};
    kbCb.user = &app;
    kbCb.onStateChanged = [](void* user, bool showBacklightOsd) {
        auto& a = *static_cast<AppState*>(user);
        if (a.kbLighting.Kind() == KeyboardKind::WhiteOnly ||
            a.kbLighting.Kind() == KeyboardKind::SpectrumBasic) {
            a.kbLighting.GetBacklightLevel(a.whiteKbLevel);
        }
        a.flyout.UpdateState(a.snap, a.cfg, a.engine.IsOverridden(), a.engine.IsDriverConnected(), a.whiteKbLevel);
        if (showBacklightOsd) {
            ShowBacklightOsd(a);
        }
    };
    kbCb.onShowOsd = [](void* user, bool isWarning, const wchar_t* text) {
        auto& a = *static_cast<AppState*>(user);
        ShowAppOsd(a, isWarning ? OsdIcon::Warning : OsdIcon::Info, text);
    };
    app.kbWindow.Init(hInstance, kbCb);

    if (app.kbLighting.Kind() == KeyboardKind::FourZoneRgb) {
        app.kbLighting.ClaimLightOwner();
        if (app.cfg.activeKbPreset > 0) {
            app.kbLighting.ApplyActivePreset(app.cfg);
        }
    }

    app.about.Init(hInstance);

    OnboardingCallbacks ob{};
    ob.user = &app;
    ob.isDriverConnected = [](void* user) -> bool {
        auto& a = *static_cast<AppState*>(user);
        return a.driver.IsConnected() || a.engine.IsDriverConnected();
    };
    ob.recheckDriver = [](void* user) -> bool {
        auto& a = *static_cast<AppState*>(user);
        const bool wasOpen = a.driver.IsConnected();
        const bool ok = wasOpen || a.driver.Open();
        RefreshHardwareListeners(a, !wasOpen && ok);
        a.engine.SyncStateNow();
        RefreshSnapshotAndFlyout(a);
        UpdateTrayIcon(a, true);
        return ok;
    };
    ob.isWmiConnected = [](void* user) -> bool {
        auto& a = *static_cast<AppState*>(user);
        return a.wmi.IsConnected();
    };
    ob.isStartupEnabled = [](void*) -> bool {
        return IsRunAtStartupEnabled();
    };
    ob.setStartupEnabled = [](void*, bool enable) -> bool {
        return SetRunAtStartup(enable);
    };
    ob.onSmartFnToggled = [](void* user, bool enabled) {
        auto& a = *static_cast<AppState*>(user);
        a.cfg.smartFnEnabled = enabled;
        SaveConfig(a.cfg);
        a.engine.ApplyConfig(a.cfg);
        RefreshSnapshotAndFlyout(a);
        UpdateTrayIcon(a, true);
    };
    ob.onOsdToggled = [](void* user, bool enabled) {
        auto& a = *static_cast<AppState*>(user);
        a.cfg.showNotifications = enabled;
        SaveConfig(a.cfg);
    };
    ob.onOsdPositionChanged = [](void* user, OsdPosition pos) {
        auto& a = *static_cast<AppState*>(user);
        a.cfg.notificationPosition = pos;
        SaveConfig(a.cfg);
    };
    ob.onPreviewOsd = [](void* user) {
        auto& a = *static_cast<AppState*>(user);
        a.osd.Show(OsdIcon::FnLockOn, L"TrayLT Preview",
                   a.cfg.notificationDurationMs, a.cfg.notificationPosition);
    };
    ob.onSoftwareChanged = [](void* user) {
        auto& a = *static_cast<AppState*>(user);
        RefreshHardwareListeners(a);
        RefreshSnapshotAndFlyout(a);
        UpdateTrayIcon(a, true);
    };
    ob.onCompleted = [](void* user, bool openQuickPanel) {
        auto& a = *static_cast<AppState*>(user);
        a.cfg.onboardingCompleted = true;
        SaveConfig(a.cfg);
        if (openQuickPanel) {
            HMONITOR hMon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
            RECT wa = GetSafeMonitorWorkArea(hMon, 1.0f);
            POINT anchor{ wa.right - 24, wa.bottom };
            RefreshSnapshotAndFlyout(a);
            a.flyout.ShowAtTray(anchor, true);
        }
    };
    ob.onOpenAbout = [](void* user, HWND ownerHwnd) {
        auto& a = *static_cast<AppState*>(user);
        a.about.Show(ownerHwnd);
    };
    app.onboarding.Init(hInstance, ob);

    app.engine.Start(app.hwnd, app.cfg);
    app.kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, hInstance, 0);
    app.listeners.Start(app.hwnd, !app.features.Capabilities().useThinkBookIts);
    WatchSlider(app);
    UpdateTrayIcon(app, false);
    ApplySource(app);

    if (forceSetup || !app.cfg.onboardingCompleted) {
        app.onboarding.Show(app.machine, app.cfg, swReport, OnboardingStep::Start);
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (app.kbHook) {
        UnhookWindowsHookEx(app.kbHook);
        app.kbHook = nullptr;
    }
    if (app.displayNotify) {
        UnregisterPowerSettingNotification(app.displayNotify);
        app.displayNotify = nullptr;
    }
    if (app.wtsRegistered && app.hwnd) {
        WTSUnRegisterSessionNotification(app.hwnd);
        app.wtsRegistered = false;
    }
    StopSliderWatch(app);
    app.listeners.Stop();
    app.kbLighting.Shutdown();
    app.engine.Stop();
    app.kbWindow.Shutdown();
    app.about.Shutdown();
    app.onboarding.Shutdown();
    app.flyout.Shutdown();
    app.osd.Shutdown();
    RemoveTrayIcon(app);
    app.wmi.Disconnect();

    if (app.modeIcon) DestroyIcon(app.modeIcon);
    if (app.trayIcon) DestroyIcon(app.trayIcon);
    g_app = nullptr;

    CoUninitialize();
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return static_cast<int>(msg.wParam);
}
