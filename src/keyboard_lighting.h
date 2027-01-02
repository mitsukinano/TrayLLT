#pragma once

#include "config.h"
#include "features.h"
#include "keyboard_rgb_hid.h"
#include "rgb_effect_streamer.h"

#include <windows.h>

enum class KeyboardKind : int {
    None = 0,
    FourZoneRgb,
    SpectrumBasic,
    WhiteOnly,
};

class KeyboardLighting {
public:
    KeyboardLighting(FeatureManager& features, KeyboardRgbHid& hid, RgbEffectStreamer& streamer);

    void Detect();
    bool ClaimLightOwner();
    void ReleaseLightOwner();
    KeyboardKind Kind() const { return kind_; }
    bool SupportsColors() const { return kind_ == KeyboardKind::FourZoneRgb; }
    bool HasAnyControl() const { return kind_ != KeyboardKind::None || features_.Capabilities().HasAnyChassisLed(); }
    const RgbEffectStreamer& Streamer() const { return streamer_; }

    bool ApplyActivePreset(const AppConfig& cfg);
    bool SetPresetAndApply(AppConfig& cfg, int preset);

    bool GetBacklightLevel(int& level);
    bool SetBacklightLevel(int level, AppConfig* cfg = nullptr);
    bool GetSpectrumProfile(int& profile);
    bool SetSpectrumProfile(int profile);

    bool GetPortsLight(bool& on);
    bool SetPortsLight(bool on);
    bool GetLogoLight(bool& on);
    bool SetLogoLight(bool on);
    bool GetPowerLed(bool& on);
    bool SetPowerLed(bool on);

    void OnSuspend();
    void OnResume(const AppConfig& cfg);
    void OnPowerSourceChanged(bool acOnline);
    void OnDisplayState(bool on);
    void OnSessionLock(bool locked);
    void Shutdown();

    static const wchar_t* EffectShortLabel(KbEffect e);
    static const wchar_t* EffectMenuLabel(KbEffect e);
    static bool EffectSupportsSpeed(KbEffect e);
    static bool EffectSupportsDirection(KbEffect e);
    static bool EffectUsesZoneColors(KbEffect e);

private:
    bool ApplyStock(const KeyboardPresetData& p, int brightnessHw);
    bool EnsureLightOwner();
    static void RestoreOwnerThunk(void* user);

    FeatureManager& features_;
    KeyboardRgbHid& hid_;
    RgbEffectStreamer& streamer_;
    KeyboardKind kind_ = KeyboardKind::None;
    int ownerSupported_ = -1;
    bool ownerClaimed_ = false;
    int lastRgbLevel_ = 2;
    int lastPresetIdx_ = 0;
    bool lastExperimental_ = false;
};
