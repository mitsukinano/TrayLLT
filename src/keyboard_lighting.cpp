#include "keyboard_lighting.h"

#include <algorithm>
#include <cstring>

namespace {

constexpr uint32_t kCapPowerLed = 0x06040000u;

bool QueryAcOnlineNow() {
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) return true;
    return sps.ACLineStatus != 0;
}

bool WmiGetLightingState(WmiClient& wmi, int32_t lightingId, int32_t& outStateType, int32_t& outLevel) {
    WmiParam p = WmiParam::FromInt(L"Lighting_ID", lightingId);
    int32_t st = 0;
    int32_t lv = 0;
    bool okSt = wmi.CallInt(L"LENOVO_LIGHTING_METHOD", L"Get_Lighting_Current_Status",
                            &p, 1, L"Current_State_Type", st);
    bool okLv = wmi.CallInt(L"LENOVO_LIGHTING_METHOD", L"Get_Lighting_Current_Status",
                            &p, 1, L"Current_Brightness_Level", lv);
    if (!okSt && !okLv) return false;
    outStateType = st;
    outLevel = lv;
    return true;
}

bool WmiSetLightingState(WmiClient& wmi, int32_t lightingId, int32_t stateType, int32_t level) {
    WmiParam params[3] = {
        WmiParam::FromInt(L"Lighting_ID", lightingId),
        WmiParam::FromInt(L"Current_State_Type", stateType),
        WmiParam::FromInt(L"Current_Brightness_Level", level),
    };
    return wmi.CallVoid(L"LENOVO_LIGHTING_METHOD", L"Set_Lighting_Current_Status", params, 3);
}

} // namespace

KeyboardLighting::KeyboardLighting(FeatureManager& features, KeyboardRgbHid& hid, RgbEffectStreamer& streamer)
    : features_(features), hid_(hid), streamer_(streamer) {
    streamer_.SetRestoreCallback(&KeyboardLighting::RestoreOwnerThunk, this);
}

void KeyboardLighting::RestoreOwnerThunk(void* user) {
    if (!user) return;
    auto* self = static_cast<KeyboardLighting*>(user);
    self->ownerClaimed_ = false;
    self->EnsureLightOwner();
}

void KeyboardLighting::Detect() {
    ownerClaimed_ = false;

    if (hid_.Is4ZoneAvailable()) {
        kind_ = KeyboardKind::FourZoneRgb;
        if (ownerSupported_ < 0) {
            ownerSupported_ = features_.Wmi().Exists(L"SELECT * FROM LENOVO_GAMEZONE_DATA") ? 1 : 0;
        }
        return;
    }

    if (hid_.OpenSpectrum()) {
        kind_ = KeyboardKind::SpectrumBasic;
        return;
    }

    if (features_.Capabilities().whiteBacklight) {
        kind_ = KeyboardKind::WhiteOnly;
        return;
    }

    kind_ = KeyboardKind::None;
}

bool KeyboardLighting::ClaimLightOwner() {
    return EnsureLightOwner();
}

void KeyboardLighting::ReleaseLightOwner() {
    if (kind_ == KeyboardKind::FourZoneRgb && ownerClaimed_ && ownerSupported_ == 1) {
        WmiParam p = WmiParam::FromUint(L"Data", 0u);
        features_.Wmi().CallVoid(L"LENOVO_GAMEZONE_DATA", L"SetLightControlOwner", &p, 1);
    }
    ownerClaimed_ = false;
}

bool KeyboardLighting::EnsureLightOwner() {
    if (kind_ != KeyboardKind::FourZoneRgb) return true;
    if (ownerSupported_ == 0) return true;
    if (ownerClaimed_) return true;

    if (ownerSupported_ < 0) {
        ownerSupported_ = features_.Wmi().Exists(L"SELECT * FROM LENOVO_GAMEZONE_DATA") ? 1 : 0;
        if (ownerSupported_ == 0) return true;
    }

    WmiParam p = WmiParam::FromUint(L"Data", 1u);
    if (features_.Wmi().CallVoid(L"LENOVO_GAMEZONE_DATA", L"SetLightControlOwner", &p, 1)) {
        ownerClaimed_ = true;
        return true;
    }

    ownerSupported_ = 0;
    return false;
}

bool KeyboardLighting::ApplyStock(const KeyboardPresetData& p, int brightnessHw) {
    RgbHwEffect hwEff = RgbHwEffect::Static;
    int speed = std::clamp(p.speed, 1, 4);
    switch (p.effect) {
        case KbEffect::Static: hwEff = RgbHwEffect::Static; speed = 0; break;
        case KbEffect::Breath: hwEff = RgbHwEffect::Breath; break;
        case KbEffect::Smooth: hwEff = RgbHwEffect::Smooth; break;
        case KbEffect::Wave:
            hwEff = (p.direction == 0) ? RgbHwEffect::WaveLtr : RgbHwEffect::WaveRtl;
            break;
        default:
            hwEff = RgbHwEffect::Static;
            speed = 0;
            break;
    }
    hid_.ResetDedupe();
    return hid_.SendHardware(hwEff, speed, brightnessHw, p.zones);
}

bool KeyboardLighting::ApplyActivePreset(const AppConfig& cfg) {
    streamer_.Stop();
    lastExperimental_ = cfg.experimentalKbEffects;

    if (kind_ == KeyboardKind::None) return false;

    if (kind_ == KeyboardKind::FourZoneRgb) {
        EnsureLightOwner();

        if (cfg.activeKbPreset <= 0) {
            lastRgbLevel_ = 0;
            const uint32_t zeros[4] = { 0, 0, 0, 0 };
            hid_.ResetDedupe();
            return hid_.SendHardware(RgbHwEffect::Off, 0, 0, zeros);
        }

        int idx = std::clamp(cfg.activeKbPreset - 1, 0, 3);
        lastPresetIdx_ = idx;
        const KeyboardPresetData& p = cfg.kbPresets[idx];
        int brightnessHw = (p.brightness <= 0) ? 1 : 2;
        lastRgbLevel_ = brightnessHw;

        if (KbEffectIsExperimental(p.effect)) {
            if (cfg.experimentalKbEffects) {
                return streamer_.Start(p, brightnessHw, QueryAcOnlineNow());
            }
            hid_.ResetDedupe();
            return hid_.SendHardware(RgbHwEffect::Static, 0, brightnessHw, p.zones);
        }

        return ApplyStock(p, brightnessHw);
    }

    if (kind_ == KeyboardKind::SpectrumBasic) {
        if (cfg.activeKbPreset <= 0) {
            return hid_.SpectrumSetBrightness(0);
        }
        int idx = std::clamp(cfg.activeKbPreset - 1, 0, 3);
        lastPresetIdx_ = idx;
        const KeyboardPresetData& p = cfg.kbPresets[idx];
        hid_.SpectrumSetProfile(idx + 1);
        return hid_.SpectrumSetBrightness(p.brightness <= 0 ? 4 : 9);
    }

    if (kind_ == KeyboardKind::WhiteOnly) {
        if (cfg.activeKbPreset <= 0) {
            return SetBacklightLevel(0, nullptr);
        }
        int idx = std::clamp(cfg.activeKbPreset - 1, 0, 3);
        lastPresetIdx_ = idx;
        int lv = (cfg.kbPresets[idx].brightness <= 0) ? 1 : 2;
        return SetBacklightLevel(lv, nullptr);
    }

    return false;
}

bool KeyboardLighting::SetPresetAndApply(AppConfig& cfg, int preset) {
    cfg.activeKbPreset = std::clamp(preset, 0, 4);
    return ApplyActivePreset(cfg);
}

bool KeyboardLighting::GetBacklightLevel(int& level) {
    if (kind_ == KeyboardKind::FourZoneRgb) {
        level = std::clamp(lastRgbLevel_, 0, 2);
        return true;
    }

    if (kind_ == KeyboardKind::SpectrumBasic) {
        int raw = 0;
        if (!hid_.SpectrumGetBrightness(raw)) return false;
        if (raw <= 0) level = 0;
        else if (raw <= 5) level = 1;
        else level = 2;
        return true;
    }

    if (kind_ == KeyboardKind::WhiteOnly) {
        int lv = 0;
        if (features_.Driver().GetWhiteBacklightLevel(lv)) {
            level = std::clamp(lv, 0, 2);
            return true;
        }
        int32_t st = 0;
        int32_t wmiLv = 0;
        if (WmiGetLightingState(features_.Wmi(), 0, st, wmiLv)) {
            level = std::clamp(static_cast<int>(wmiLv) - 1, 0, 2);
            return true;
        }
        return false;
    }

    return false;
}

bool KeyboardLighting::GetSpectrumProfile(int& profile) {
    if (kind_ != KeyboardKind::SpectrumBasic) return false;
    return hid_.SpectrumGetProfile(profile);
}

bool KeyboardLighting::SetSpectrumProfile(int profile) {
    if (kind_ != KeyboardKind::SpectrumBasic) return false;
    return hid_.SpectrumSetProfile(std::clamp(profile, 1, 6));
}

bool KeyboardLighting::SetBacklightLevel(int level, AppConfig* cfg) {
    level = std::clamp(level, 0, 2);

    if (kind_ == KeyboardKind::FourZoneRgb) {
        EnsureLightOwner();
        lastRgbLevel_ = level;

        if (level == 0) {
            streamer_.Stop();
            const uint32_t zeros[4] = { 0, 0, 0, 0 };
            hid_.ResetDedupe();
            return hid_.SendHardware(RgbHwEffect::Off, 0, 0, zeros);
        }

        if (!cfg) return false;
        int idx = std::clamp(lastPresetIdx_, 0, 3);
        KeyboardPresetData& p = cfg->kbPresets[idx];
        p.brightness = (level == 1) ? 0 : 1;

        if (KbEffectIsExperimental(p.effect) && lastExperimental_) {
            return streamer_.Start(p, level, QueryAcOnlineNow());
        }
        streamer_.Stop();
        return ApplyStock(p, level);
    }

    if (kind_ == KeyboardKind::SpectrumBasic) {
        int raw = (level == 0) ? 0 : (level == 1 ? 4 : 9);
        return hid_.SpectrumSetBrightness(raw);
    }

    if (kind_ == KeyboardKind::WhiteOnly) {
        int maxLv = features_.Capabilities().whiteBacklightMaxLevel;
        int target = (maxLv > 0 && level > maxLv) ? maxLv : level;
        if (features_.Driver().SetWhiteBacklightLevel(target)) {
            return true;
        }
        return WmiSetLightingState(features_.Wmi(), 0, 0, target + 1);
    }

    return false;
}

bool KeyboardLighting::GetPortsLight(bool& on) {
    if (!features_.Capabilities().portsLight) return false;
    int32_t st = 0;
    int32_t lv = 0;
    if (!WmiGetLightingState(features_.Wmi(), 5, st, lv)) return false;
    on = (st != 0);
    return true;
}

bool KeyboardLighting::SetPortsLight(bool on) {
    if (!features_.Capabilities().portsLight) return false;
    return WmiSetLightingState(features_.Wmi(), 5, on ? 1 : 0, 0);
}

bool KeyboardLighting::GetLogoLight(bool& on) {
    if (kind_ == KeyboardKind::SpectrumBasic && hid_.SpectrumGetLogo(on)) {
        return true;
    }
    if (!features_.Capabilities().logoLight) return false;
    int32_t st = 0;
    int32_t lv = 0;
    if (!WmiGetLightingState(features_.Wmi(), 3, st, lv)) return false;
    on = (st != 0);
    return true;
}

bool KeyboardLighting::SetLogoLight(bool on) {
    if (kind_ == KeyboardKind::SpectrumBasic && hid_.SpectrumSetLogo(on)) {
        return true;
    }
    if (!features_.Capabilities().logoLight) return false;
    return WmiSetLightingState(features_.Wmi(), 3, on ? 1 : 0, 0);
}

bool KeyboardLighting::GetPowerLed(bool& on) {
    if (!features_.Capabilities().powerLed) return false;
    int32_t st = 0;
    int32_t lv = 0;
    if (WmiGetLightingState(features_.Wmi(), 6, st, lv)) {
        on = (st != 0);
        return true;
    }
    WmiParam p = WmiParam::FromUint(L"IDs", kCapPowerLed);
    int32_t val = 0;
    if (features_.Wmi().CallInt(L"LENOVO_OTHER_METHOD", L"GetFeatureValue", &p, 1, L"Value", val)) {
        on = (val != 0);
        return true;
    }
    return false;
}

bool KeyboardLighting::SetPowerLed(bool on) {
    if (!features_.Capabilities().powerLed) return false;
    if (WmiSetLightingState(features_.Wmi(), 6, on ? 1 : 0, 0)) {
        return true;
    }
    WmiParam params[2] = {
        WmiParam::FromUint(L"IDs", kCapPowerLed),
        WmiParam::FromInt(L"value", on ? 1 : 0),
    };
    return features_.Wmi().CallVoid(L"LENOVO_OTHER_METHOD", L"SetFeatureValue", params, 2);
}

void KeyboardLighting::OnSuspend() {
    streamer_.SetPauseReason(StreamPauseReason::Sleep, true);
    hid_.Close();
    ownerClaimed_ = false;
}

void KeyboardLighting::OnResume(const AppConfig& cfg) {
    ownerClaimed_ = false;
    streamer_.SetPauseReason(StreamPauseReason::Sleep, false);
    if (!streamer_.IsRunning()) {
        ApplyActivePreset(cfg);
    } else {
        EnsureLightOwner();
        hid_.Open(true);
        hid_.ResetDedupe();
    }
}

void KeyboardLighting::OnPowerSourceChanged(bool acOnline) {
    streamer_.SetAcOnline(acOnline);
}

void KeyboardLighting::OnDisplayState(bool on) {
    streamer_.SetPauseReason(StreamPauseReason::DisplayOff, !on);
}

void KeyboardLighting::OnSessionLock(bool locked) {
    streamer_.SetPauseReason(StreamPauseReason::SessionLock, locked);
}

void KeyboardLighting::Shutdown() {
    streamer_.Stop();
    ReleaseLightOwner();
    hid_.Close();
}

const wchar_t* KeyboardLighting::EffectShortLabel(KbEffect e) {
    switch (e) {
        case KbEffect::Static:      return L"Static";
        case KbEffect::Breath:      return L"Breath";
        case KbEffect::Smooth:      return L"Smooth";
        case KbEffect::Wave:        return L"Wave";
        case KbEffect::Lightning:   return L"Lightning";
        case KbEffect::Ambient:     return L"Ambient";
        case KbEffect::SmoothWave:  return L"Smooth Wave";
        case KbEffect::Swipe:       return L"Swipe";
        case KbEffect::Disco:       return L"Disco";
        case KbEffect::Christmas:   return L"Christmas";
        case KbEffect::Fade:        return L"Fade";
        case KbEffect::Ripple:      return L"Ripple";
        case KbEffect::Temperature: return L"Temperature";
    }
    return L"Static";
}

const wchar_t* KeyboardLighting::EffectMenuLabel(KbEffect e) {
    switch (e) {
        case KbEffect::Static:      return L"Static";
        case KbEffect::Breath:      return L"Breath";
        case KbEffect::Smooth:      return L"Smooth";
        case KbEffect::Wave:        return L"Wave";
        case KbEffect::Lightning:   return L"Lightning (Experimental)";
        case KbEffect::Ambient:     return L"Ambient (Experimental)";
        case KbEffect::SmoothWave:  return L"Smooth Wave (Experimental)";
        case KbEffect::Swipe:       return L"Swipe (Experimental)";
        case KbEffect::Disco:       return L"Disco (Experimental)";
        case KbEffect::Christmas:   return L"Christmas (Experimental)";
        case KbEffect::Fade:        return L"Fade (Experimental)";
        case KbEffect::Ripple:      return L"Ripple (Experimental)";
        case KbEffect::Temperature: return L"Temperature (Experimental)";
    }
    return L"Static";
}

bool KeyboardLighting::EffectSupportsSpeed(KbEffect e) {
    return e != KbEffect::Static && e != KbEffect::Ambient && e != KbEffect::Temperature;
}

bool KeyboardLighting::EffectSupportsDirection(KbEffect e) {
    return e == KbEffect::Wave || e == KbEffect::SmoothWave || e == KbEffect::Swipe;
}

bool KeyboardLighting::EffectUsesZoneColors(KbEffect e) {
    return e != KbEffect::Smooth && e != KbEffect::Ambient &&
           e != KbEffect::Disco && e != KbEffect::Christmas &&
           e != KbEffect::Temperature;
}
