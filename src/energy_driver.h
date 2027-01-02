#pragma once

#include <windows.h>
#include <cstdint>

enum class BatteryModeState : int {
    Conservation = 0,
    Normal       = 1,
    RapidCharge  = 2,
};

enum class AlwaysOnUsbState : int {
    Off            = 0,
    OnWhenSleeping = 1,
    OnAlways       = 2,
};

enum class MachineSeries : int {
    Unknown       = 0,
    ModernLegion  = 1,
    LegacyLegion  = 2,
    LOQ           = 3,
    IdeaPad       = 4,
    Yoga          = 5,
    ThinkBook     = 6,
};

struct MachineSummary {
    wchar_t productName[64] = {};
    wchar_t family[128] = {};
    MachineSeries series = MachineSeries::Unknown;
    bool autoInverted = false;
};

struct DriverBenchmarkResult {
    bool ok = false;
    DWORD lastError = 0;
    bool initialState = false;
    int iterations = 0;
    double readMinMs = 0.0;
    double readAvgMs = 0.0;
    double readMaxMs = 0.0;
    double writeMinMs = 0.0;
    double writeAvgMs = 0.0;
    double writeMaxMs = 0.0;
};

MachineSummary DetectMachineSummary();

class EnergyDriverClient {
public:
    EnergyDriverClient();
    ~EnergyDriverClient();

    EnergyDriverClient(const EnergyDriverClient&) = delete;
    EnergyDriverClient& operator=(const EnergyDriverClient&) = delete;

    void SetInverted(bool inverted);
    bool IsInverted() const;

    bool Open(DWORD* outErr = nullptr);
    void Close();
    bool IsConnected() const;

    // Separate handle for DriverKeyListener so SmartFnLock worker never blocks on listener I/O.
    static HANDLE OpenRawHandle(DWORD* outErr = nullptr);

    bool SendIoctl(DWORD ioctl, DWORD inVal, DWORD& outVal, DWORD* outErr = nullptr);

    bool GetFnLockState(bool& outIsOn, DWORD* outErr = nullptr);
    bool SetFnLockState(bool on, DWORD* outErr = nullptr);

    bool GetBatteryMode(BatteryModeState& outState, DWORD* outErr = nullptr);
    bool SetBatteryMode(BatteryModeState state, DWORD* outErr = nullptr);

    bool GetNightCharge(bool& outOn, DWORD* outErr = nullptr);
    bool SetNightCharge(bool on, DWORD* outErr = nullptr);

    bool GetAlwaysOnUsb(AlwaysOnUsbState& outState, DWORD* outErr = nullptr);
    bool SetAlwaysOnUsb(AlwaysOnUsbState state, DWORD* outErr = nullptr);

    // IOCTL 0x83102144 white keyboard backlight
    bool GetWhiteBacklightMaxLevel(int& outMaxLevel, DWORD* outErr = nullptr);
    bool GetWhiteBacklightLevel(int& outLevel, DWORD* outErr = nullptr);
    bool SetWhiteBacklightLevel(int level, DWORD* outErr = nullptr);

    DriverBenchmarkResult RunBenchmark(int iterations = 10);

private:
    bool OpenLocked(DWORD* outErr);
    void CloseLocked();
    bool SendIoctlLocked(DWORD ioctl, DWORD inVal, DWORD& outVal, DWORD& outErr);

    CRITICAL_SECTION lock_{};
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    bool inverted_ = false;
};
