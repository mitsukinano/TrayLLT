#pragma once

#include "config.h"
#include "features.h"
#include "keyboard_lighting.h"
#include "lucide_icons.h"
#include "smart_fn_lock.h"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <cstdint>

enum class FlyoutRowId : int {
    Microphone = 0,
    TouchpadLock,
    FnLock,
    WinKeyLock,
    PowerMode,
    BatteryMode,
    NightCharge,
    AlwaysOnUsb,
    InstantBoot,
    FlipToStart,
    GpuWorkingMode,
    SmartFnLock,
};

enum class FlyoutKbMode : int {
    Hidden = 0,
    FullRgb,
    SimpleBacklight,
    SpectrumPrompt,
    SpectrumBasic,
    Unsupported,
};

struct FlyoutCallbacks {
    void* user = nullptr;
    void (*onToggle)(void* user, FlyoutRowId id) = nullptr;
    void (*onSelectOption)(void* user, FlyoutRowId id, int optionIndex) = nullptr;
    void (*onOpenSettingsMenu)(void* user, POINT screenPt) = nullptr;
    void (*onSelectKbPreset)(void* user, int preset) = nullptr;
    void (*onOpenKeyboardSettings)(void* user) = nullptr;
    void (*onHideKbTile)(void* user) = nullptr;
    void (*onUseBasicKb)(void* user) = nullptr;
};

class FlyoutWindow {
public:
    FlyoutWindow() = default;
    ~FlyoutWindow();

    FlyoutWindow(const FlyoutWindow&) = delete;
    FlyoutWindow& operator=(const FlyoutWindow&) = delete;

    bool Init(HINSTANCE hInst, const FlyoutCallbacks& cb);
    void Shutdown();

    void SetHardwareContext(const MachineSummary& machine, const FeatureCapabilities& caps,
                            KeyboardKind kbKind = KeyboardKind::None,
                            FlyoutKbMode kbMode = FlyoutKbMode::Hidden);
    void UpdateState(const FeatureSnapshot& snap, const AppConfig& cfg, bool smartFnOverridden, bool driverOk, int whiteKbLevel = 0);

    void ShowAtTray(POINT anchorScreenPt, bool bypassDebounce = false);
    void Hide();
    bool IsVisible() const;

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    struct BentoTile {
        FlyoutRowId id{};
        const wchar_t* shortLabel = L"";
        bool isSelector = false;
        bool isQuickRow = false;
        D2D1_RECT_F rect{};
    };

    struct DropdownMenuLayout {
        bool open = false;
        int tileIndex = -1;
        D2D1_RECT_F boxRect{};
        int itemCount = 0;
        int hoverItem = -1;
        int selectedItem = -1;
        const wchar_t* labels[6] = {};
        int optionValues[6] = {};
    };

    void RebuildLayout();
    void PositionNearTray(POINT anchorScreenPt);

    bool EnsureD2D();
    void ReleaseD2D();
    void Render();

    D2D1_RECT_F SettingsBtnRectDip() const;
    int HitTestTileDip(float xDip, float yDip) const;
    int HitTestDropdownItemDip(float xDip, float yDip) const;
    int HitTestKbSegDip(float xDip, float yDip) const;
    bool HitTestKbGearDip(float xDip, float yDip) const;
    bool HitTestKbHideDip(float xDip, float yDip) const;
    bool HitTestKbUseBasicDip(float xDip, float yDip) const;
    void EnsureUnsupportedBlurBitmap();
    void PopulateDropdownForTile(int tileIndex);

    void TileDisplayInfo(const BentoTile& t, LucideIcon& outIcon, bool& outActive, const wchar_t*& outValue) const;

    void OnMouseMovePx(int xPx, int yPx);
    void OnLButtonUpPx(int xPx, int yPx);

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    FlyoutCallbacks cb_{};

    ID2D1Factory* d2dFactory_ = nullptr;
    ID2D1HwndRenderTarget* rt_ = nullptr;
    IDWriteFactory* dwFactory_ = nullptr;
    IDWriteTextFormat* titleFmt_ = nullptr;
    IDWriteTextFormat* subFmt_ = nullptr;
    IDWriteTextFormat* labelFmt_ = nullptr;
    IDWriteTextFormat* valueFmt_ = nullptr;
    IDWriteTextFormat* quickFmt_ = nullptr;
    IDWriteTextFormat* metaFmt_ = nullptr;
    IDWriteTextFormat* smallCenterFmt_ = nullptr;
    ID2D1Bitmap* unsupportedBlurBmp_ = nullptr;
    LucideIconRenderer icons_;

    MachineSummary machine_{};
    FeatureCapabilities caps_{};
    KeyboardKind kbKind_ = KeyboardKind::None;
    FlyoutKbMode kbMode_ = FlyoutKbMode::Hidden;
    FeatureSnapshot snap_{};
    AppConfig cfg_{};
    bool smartFnOverridden_ = false;
    bool driverOk_ = false;
    int whiteKbLevel_ = 0;

    BentoTile tiles_[14] = {};
    int tileCount_ = 0;
    bool hasKbTile_ = false;
    D2D1_RECT_F kbTileRect_{};
    D2D1_RECT_F kbSegContainerRect_{};
    D2D1_RECT_F kbSegRects_[6] = {};
    int kbSegCount_ = 0;
    D2D1_RECT_F kbGearRect_{};
    D2D1_RECT_F kbHideRect_{};
    D2D1_RECT_F kbUseBasicRect_{};
    float contentHeightDip_ = 120.0f;

    int hoverTile_ = -1;
    bool hoverSettings_ = false;
    int kbHoverSeg_ = -1;
    bool kbHoverGear_ = false;
    bool kbHoverHide_ = false;
    bool kbHoverUseBasic_ = false;
    POINT lastAnchorPt_{};
    bool hasLastAnchor_ = false;
    bool trackingMouse_ = false;
    ULONGLONG lastDeactivateTick_ = 0;
    DropdownMenuLayout dropdown_{};
};
