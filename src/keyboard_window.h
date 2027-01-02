#pragma once

#include "config.h"
#include "features.h"
#include "keyboard_lighting.h"
#include "lucide_icons.h"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <cstdint>

struct KeyboardWindowCallbacks {
    void* user = nullptr;
    void (*onStateChanged)(void* user, bool showBacklightOsd) = nullptr;
    void (*onShowOsd)(void* user, bool isWarning, const wchar_t* text) = nullptr;
};

class KeyboardWindow {
public:
    KeyboardWindow() = default;
    ~KeyboardWindow();

    KeyboardWindow(const KeyboardWindow&) = delete;
    KeyboardWindow& operator=(const KeyboardWindow&) = delete;

    bool Init(HINSTANCE hInst, const KeyboardWindowCallbacks& cb);
    void Shutdown();

    void Show(AppConfig& cfg, KeyboardLighting& lighting, const FeatureCapabilities& caps, HWND ownerHwnd = nullptr);
    void Hide();
    bool IsVisible() const;
    void RefreshFromExternal();
    void OpenColorPicker(int zoneIdx);

private:
    enum HitId : int {
        HitNone = -1,
        HitExperimentalToggle = 100,
        HitPresetSegBase      = 110, // 110..114 (Off, Preset 1..4)
        HitBrightnessDrop     = 120,
        HitEffectDrop         = 121,
        HitSpeedDrop          = 122,
        HitDirectionDrop      = 123,
        HitTargetFpsDrop      = 124,
        HitPauseBatteryToggle = 125,
        HitZoneBase           = 130, // 130..133
        HitSaveProfile        = 140,
        HitLoadProfile        = 141,
        HitWhiteBrightDrop    = 150,
        HitPortsLightToggle   = 200,
        HitLogoLightToggle    = 201,
        HitPowerLedToggle     = 202,
    };

    enum DropTag : int {
        TagNone = 0,
        TagBrightness = 1,
        TagEffect     = 2,
        TagSpeed      = 3,
        TagDirection  = 4,
        TagTargetFps  = 5,
        TagWhiteLevel = 6,
    };

    enum class ColorDrag : uint8_t {
        None = 0,
        SvField,
        HueBar,
    };

    enum class ColorInputMode : uint8_t {
        Rgb = 0,
        Hex = 1,
    };

    struct HitRect {
        int id = HitNone;
        D2D1_RECT_F rect{};
        bool enabled = true;
    };

    struct DropItem {
        const wchar_t* label = L"";
        int value = 0;
        bool selected = false;
        bool isHeader = false;
    };

    struct DropdownState {
        bool open = false;
        DropTag tag = TagNone;
        D2D1_RECT_F boxRect{};
        int itemCount = 0;
        int hoverIndex = -1;
        DropItem items[16] = {};
    };

    struct ColorPickerState {
        bool open = false;
        int zoneIdx = 0;
        float h = 210.0f;
        float s = 0.8f;
        float v = 1.0f;
        uint32_t rgb = 0x38BDF8u;

        ColorDrag drag = ColorDrag::None;
        ColorInputMode mode = ColorInputMode::Rgb;
        bool modeDropOpen = false;
        int modeDropHover = -1;
        int activeField = -1; // -1 none, 0..2 = R/G/B, 3 = HEX

        D2D1_RECT_F popupRect{};
        D2D1_RECT_F closeRect{};
        D2D1_RECT_F svRect{};
        D2D1_RECT_F hueRect{};
        D2D1_RECT_F modeBtnRect{};
        D2D1_RECT_F modeDropRect{};
        D2D1_RECT_F rgbRects[3] = {};
        D2D1_RECT_F hexRect{};
        D2D1_RECT_F addColorRect{};
        D2D1_RECT_F swatchRects[9] = {};

        bool hoverClose = false;
        bool hoverMode = false;
        bool hoverAdd = false;
        int hoverSwatch = -1;
        ULONGLONG lastLiveApplyTick = 0;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK EditSubProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureD2D();
    void ReleaseD2D();
    void UpdateWindowSizeAndCenter(HWND ownerHwnd, bool recenter);
    float ComputeContentHeightDip() const;
    void ClampScroll();

    void RefreshHardwareState();
    KeyboardPresetData& ActivePresetRef();
    const KeyboardPresetData& ActivePresetRef() const;
    void SaveAndApplyActive(bool showBacklightOsd = false);

    void Render();
    void RenderColorPicker(
        ID2D1SolidColorBrush* bFg,
        ID2D1SolidColorBrush* bSubText,
        ID2D1SolidColorBrush* bMuted,
        ID2D1SolidColorBrush* bRow,
        ID2D1SolidColorBrush* bHover,
        ID2D1SolidColorBrush* bBorder,
        ID2D1SolidColorBrush* bBorderHov);

    void DrawDropdownButton(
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
        ID2D1SolidColorBrush* bMuted);
    void DrawToggleSwitch(
        const D2D1_RECT_F& r,
        bool on,
        bool enabled,
        ID2D1SolidColorBrush* bTrackOff,
        ID2D1SolidColorBrush* bTrackOn,
        ID2D1SolidColorBrush* bBorder,
        ID2D1SolidColorBrush* bKnobOff,
        ID2D1SolidColorBrush* bKnobOn);

    void AddHit(int id, const D2D1_RECT_F& r, bool enabled);
    int HitTestDip(float xDip, float yDip) const;
    int HitTestDropDip(float xDip, float yDip) const;
    int HitTestModeDropDip(float xDip, float yDip) const;
    void OpenDropdown(DropTag tag, const D2D1_RECT_F& anchorContentRect, const DropItem* items, int count);
    void LayoutColorPicker(const D2D1_RECT_F& anchorContentRect);
    void CloseColorPicker(bool commitFinal);
    void UpdateColorFromPoint(float xDip, float yDip, bool applyNow);
    void ApplyPickerColorToZone(bool saveToIni);
    void EnsureColorEditControls();
    void UpdateColorEditFont();
    void SyncColorEditLayout();
    void SyncColorEditTexts(int skipField = -1);
    void HideColorEditControls();
    void OnColorEditChange(int fieldIdx);
    void CommitColorEditField(int fieldIdx, bool saveToIni);
    void AddCurrentColorToSaved();

    void OnClickHit(int id);
    void OnSelectDropdown(DropTag tag, int value);
    void HandleSaveProfile();
    void HandleLoadProfile();

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND editHwnds_[4] = {};
    WNDPROC editOrigProcs_[4] = {};
    HFONT editFont_ = nullptr;
    HBRUSH editBgBrush_ = nullptr;
    UINT editFontDpi_ = 0;
    bool suppressEditChange_ = false;
    KeyboardWindowCallbacks cb_{};

    AppConfig* cfg_ = nullptr;
    KeyboardLighting* lighting_ = nullptr;
    FeatureCapabilities caps_{};

    ID2D1Factory* d2dFactory_ = nullptr;
    ID2D1HwndRenderTarget* rt_ = nullptr;
    IDWriteFactory* dwFactory_ = nullptr;
    IDWriteTextFormat* cardTitleFmt_ = nullptr;
    IDWriteTextFormat* labelFmt_ = nullptr;
    IDWriteTextFormat* labelCenterFmt_ = nullptr;
    IDWriteTextFormat* labelRightFmt_ = nullptr;
    IDWriteTextFormat* segFmt_ = nullptr;
    IDWriteTextFormat* btnFmt_ = nullptr;
    IDWriteTextFormat* headerFmt_ = nullptr;
    LucideIconRenderer icons_;

    HitRect hits_[32] = {};
    int hitCount_ = 0;
    int hoverId_ = HitNone;
    bool trackingMouse_ = false;

    D2D1_RECT_F brightDropRect_{};
    D2D1_RECT_F effectDropRect_{};
    D2D1_RECT_F speedDropRect_{};
    D2D1_RECT_F dirDropRect_{};
    D2D1_RECT_F fpsDropRect_{};
    D2D1_RECT_F whiteDropRect_{};
    D2D1_RECT_F zoneRects_[4] = {};
    DropdownState dropdown_{};
    ColorPickerState picker_{};

    float contentHeightDip_ = 360.0f;
    float viewportHeightDip_ = 360.0f;
    float scrollYDip_ = 0.0f;

    int whiteLevel_ = 0;
    bool portsLightOn_ = false;
    bool logoLightOn_ = false;
    bool powerLedOn_ = false;
    StreamerStatus lastStream_{};
};
