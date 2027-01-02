#pragma once

#include "energy_driver.h"
#include "wmi_client.h"

#include <windows.h>
#include <atomic>
#include <cstdint>

constexpr UINT WM_APP_DRIVER_KEY     = WM_APP + 11; // WPARAM = uint32_t DriverKey bitmask
constexpr UINT WM_APP_UTILITY_EVENT  = WM_APP + 12; // WPARAM = int32_t PressTypeDataVal
constexpr UINT WM_APP_THERMAL_EVENT       = WM_APP + 13; // WPARAM = int32_t ThermalMode raw
constexpr UINT WM_APP_WINKEY_EVENT        = WM_APP + 14; // WPARAM = int32_t KeyLockState
constexpr UINT WM_APP_LIGHT_PROFILE_EVENT = WM_APP + 17; // WPARAM = int32_t EventId (Fn+Space RGB)

// DriverKey bitmask flags from LLT Enums.cs
enum DriverKeyFlag : uint32_t {
    DRIVER_KEY_FN_Q      = 1u,
    DRIVER_KEY_FN_F5_F6  = 16u,
    DRIVER_KEY_FN_F10    = 32u,
    DRIVER_KEY_FN_F4     = 256u,
    DRIVER_KEY_FN_SPACE  = 4096u,
    DRIVER_KEY_FN_F8     = 8192u,
};

// SpecialKey values from LLT Enums.cs
enum UtilityKeyVal : int32_t {
    UTILITY_FN_LOCK_ON   = 2,
    UTILITY_FN_LOCK_OFF  = 3,
    UTILITY_CAMERA_ON    = 12,
    UTILITY_CAMERA_OFF   = 13,
    UTILITY_FN_F4        = 62,
    UTILITY_FN_F8_TB     = 41,
};

class HardwareListeners {
public:
    explicit HardwareListeners(WmiClient& wmi);
    ~HardwareListeners();

    HardwareListeners(const HardwareListeners&) = delete;
    HardwareListeners& operator=(const HardwareListeners&) = delete;

    void Start(HWND notifyHwnd, bool listenForDriverKeys = true);
    void Stop();
    void OnPowerResume();

private:
    static DWORD WINAPI DriverKeyThreadProc(LPVOID param);
    void DriverKeyLoop();
    void StartWmiSubscriptions();
    void StopWmiSubscriptions();

    WmiClient& wmi_;
    HWND hwnd_ = nullptr;

    HANDLE stopEvent_ = nullptr;
    HANDLE resumeEvent_ = nullptr;
    HANDLE driverThread_ = nullptr;
    std::atomic<bool> running_{false};

    WmiEventSink* utilitySink_ = nullptr;
    WmiEventSink* thermalSink_ = nullptr;
    WmiEventSink* winKeySink_  = nullptr;
    WmiEventSink* lightProfileSink_ = nullptr;
};
