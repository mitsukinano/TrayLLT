#pragma once

#include <windows.h>
#include <cstdint>

enum : uint8_t {
    TRIGGER_CTRL  = 1u << 0,
    TRIGGER_ALT   = 1u << 1,
    TRIGGER_SHIFT = 1u << 2,
};

enum class OsdPosition : int {
    BottomRight  = 0,
    BottomCenter = 1,
    TopRight     = 2,
    TopCenter    = 3,
};

enum class TrayIconStyle : int {
    Monochrome  = 0,
    Accent      = 1,
    LetterBadge = 2,
};

enum class KbEffect : int {
    Static = 0,
    Breath,
    Smooth,
    Wave,
    Lightning,
    Ambient,
    SmoothWave,
    Swipe,
    Disco,
    Christmas,
    Fade,
    Ripple,
    Temperature,
};

inline bool KbEffectIsExperimental(KbEffect e) {
    return static_cast<int>(e) >= static_cast<int>(KbEffect::Lightning);
}

struct KeyboardPresetData {
    int brightness = 1; // 0 = Low, 1 = High
    KbEffect effect = KbEffect::Static;
    int speed = 1;      // 1..4
    int direction = 0;  // 0 Left->Right, 1 Right->Left
    uint32_t zones[4] = { 0x38BDF8, 0x818CF8, 0xC084FC, 0xF472B6 };
    int targetFps = 30; // 15, 30, 60
    bool pauseOnBattery = false;
};

struct AppConfig {
    // [SmartFnLock]
    bool smartFnEnabled = true;
    bool triggerCtrl = true;
    bool triggerAlt = true;
    bool triggerShift = true;
    int holdThresholdMs = 0;      // 0, 30, 80, 180
    int invertHardwareState = -1; // -1 = auto, 0 = normal (LOQ/Legacy), 1 = inverted

    // [General]
    bool showNotifications = true;
    bool capsNumLockNotifications = true;
    int notificationDurationMs = 1500;
    OsdPosition notificationPosition = OsdPosition::BottomCenter;
    bool allowAllPowerModesOnBattery = false;
    bool syncWindowsPowerMode = true;
    TrayIconStyle trayIconStyle = TrayIconStyle::Monochrome;
    int batteryDefault = -1;
    int acDefault = -1;
    bool onboardingCompleted = false;

    // [Keyboard] & [KeyboardPreset1..4]
    int activeKbPreset = 0; // 0 = Off, 1..4 = Preset 1..4
    bool experimentalKbEffects = false;
    bool hideKbTile = false;
    bool forceEnableKb = false;
    bool spectrumBasicMode = false;
    uint32_t savedKbColors[9] = {
        0x71717Au, 0x6366F1u, 0x22C55Eu, 0xF97316u, 0xEC4899u,
        0xEAB308u, 0x14B8A6u, 0x38BDF8u, 0x8B5CF6u
    };
    int savedKbColorCount = 9;
    KeyboardPresetData kbPresets[4] = {};

    uint8_t TriggerMask() const {
        uint8_t mask = 0;
        if (triggerCtrl)  mask |= TRIGGER_CTRL;
        if (triggerAlt)   mask |= TRIGGER_ALT;
        if (triggerShift) mask |= TRIGGER_SHIFT;
        return mask;
    }
};

void GetExePath(wchar_t* outPath, DWORD cap);
void GetExeDirectory(wchar_t* outDir, DWORD cap);
void GetIniPath(wchar_t* outPath, DWORD cap);
void GetLegacyIniPath(wchar_t* outPath, DWORD cap);

AppConfig LoadConfig(bool* outIsFirstRun = nullptr, bool* outHasOnboardingKey = nullptr);
void SaveConfig(const AppConfig& cfg);

bool LoadKeyboardPresetFile(const wchar_t* path, KeyboardPresetData& out);
bool SaveKeyboardPresetFile(const wchar_t* path, const KeyboardPresetData& in);

void MigrateLegacyAutorunIfNeeded();
bool IsRunAtStartupEnabled();
bool SetRunAtStartup(bool enable);

RECT GetSafeMonitorWorkArea(HMONITOR hMon, float scale, const POINT* anchorPt = nullptr);
