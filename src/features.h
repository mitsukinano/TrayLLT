#pragma once

#include "config.h"
#include "energy_driver.h"
#include "wmi_client.h"

#include <windows.h>
#include <atomic>
#include <cstdint>

inline constexpr wchar_t kItsSlider[] =
    L"SYSTEM\\CurrentControlSet\\Services\\LenovoProcessManagement\\Performance\\PowerSlider";

inline constexpr wchar_t kLegacySlider[] =
    L"SYSTEM\\CurrentControlSet\\Services\\LITSSVC\\LNBITS\\IC\\MMC";

enum class PowerModeState : int {
    Quiet       = 0,
    Balance     = 1,
    Performance = 2,
    Extreme     = 223,
    Custom      = 254,
};

enum class InstantBootState : int {
    Off                    = 0,
    AcAdapter              = 1,
    UsbPowerDelivery       = 2,
    AcAndUsbPowerDelivery  = 3,
};

enum class GpuWorkingModeState : int {
    Hybrid         = 0,
    HybridIGPUOnly = 1,
    HybridAuto     = 2,
    Discrete       = 3,
    UMA            = 4,
};

enum class TouchpadBackend : int { None = 0, Precision = 1, Wmi = 2 };
enum class InstantBootBackend : int { None = 0, Capability = 1, Flags = 2 };
enum class FlipToStartBackend : int { None = 0, Capability = 1, Uefi = 2 };
enum class IgpuBackend : int { None = 0, Capability = 1, Flags = 2, Gamezone = 3 };

enum class FeatureSetStatus : int {
    Ok = 0,
    Failed = 1,
    AcRequired = 2,
    RebootRequired = 3,
    DgpuActiveWarning = 4,
};

struct FeatureCapabilities {
    bool energyDriver = false;
    bool wmiGameZone = false;
    bool batteryPresent = false;

    bool microphone = false;
    TouchpadBackend touchpad = TouchpadBackend::None;
    bool fnLock = false;
    bool winKeyLock = false;

    bool powerMode = false;
    bool useThinkBookIts = false;
    bool legacyIts = false;
    PowerModeState powerModes[5] = {};
    int powerModeCount = 0;
    bool hasQuietToPerfBug = false;
    bool hasCustomToOtherBug = false;

    bool batteryMode = false;
    bool nightCharge = false;
    bool alwaysOnUsb = false;

    InstantBootBackend instantBoot = InstantBootBackend::None;
    FlipToStartBackend flipToStart = FlipToStartBackend::None;

    bool gsyncSupported = false;
    IgpuBackend igpuBackend = IgpuBackend::None;
    bool biosUmaSupported = false;
    GpuWorkingModeState gpuModes[5] = {};
    int gpuModeCount = 0;

    bool IsGpuModeSupported() const { return gpuModeCount > 0; }
};

struct FeatureSnapshot {
    bool micOn = true;
    bool touchpadLocked = false;
    bool fnLockOn = false;
    bool winKeyLocked = false;

    bool powerModeKnown = false;
    PowerModeState powerMode = PowerModeState::Balance;
    BatteryModeState batteryMode = BatteryModeState::Normal;
    bool nightChargeOn = false;
    AlwaysOnUsbState alwaysOnUsb = AlwaysOnUsbState::Off;
    InstantBootState instantBoot = InstantBootState::Off;
    bool flipToStartOn = false;
    GpuWorkingModeState gpuMode = GpuWorkingModeState::Hybrid;

    bool acConnected = true;
};

class FeatureManager {
public:
    FeatureManager(EnergyDriverClient& driver, WmiClient& wmi, const MachineSummary& machine);

    void DetectCapabilities();
    const FeatureCapabilities& Capabilities() const { return caps_; }

    FeatureSnapshot ReadSnapshot(bool cachedFnLockValid = false, bool cachedFnLockOn = false);

    bool GetMicrophoneOn(bool& outOn);
    bool SetMicrophoneOn(bool on);

    bool GetTouchpadLocked(bool& outLocked);
    bool SetTouchpadLocked(bool locked);
    bool ConsumeExpectedTouchpadEcho();

    bool GetFnLockOn(bool& outOn);
    bool SetFnLockOn(bool on);

    bool GetWinKeyLocked(bool& outLocked);
    bool SetWinKeyLocked(bool locked);

    void DescribePowerMode(wchar_t* text, size_t count) const;
    bool GetPowerMode(PowerModeState& outMode);
    FeatureSetStatus SetPowerMode(PowerModeState mode, const AppConfig& cfg);
    void SyncWindowsPowerMode(PowerModeState mode, bool enabled);
    void SuppressNextThermalEvent();
    bool ConsumeSuppressedThermalEvent();

    bool GetBatteryMode(BatteryModeState& outMode);
    bool SetBatteryMode(BatteryModeState mode);

    bool GetNightChargeOn(bool& outOn);
    bool SetNightChargeOn(bool on);

    bool GetAlwaysOnUsb(AlwaysOnUsbState& outState);
    bool SetAlwaysOnUsb(AlwaysOnUsbState state);

    bool GetInstantBoot(InstantBootState& outState);
    bool SetInstantBoot(InstantBootState state);

    bool GetFlipToStartOn(bool& outOn);
    bool SetFlipToStartOn(bool on);

    bool GetGpuWorkingMode(GpuWorkingModeState& outState);
    FeatureSetStatus SetGpuWorkingMode(GpuWorkingModeState state);

    bool IsLenovoFnKeysRunning() const;

    static const wchar_t* PowerModeLabel(PowerModeState m);
    static const wchar_t* BatteryModeLabel(BatteryModeState m);
    static const wchar_t* AlwaysOnUsbLabel(AlwaysOnUsbState s);
    static const wchar_t* InstantBootLabel(InstantBootState s);
    static const wchar_t* GpuModeLabel(GpuWorkingModeState s);

private:
    bool HasCap00(uint32_t id) const;
    bool GetIgpuMode(int32_t& outMode);
    FeatureSetStatus SetIgpuMode(int32_t mode);

    EnergyDriverClient& driver_;
    WmiClient& wmi_;
    MachineSummary machine_;
    FeatureCapabilities caps_{};

    WmiCapabilityEntry cap00_[128] = {};
    size_t cap00Count_ = 0;

    std::atomic<int> expectedTouchpadEcho_{0};
    std::atomic<int> suppressedThermalEvents_{0};
};
