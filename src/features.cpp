#include "features.h"

#include <winsvc.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <powrprof.h>
#include <tlhelp32.h>
#include <cstring>
#include <cwchar>
#include <cwctype>

namespace {

constexpr uint32_t kCapIgpuMode               = 0x00010000u;
constexpr uint32_t kCapFlipToStart            = 0x00030000u;
constexpr uint32_t kCapPowerLed               = 0x06040000u;
constexpr uint32_t kCapSupportedPowerModes    = 0x00070000u;
constexpr uint32_t kCapLegionZoneVersion      = 0x00090000u;
constexpr uint32_t kCapIgpuModeChangeStatus   = 0x000F0000u;
constexpr uint32_t kCapCpuLongTermPowerLimit  = 0x0102FF00u;
constexpr uint32_t kCapInstantBootAc          = 0x03010001u;
constexpr uint32_t kCapInstantBootUsbPd       = 0x03010002u;

constexpr wchar_t kUefiFlipGuid[] = L"{D743491E-F484-4952-A87D-8D5DD189B70C}";
constexpr wchar_t kUefiFlipVar[]  = L"FBSWIF";

constexpr wchar_t kPrecisionTpStatusSubKey[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\PrecisionTouchPad\\Status";

constexpr GUID kGuidDefaultPowerPlan      = { 0x381b4222, 0xf694, 0x41f0, { 0x96, 0x85, 0xff, 0x5b, 0xb2, 0x60, 0xdf, 0x2e } };
constexpr GUID kGuidBestPowerEfficiency   = { 0x961cc777, 0x2547, 0x4f9d, { 0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a } };
constexpr GUID kGuidBestPerformance       = { 0xded574b5, 0x45a0, 0x4f42, { 0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38 } };
constexpr GUID kGuidBalancedOverlay       = { 0x00000000, 0x0000, 0x0000, { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } };

template <typename T>
struct ComPtr {
    T* ptr = nullptr;
    ComPtr() = default;
    ~ComPtr() { Reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    void Reset() {
        if (ptr) {
            ptr->Release();
            ptr = nullptr;
        }
    }
    T** Put() {
        Reset();
        return &ptr;
    }
    T* operator->() const { return ptr; }
    explicit operator bool() const { return ptr != nullptr; }
};

struct FlipToBootUefiStruct {
    uint8_t flipToBootEn = 0;
    uint8_t reserved1 = 0;
    uint8_t reserved2 = 0;
    uint8_t reserved3 = 0;
};

bool EnablePrivilege(const wchar_t* privName) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_PRIVILEGES tp{};
    bool ok = LookupPrivilegeValueW(nullptr, privName, &tp.Privileges[0].Luid) != FALSE;
    if (ok) {
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        ok = AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr) != FALSE &&
             GetLastError() == ERROR_SUCCESS;
    }
    CloseHandle(token);
    return ok;
}

bool ContainsInsensitive(const wchar_t* haystack, const wchar_t* needle) {
    if (!haystack || !needle || !*needle) return false;
    size_t nLen = wcslen(needle);
    for (const wchar_t* p = haystack; *p; ++p) {
        size_t i = 0;
        while (i < nLen && p[i] != L'\0' && towlower(p[i]) == towlower(needle[i])) {
            ++i;
        }
        if (i == nLen) return true;
    }
    return false;
}

bool IsBitSet32(int32_t v, int bit) {
    return (static_cast<uint32_t>(v) & (1u << bit)) != 0;
}

bool IsBatteryPresentNow() {
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) return false;
    return (sps.BatteryFlag & 128u) == 0 && sps.BatteryFlag != 255u;
}

// ThinkBook ITS stores different values from GameZone. Never write these keys.
// Lenovo has shipped numeric values as both integers and strings.
int SliderValue(const wchar_t* key, const wchar_t* name) {
    wchar_t buffer[32]{};
    DWORD size = sizeof(buffer);
    DWORD type = 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, name,
                     RRF_RT_REG_DWORD | RRF_RT_REG_QWORD | RRF_RT_REG_SZ,
                     &type, buffer, &size) != ERROR_SUCCESS) {
        return -1;
    }
    if (type == REG_SZ) {
        wchar_t* end = nullptr;
        long value = wcstol(buffer, &end, 10);
        return (end != buffer && *end == L'\0' && value >= 0) ? static_cast<int>(value) : -1;
    }
    uint64_t value = 0;
    if (size != 4 && size != 8) return -1;
    memcpy(&value, buffer, size);
    return (value <= INT32_MAX) ? static_cast<int>(value) : -1;
}

const wchar_t* CurrentField() {
    int flags = SliderValue(kItsSlider, L"ITS_FN_Capability");
    return (flags >= 0 && (flags & 16) != 0) ? L"ITS_CurrentSettingV" : L"ITS_CurrentSetting";
}

bool ReadItsMode(PowerModeState& mode, bool legacy) {
    int setting = -1;
    if (legacy) {
        int automatic = SliderValue(kLegacySlider, L"AutomaticModeSetting");
        setting = SliderValue(kLegacySlider, L"CurrentSetting");
        if (automatic != (setting == 0 ? 2 : 1)) return false;
    } else {
        if (SliderValue(kItsSlider, L"Version") < 8192) return false;
        setting = SliderValue(kItsSlider, CurrentField());
    }
    switch (setting) {
        case 0: mode = PowerModeState::Balance;     return true;
        case 1: mode = PowerModeState::Quiet;       return true;
        case 3: mode = PowerModeState::Performance; return true;
        case 4: mode = PowerModeState::Extreme;     return true;
        default: return false;
    }
}

bool RequestItsMode(PowerModeState mode, bool legacy) {
    DWORD command = 0;
    switch (mode) {
        case PowerModeState::Balance:     command = legacy ? 135u : 163u; break;
        case PowerModeState::Quiet:       command = legacy ? 146u : 164u; break;
        case PowerModeState::Performance: command = legacy ? 148u : 165u; break;
        case PowerModeState::Extreme:
            if (legacy) return false;
            command = 172u;
            break;
        default: return false;
    }
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager) return false;
    SC_HANDLE service = OpenServiceW(manager, legacy ? L"LITSSVC" : L"LenovoProcessManagement", SERVICE_USER_DEFINED_CONTROL);
    CloseServiceHandle(manager);
    if (!service) return false;
    SERVICE_STATUS status{};
    bool accepted = !legacy || mode == PowerModeState::Balance ||
                    ControlService(service, 134, &status) != FALSE;
    if (accepted) {
        accepted = ControlService(service, command, &status) != FALSE;
    }
    CloseServiceHandle(service);
    return accepted;
}

bool IsAcConnectedNow() {
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) return true;
    return sps.ACLineStatus != 0;
}

void SendCtrlWinF24() {
    INPUT inputs[6]{};
    auto setKey = [&](int idx, WORD vk, bool up) {
        inputs[idx].type = INPUT_KEYBOARD;
        inputs[idx].ki.wVk = vk;
        inputs[idx].ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
    };
    setKey(0, VK_CONTROL, false);
    setKey(1, VK_LWIN,    false);
    setKey(2, VK_F24,     false);
    setKey(3, VK_F24,     true);
    setKey(4, VK_LWIN,    true);
    setKey(5, VK_CONTROL, true);
    SendInput(6, inputs, sizeof(INPUT));
}

bool HasMicrophoneEndpoints(bool* outAllMuted, bool setMute, bool targetMute) {
    ComPtr<IMMDeviceEnumerator> enumerator;
    HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(enumerator.Put()));
    if (FAILED(hr) || !enumerator) return false;

    ComPtr<IMMDeviceCollection> collection;
    hr = enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, collection.Put());
    if (FAILED(hr) || !collection) return false;

    UINT count = 0;
    if (FAILED(collection->GetCount(&count)) || count == 0) {
        return false;
    }

    bool allMuted = true;
    UINT validCount = 0;
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> dev;
        if (FAILED(collection->Item(i, dev.Put())) || !dev) continue;

        ComPtr<IAudioEndpointVolume> vol;
        if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                 reinterpret_cast<void**>(vol.Put()))) || !vol) {
            continue;
        }

        ++validCount;
        if (setMute) {
            vol->SetMute(targetMute ? TRUE : FALSE, nullptr);
        } else if (outAllMuted) {
            BOOL muted = FALSE;
            if (SUCCEEDED(vol->GetMute(&muted))) {
                allMuted = allMuted && (muted != FALSE);
            }
        }
    }

    if (outAllMuted) {
        *outAllMuted = allMuted;
    }
    return validCount > 0;
}

void WriteOverlayGuidRegistry(const wchar_t* valueName, const GUID& guid) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Control\\Power\\User\\PowerSchemes",
            0, KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
        wchar_t guidStr[64] = {};
        if (StringFromGUID2(guid, guidStr, 64) > 0) {
            DWORD bytes = static_cast<DWORD>((wcslen(guidStr) + 1) * sizeof(wchar_t));
            RegSetValueExW(key, valueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(guidStr), bytes);
        }
        RegCloseKey(key);
    }
}

void ReadBiosVersionString(wchar_t* outBuf, DWORD cap) {
    if (!outBuf || cap == 0) return;
    outBuf[0] = L'\0';
    DWORD bytes = cap * sizeof(wchar_t);
    if (RegGetValueW(
            HKEY_LOCAL_MACHINE,
            L"HARDWARE\\DESCRIPTION\\System\\BIOS",
            L"BIOSVersion",
            RRF_RT_REG_SZ,
            nullptr,
            outBuf,
            &bytes) != ERROR_SUCCESS) {
        outBuf[0] = L'\0';
    }
}

bool IsProcessRunningByName(const wchar_t* exeName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exeName) == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

bool IsServiceRunningByName(const wchar_t* svcName) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE svc = OpenServiceW(scm, svcName, SERVICE_QUERY_STATUS);
    bool running = false;
    if (svc) {
        SERVICE_STATUS_PROCESS ssp{};
        DWORD bytes = 0;
        if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &bytes)) {
            running = (ssp.dwCurrentState == SERVICE_RUNNING);
        }
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(scm);
    return running;
}

bool ProbeLenovoLighting(WmiClient& wmi, int32_t lightingId, int32_t controlInterface, int32_t lightingType) {
    wchar_t wql[192] = {};
    if (controlInterface >= 0 && lightingType >= 0) {
        swprintf_s(wql, 192,
                   L"SELECT * FROM LENOVO_LIGHTING_DATA WHERE Lighting_ID = %d AND Control_Interface = %d AND Lighting_Type = %d",
                   lightingId, controlInterface, lightingType);
    } else {
        swprintf_s(wql, 192,
                   L"SELECT * FROM LENOVO_LIGHTING_DATA WHERE Lighting_ID = %d",
                   lightingId);
    }
    if (!wmi.Exists(wql)) return false;
    int32_t stateType = 0;
    WmiParam p = WmiParam::FromInt(L"Lighting_ID", lightingId);
    return wmi.CallInt(L"LENOVO_LIGHTING_METHOD", L"Get_Lighting_Current_Status", &p, 1,
                       L"Current_State_Type", stateType);
}

} // namespace

FeatureManager::FeatureManager(EnergyDriverClient& driver, WmiClient& wmi, const MachineSummary& machine)
    : driver_(driver), wmi_(wmi), machine_(machine) {}

bool FeatureManager::HasCap00(uint32_t id) const {
    for (size_t i = 0; i < cap00Count_; ++i) {
        if (cap00_[i].id == id) return true;
    }
    return false;
}

void FeatureManager::DetectCapabilities() {
    caps_ = FeatureCapabilities{};
    caps_.energyDriver = driver_.Open();
    caps_.wmiGameZone = wmi_.Exists(L"SELECT * FROM LENOVO_GAMEZONE_DATA");
    caps_.batteryPresent = IsBatteryPresentNow();

    // Microphone
    bool dummyMuted = false;
    caps_.microphone = HasMicrophoneEndpoints(&dummyMuted, false, false);

    // Capabilities source (CapabilityData00 -> FeatureFlags fallback)
    cap00Count_ = wmi_.ReadCapabilities00(cap00_, 128);
    bool hasCapData = cap00Count_ > 0;

    int32_t featureFlags = 0;
    bool hasFeatureFlags = false;
    if (!hasCapData) {
        hasFeatureFlags = wmi_.CallInt(
            L"LENOVO_OTHER_METHOD",
            L"Get_Legion_Device_Support_Feature",
            nullptr, 0, L"Status", featureFlags);
    }

    // Touchpad Lock (Precision Touchpad first, WMI GameZone fallback)
    int32_t tpUtil = 0;
    WmiParam tpParam = WmiParam::FromInt(L"datatype", 0x12);
    if (wmi_.CallInt(L"LENOVO_UTILITY_DATA", L"GetIfSupportOrVersion", &tpParam, 1, L"Data", tpUtil) &&
        static_cast<uint32_t>(tpUtil) >= 0x18u) {
        caps_.touchpad = TouchpadBackend::Precision;
    } else {
        int32_t tpSupport = 0;
        if (wmi_.CallInt(L"LENOVO_GAMEZONE_DATA", L"IsSupportDisableTP", nullptr, 0, L"Data", tpSupport) &&
            tpSupport > 0) {
            caps_.touchpad = TouchpadBackend::Wmi;
        }
    }

    // Fn Lock
    bool fnOn = false;
    caps_.fnLock = driver_.GetFnLockState(fnOn);

    // Win Key Lock
    int32_t winSupport = 0;
    if (wmi_.CallInt(L"LENOVO_GAMEZONE_DATA", L"IsSupportDisableWinKey", nullptr, 0, L"Data", winSupport) &&
        winSupport > 0) {
        caps_.winKeyLock = true;
    }

    // Power Mode
    int32_t smartFanSupport = 0;
    if (wmi_.CallInt(L"LENOVO_GAMEZONE_DATA", L"IsSupportSmartFan", nullptr, 0, L"Data", smartFanSupport) &&
        smartFanSupport > 0) {
        caps_.powerMode = true;

        int32_t legionZoneVer = -1;
        WmiParam lzParam = WmiParam::FromUint(L"IDs", kCapLegionZoneVersion);
        if (!wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"GetFeatureValue", &lzParam, 1, L"Value", legionZoneVer)) {
            wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"Get_Support_LegionZone_Version", nullptr, 0, L"Version", legionZoneVer);
        }

        int32_t modeMask = 0;
        WmiParam pmParam = WmiParam::FromUint(L"IDs", kCapSupportedPowerModes);
        if (!wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"GetFeatureValue", &pmParam, 1, L"Value", modeMask)) {
            wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"GetSupportThermalMode", nullptr, 0, L"mode", modeMask);
        }

        auto addMode = [&](PowerModeState m) {
            if (caps_.powerModeCount < 5) {
                caps_.powerModes[caps_.powerModeCount++] = m;
            }
        };

        if (modeMask != 0) {
            if (IsBitSet32(modeMask, 0)) addMode(PowerModeState::Quiet);
            if (IsBitSet32(modeMask, 1)) addMode(PowerModeState::Balance);
            if (IsBitSet32(modeMask, 2)) addMode(PowerModeState::Performance);
            bool extremeVerOk = (smartFanSupport >= 6 && smartFanSupport <= 8) ||
                                (legionZoneVer >= 3 && legionZoneVer <= 5);
            if (IsBitSet32(modeMask, 4) && extremeVerOk) {
                addMode(PowerModeState::Extreme);
                caps_.extremeMode = true;
            }
            if (IsBitSet32(modeMask, 16)) {
                caps_.customMode = true;
            }
        }
        if (caps_.powerModeCount == 0) {
            addMode(PowerModeState::Quiet);
            addMode(PowerModeState::Balance);
            addMode(PowerModeState::Performance);
        }

        if (!caps_.customMode) {
            if (wmi_.Exists(L"SELECT * FROM LENOVO_CAPABILITY_DATA_01") ||
                wmi_.ExistsCapability01(kCapCpuLongTermPowerLimit) ||
                wmi_.Exists(L"SELECT * FROM LENOVO_FAN_METHOD") ||
                wmi_.Exists(L"SELECT * FROM LENOVO_CPU_METHOD")) {
                caps_.customMode = true;
            }
        }
        if (caps_.customMode) {
            addMode(PowerModeState::Custom);
        }

        wchar_t biosVer[64] = {};
        ReadBiosVersionString(biosVer, 64);
        caps_.hasQuietToPerfBug = ContainsInsensitive(biosVer, L"J2CN");
        caps_.hasCustomToOtherBug = ContainsInsensitive(biosVer, L"K1CN");
    }

    // SMBIOS may only report a machine type (e.g. 21R0). Probe ThinkBook ITS directly.
    PowerModeState probe{};
    if (!caps_.powerMode || !GetPowerMode(probe)) {
        bool legacy = SliderValue(kItsSlider, L"Version") < 8192;
        if (ReadItsMode(probe, legacy)) {
            caps_.powerMode = true;
            caps_.useThinkBookIts = true;
            caps_.legacyIts = legacy;
            caps_.powerModeCount = 0;
            constexpr PowerModeState kLegacyModes[] = {
                PowerModeState::Quiet, PowerModeState::Balance, PowerModeState::Performance
            };
            for (PowerModeState mode : kLegacyModes) {
                caps_.powerModes[caps_.powerModeCount++] = mode;
            }
            if (!legacy) {
                caps_.powerModes[caps_.powerModeCount++] = PowerModeState::Extreme;
                caps_.extremeMode = true;
            }
        }
    }

    // Battery Mode, Night Charge, Always On USB
    if (caps_.batteryPresent) {
        BatteryModeState bm{};
        caps_.batteryMode = driver_.GetBatteryMode(bm);

        bool nc = false;
        caps_.nightCharge = driver_.GetNightCharge(nc);
    }

    AlwaysOnUsbState usb{};
    caps_.alwaysOnUsb = driver_.GetAlwaysOnUsb(usb);

    // Instant Boot
    if (hasCapData && HasCap00(kCapInstantBootAc) && HasCap00(kCapInstantBootUsbPd)) {
        caps_.instantBoot = InstantBootBackend::Capability;
    } else if (hasFeatureFlags && IsBitSet32(featureFlags, 5) && IsBitSet32(featureFlags, 6)) {
        caps_.instantBoot = InstantBootBackend::Flags;
    }

    // Flip To Start
    if (hasCapData && HasCap00(kCapFlipToStart)) {
        caps_.flipToStart = FlipToStartBackend::Capability;
    } else {
        EnablePrivilege(SE_SYSTEM_ENVIRONMENT_NAME);
        FlipToBootUefiStruct uefi{};
        DWORD bytes = GetFirmwareEnvironmentVariableW(kUefiFlipVar, kUefiFlipGuid, &uefi, sizeof(uefi));
        if (bytes > 0) {
            caps_.flipToStart = FlipToStartBackend::Uefi;
        }
    }

    // GPU Working Mode
    int32_t gsyncSup = 0;
    if (wmi_.CallInt(L"LENOVO_GAMEZONE_DATA", L"IsSupportGSync", nullptr, 0, L"Data", gsyncSup) && gsyncSup > 0) {
        caps_.gsyncSupported = true;
    }

    int32_t igpuSup = 0;
    if (wmi_.CallInt(L"LENOVO_GAMEZONE_DATA", L"IsSupportIGPUMode", nullptr, 0, L"Data", igpuSup) && igpuSup > 0) {
        caps_.igpuBackend = IgpuBackend::Gamezone;
    } else if (hasCapData && HasCap00(kCapIgpuMode)) {
        caps_.igpuBackend = IgpuBackend::Capability;
    } else if (hasFeatureFlags && IsBitSet32(featureFlags, 0)) {
        caps_.igpuBackend = IgpuBackend::Flags;
    }

    wchar_t selections[256] = {};
    WmiParam biosItem = WmiParam::FromStr(L"Item", L"GraphicsDevice");
    if (wmi_.CallString(L"Lenovo_GetBiosSelections", L"GetBiosSelections", &biosItem, 1,
                        L"Selections", selections, 256)) {
        if (ContainsInsensitive(selections, L"UMA")) {
            caps_.biosUmaSupported = true;
        }
    }

    auto addGpuMode = [&](GpuWorkingModeState s) {
        if (caps_.gpuModeCount < 5) {
            caps_.gpuModes[caps_.gpuModeCount++] = s;
        }
    };
    bool hasIgpu = (caps_.igpuBackend != IgpuBackend::None);
    if (caps_.gsyncSupported && hasIgpu) {
        addGpuMode(GpuWorkingModeState::Hybrid);
        addGpuMode(GpuWorkingModeState::HybridIGPUOnly);
        addGpuMode(GpuWorkingModeState::HybridAuto);
        addGpuMode(GpuWorkingModeState::Discrete);
    } else if (hasIgpu) {
        addGpuMode(GpuWorkingModeState::Hybrid);
        addGpuMode(GpuWorkingModeState::HybridIGPUOnly);
        addGpuMode(GpuWorkingModeState::HybridAuto);
    } else if (caps_.gsyncSupported) {
        addGpuMode(GpuWorkingModeState::Hybrid);
        addGpuMode(GpuWorkingModeState::Discrete);
    }
    if (caps_.gpuModeCount > 0 && caps_.biosUmaSupported) {
        addGpuMode(GpuWorkingModeState::UMA);
    }

    // White Keyboard Backlight (EnergyDrv IOCTL 0x83102144 or LENOVO_LIGHTING_DATA id 0)
    int maxWhiteLv = 0;
    if (driver_.GetWhiteBacklightMaxLevel(maxWhiteLv) && maxWhiteLv >= 1) {
        caps_.whiteBacklight = true;
        caps_.whiteBacklightMaxLevel = maxWhiteLv;
    } else if (ProbeLenovoLighting(wmi_, 0, 0, 1)) {
        caps_.whiteBacklight = true;
        caps_.whiteBacklightMaxLevel = 2;
    }

    // Chassis LEDs (LENOVO_LIGHTING_DATA: Ports id 5, Logo id 3, Power LED id 6 / cap 0x06040000)
    caps_.portsLight = ProbeLenovoLighting(wmi_, 5, 1, 0);
    caps_.logoLight = ProbeLenovoLighting(wmi_, 3, 1, 0);
    if (ProbeLenovoLighting(wmi_, 6, -1, -1)) {
        caps_.powerLed = true;
    } else if (hasCapData && HasCap00(kCapPowerLed)) {
        int32_t ledVal = 0;
        WmiParam p = WmiParam::FromUint(L"IDs", kCapPowerLed);
        if (wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"GetFeatureValue", &p, 1, L"Value", ledVal)) {
            caps_.powerLed = true;
        }
    }
}

bool FeatureManager::IsPowerModeSupported(PowerModeState mode) const {
    for (int i = 0; i < caps_.powerModeCount; ++i) {
        if (caps_.powerModes[i] == mode) return true;
    }
    return false;
}

bool FeatureManager::ResolvePowerMode(PowerModeState requested, PowerModeState& outResolved) const {
    constexpr PowerModeState kOrder[] = {
        PowerModeState::Quiet,
        PowerModeState::Balance,
        PowerModeState::Performance,
        PowerModeState::Extreme,
        PowerModeState::Custom,
    };
    return ResolveOrderedFallback(requested, caps_.powerModes, caps_.powerModeCount, kOrder, 5, outResolved);
}

bool FeatureManager::ResolveGpuMode(GpuWorkingModeState requested, GpuWorkingModeState& outResolved) const {
    constexpr GpuWorkingModeState kOrder[] = {
        GpuWorkingModeState::Hybrid,
        GpuWorkingModeState::HybridIGPUOnly,
        GpuWorkingModeState::HybridAuto,
        GpuWorkingModeState::Discrete,
        GpuWorkingModeState::UMA,
    };
    return ResolveOrderedFallback(requested, caps_.gpuModes, caps_.gpuModeCount, kOrder, 5, outResolved);
}

FeatureSnapshot FeatureManager::ReadSnapshot(bool cachedFnLockValid, bool cachedFnLockOn) {
    FeatureSnapshot snap;
    snap.acConnected = IsAcConnectedNow();

    if (caps_.microphone) {
        GetMicrophoneOn(snap.micOn);
    }
    if (caps_.touchpad != TouchpadBackend::None) {
        GetTouchpadLocked(snap.touchpadLocked);
    }
    if (caps_.fnLock) {
        if (cachedFnLockValid) {
            snap.fnLockOn = cachedFnLockOn;
        } else {
            GetFnLockOn(snap.fnLockOn);
        }
    }
    if (caps_.winKeyLock) {
        GetWinKeyLocked(snap.winKeyLocked);
    }
    if (caps_.powerMode) {
        snap.powerModeKnown = GetPowerMode(snap.powerMode);
    }
    if (caps_.batteryMode) {
        GetBatteryMode(snap.batteryMode);
    }
    if (caps_.nightCharge) {
        GetNightChargeOn(snap.nightChargeOn);
    }
    if (caps_.alwaysOnUsb) {
        GetAlwaysOnUsb(snap.alwaysOnUsb);
    }
    if (caps_.instantBoot != InstantBootBackend::None) {
        GetInstantBoot(snap.instantBoot);
    }
    if (caps_.flipToStart != FlipToStartBackend::None) {
        GetFlipToStartOn(snap.flipToStartOn);
    }
    if (caps_.IsGpuModeSupported()) {
        GetGpuWorkingMode(snap.gpuMode);
    }
    return snap;
}

bool FeatureManager::GetMicrophoneOn(bool& outOn) {
    bool allMuted = false;
    if (!HasMicrophoneEndpoints(&allMuted, false, false)) return false;
    outOn = !allMuted;
    return true;
}

bool FeatureManager::SetMicrophoneOn(bool on) {
    bool mute = !on;
    if (!HasMicrophoneEndpoints(nullptr, true, mute)) return false;

    // Sync special F4 mic LED on non-Legion Lenovo series (IdeaPad / Yoga / ThinkBook).
    if (machine_.series == MachineSeries::IdeaPad ||
        machine_.series == MachineSeries::Yoga ||
        machine_.series == MachineSeries::ThinkBook) {
        WmiParam p = WmiParam::FromInt(L"featuretype", mute ? 1 : 2);
        wmi_.CallVoid(L"LENOVO_UTILITY_DATA", L"SetFeature", &p, 1);
    }
    return true;
}

bool FeatureManager::GetTouchpadLocked(bool& outLocked) {
    if (caps_.touchpad == TouchpadBackend::Precision) {
        DWORD enabled = 1;
        DWORD size = sizeof(enabled);
        LSTATUS st = RegGetValueW(
            HKEY_CURRENT_USER, kPrecisionTpStatusSubKey, L"Enabled",
            RRF_RT_REG_DWORD, nullptr, &enabled, &size);
        if (st == ERROR_SUCCESS) {
            outLocked = (enabled == 0);
            return true;
        }
        outLocked = false;
        return true;
    }

    if (caps_.touchpad == TouchpadBackend::Wmi) {
        int32_t val = 0;
        if (!wmi_.CallInt(L"LENOVO_GAMEZONE_DATA", L"GetTPStatus", nullptr, 0, L"Data", val)) {
            return false;
        }
        outLocked = (val != 0);
        return true;
    }
    return false;
}

bool FeatureManager::SetTouchpadLocked(bool locked) {
    if (caps_.touchpad == TouchpadBackend::Precision) {
        bool cur = false;
        if (GetTouchpadLocked(cur) && cur == locked) {
            return true;
        }
        SendCtrlWinF24();
        return true;
    }

    if (caps_.touchpad == TouchpadBackend::Wmi) {
        expectedTouchpadEcho_.fetch_add(1, std::memory_order_acq_rel);
        WmiParam p = WmiParam::FromInt(L"Data", locked ? 1 : 0);
        return wmi_.CallVoid(L"LENOVO_GAMEZONE_DATA", L"SetTPStatus", &p, 1);
    }
    return false;
}

bool FeatureManager::ConsumeExpectedTouchpadEcho() {
    int cur = expectedTouchpadEcho_.load(std::memory_order_acquire);
    while (cur > 0) {
        if (expectedTouchpadEcho_.compare_exchange_weak(cur, cur - 1, std::memory_order_acq_rel)) {
            return true;
        }
    }
    return false;
}

bool FeatureManager::GetFnLockOn(bool& outOn) {
    return driver_.GetFnLockState(outOn);
}

bool FeatureManager::SetFnLockOn(bool on) {
    return driver_.SetFnLockState(on);
}

bool FeatureManager::GetWinKeyLocked(bool& outLocked) {
    int32_t val = 0;
    if (!wmi_.CallInt(L"LENOVO_GAMEZONE_DATA", L"GetWinKeyStatus", nullptr, 0, L"Data", val)) {
        return false;
    }
    outLocked = (val != 0);
    return true;
}

bool FeatureManager::SetWinKeyLocked(bool locked) {
    WmiParam p = WmiParam::FromInt(L"Data", locked ? 1 : 0);
    return wmi_.CallVoid(L"LENOVO_GAMEZONE_DATA", L"SetWinKeyStatus", &p, 1);
}

void FeatureManager::DescribePowerMode(wchar_t* text, size_t count) const {
    const wchar_t* backend = caps_.useThinkBookIts
        ? (caps_.legacyIts ? L"LITSSVC" : L"LenovoProcessManagement")
        : (caps_.powerMode ? L"GameZone" : L"Unavailable");
    const wchar_t* curField = CurrentField();
    swprintf_s(text, count,
               L"Power mode interface: %ls\r\nPowerSlider version: %d\r\n%ls: %d\r\n"
               L"Legacy automatic/current: %d / %d\r\n\r\n-1 means missing or unreadable.",
               backend,
               SliderValue(kItsSlider, L"Version"),
               curField,
               SliderValue(kItsSlider, curField),
               SliderValue(kLegacySlider, L"AutomaticModeSetting"),
               SliderValue(kLegacySlider, L"CurrentSetting"));
}

bool FeatureManager::GetPowerMode(PowerModeState& outMode) {
    if (caps_.useThinkBookIts) {
        return ReadItsMode(outMode, caps_.legacyIts);
    }
    int32_t raw = 0;
    if (!wmi_.CallInt(L"LENOVO_GAMEZONE_DATA", L"GetSmartFanMode", nullptr, 0, L"Data", raw)) {
        return false;
    }
    int32_t mapped = raw - 1;
    switch (mapped) {
        case 0:   outMode = PowerModeState::Quiet; break;
        case 1:   outMode = PowerModeState::Balance; break;
        case 2:   outMode = PowerModeState::Performance; break;
        case 223: outMode = PowerModeState::Extreme; break;
        case 254: outMode = PowerModeState::Custom; break;
        default:  return false;
    }
    return true;
}

void FeatureManager::SuppressNextThermalEvent() {
    suppressedThermalEvents_.fetch_add(1, std::memory_order_acq_rel);
}

bool FeatureManager::ConsumeSuppressedThermalEvent() {
    int cur = suppressedThermalEvents_.load(std::memory_order_acquire);
    while (cur > 0) {
        if (suppressedThermalEvents_.compare_exchange_weak(cur, cur - 1, std::memory_order_acq_rel)) {
            return true;
        }
    }
    return false;
}

FeatureSetStatus FeatureManager::SetPowerMode(PowerModeState mode, const AppConfig& cfg) {
    if (!caps_.powerMode) return FeatureSetStatus::Failed;

    PowerModeState resolved = mode;
    if (!ResolvePowerMode(mode, resolved)) return FeatureSetStatus::Failed;
    mode = resolved;

    if ((mode == PowerModeState::Performance || mode == PowerModeState::Extreme || mode == PowerModeState::Custom) &&
        !cfg.allowAllPowerModesOnBattery && !IsAcConnectedNow()) {
        return FeatureSetStatus::AcRequired;
    }

    if (caps_.useThinkBookIts) {
        return RequestItsMode(mode, caps_.legacyIts) ? FeatureSetStatus::Ok : FeatureSetStatus::Failed;
    }

    PowerModeState current = PowerModeState::Balance;
    GetPowerMode(current);

    auto writeSmartFan = [&](PowerModeState target) -> bool {
        WmiParam p = WmiParam::FromInt(L"Data", static_cast<int32_t>(target) + 1);
        return wmi_.CallVoid(L"LENOVO_GAMEZONE_DATA", L"SetSmartFanMode", &p, 1);
    };

    if (caps_.hasQuietToPerfBug && current == PowerModeState::Quiet && mode == PowerModeState::Performance) {
        SuppressNextThermalEvent();
        writeSmartFan(PowerModeState::Balance);
        Sleep(500);
    }

    if (caps_.hasCustomToOtherBug && current == PowerModeState::Custom && mode != PowerModeState::Custom) {
        SuppressNextThermalEvent();
        PowerModeState intermediate = PowerModeState::Balance;
        if (mode == PowerModeState::Quiet) intermediate = PowerModeState::Performance;
        else if (mode == PowerModeState::Balance) intermediate = PowerModeState::Quiet;
        else if (mode == PowerModeState::Extreme) intermediate = PowerModeState::Extreme;
        writeSmartFan(intermediate);
        Sleep(500);
    }

    SuppressNextThermalEvent();
    if (!writeSmartFan(mode)) {
        return FeatureSetStatus::Failed;
    }

    SyncWindowsPowerMode(mode, cfg.syncWindowsPowerMode);
    return FeatureSetStatus::Ok;
}

void FeatureManager::SyncWindowsPowerMode(PowerModeState mode, bool enabled) {
    if (!enabled) return;

    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps) && sps.SystemStatusFlag != 0) {
        // Battery Saver active: skip Windows power mode overlay change.
        return;
    }

    using PfnPowerSetActiveOverlayScheme = DWORD(WINAPI*)(const GUID*);
    static HMODULE hPowrProf = LoadLibraryW(L"powrprof.dll");
    static auto pSetOverlay = hPowrProf
        ? reinterpret_cast<PfnPowerSetActiveOverlayScheme>(GetProcAddress(hPowrProf, "PowerSetActiveOverlayScheme"))
        : nullptr;
    if (!pSetOverlay) return;

    GUID* activeScheme = nullptr;
    if (PowerGetActiveScheme(nullptr, &activeScheme) == ERROR_SUCCESS && activeScheme) {
        if (!IsEqualGUID(*activeScheme, kGuidDefaultPowerPlan)) {
            PowerSetActiveScheme(nullptr, &kGuidDefaultPowerPlan);
        }
        LocalFree(activeScheme);
    }

    GUID overlay = kGuidBalancedOverlay;
    if (mode == PowerModeState::Quiet) {
        overlay = kGuidBestPowerEfficiency;
    } else if (mode == PowerModeState::Performance || mode == PowerModeState::Extreme || mode == PowerModeState::Custom) {
        overlay = kGuidBestPerformance;
    }

    pSetOverlay(&overlay);
    WriteOverlayGuidRegistry(L"ActiveOverlayAcPowerScheme", overlay);
    WriteOverlayGuidRegistry(L"ActiveOverlayDcPowerScheme", overlay);
}

bool FeatureManager::GetBatteryMode(BatteryModeState& outMode) {
    return driver_.GetBatteryMode(outMode);
}

bool FeatureManager::SetBatteryMode(BatteryModeState mode) {
    return driver_.SetBatteryMode(mode);
}

bool FeatureManager::GetNightChargeOn(bool& outOn) {
    return driver_.GetNightCharge(outOn);
}

bool FeatureManager::SetNightChargeOn(bool on) {
    return driver_.SetNightCharge(on);
}

bool FeatureManager::GetAlwaysOnUsb(AlwaysOnUsbState& outState) {
    return driver_.GetAlwaysOnUsb(outState);
}

bool FeatureManager::SetAlwaysOnUsb(AlwaysOnUsbState state) {
    return driver_.SetAlwaysOnUsb(state);
}

bool FeatureManager::GetInstantBoot(InstantBootState& outState) {
    bool ac = false;
    bool usb = false;
    if (caps_.instantBoot == InstantBootBackend::Capability) {
        int32_t v1 = 0, v2 = 0;
        WmiParam p1 = WmiParam::FromUint(L"IDs", kCapInstantBootAc);
        WmiParam p2 = WmiParam::FromUint(L"IDs", kCapInstantBootUsbPd);
        if (!wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"GetFeatureValue", &p1, 1, L"Value", v1) ||
            !wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"GetFeatureValue", &p2, 1, L"Value", v2)) {
            return false;
        }
        ac = (v1 != 0);
        usb = (v2 != 0);
    } else if (caps_.instantBoot == InstantBootBackend::Flags) {
        int32_t flags = 0;
        if (!wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"Get_Device_Current_Support_Feature", nullptr, 0, L"Flag", flags)) {
            return false;
        }
        ac = IsBitSet32(flags, 5);
        usb = IsBitSet32(flags, 6);
    } else {
        return false;
    }

    if (ac && usb)      outState = InstantBootState::AcAndUsbPowerDelivery;
    else if (ac)        outState = InstantBootState::AcAdapter;
    else if (usb)       outState = InstantBootState::UsbPowerDelivery;
    else                outState = InstantBootState::Off;
    return true;
}

bool FeatureManager::SetInstantBoot(InstantBootState state) {
    int32_t ac = (state == InstantBootState::AcAdapter || state == InstantBootState::AcAndUsbPowerDelivery) ? 1 : 0;
    int32_t usb = (state == InstantBootState::UsbPowerDelivery || state == InstantBootState::AcAndUsbPowerDelivery) ? 1 : 0;

    if (caps_.instantBoot == InstantBootBackend::Capability) {
        WmiParam pAc[2] = { WmiParam::FromUint(L"IDs", kCapInstantBootAc), WmiParam::FromInt(L"value", ac) };
        WmiParam pUsb[2] = { WmiParam::FromUint(L"IDs", kCapInstantBootUsbPd), WmiParam::FromInt(L"value", usb) };
        return wmi_.CallVoid(L"LENOVO_OTHER_METHOD", L"SetFeatureValue", pAc, 2) &&
               wmi_.CallVoid(L"LENOVO_OTHER_METHOD", L"SetFeatureValue", pUsb, 2);
    }

    if (caps_.instantBoot == InstantBootBackend::Flags) {
        WmiParam pAc[2] = { WmiParam::FromInt(L"FunctionID", 5), WmiParam::FromInt(L"value", ac) };
        WmiParam pUsb[2] = { WmiParam::FromInt(L"FunctionID", 6), WmiParam::FromInt(L"value", usb) };
        int32_t ret = 0;
        return wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"Set_Device_Current_Support_Feature", pAc, 2, L"ret", ret) &&
               wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"Set_Device_Current_Support_Feature", pUsb, 2, L"ret", ret);
    }
    return false;
}

bool FeatureManager::GetFlipToStartOn(bool& outOn) {
    if (caps_.flipToStart == FlipToStartBackend::Capability) {
        int32_t v = 0;
        WmiParam p = WmiParam::FromUint(L"IDs", kCapFlipToStart);
        if (!wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"GetFeatureValue", &p, 1, L"Value", v)) {
            return false;
        }
        outOn = (v != 0);
        return true;
    }

    if (caps_.flipToStart == FlipToStartBackend::Uefi) {
        EnablePrivilege(SE_SYSTEM_ENVIRONMENT_NAME);
        FlipToBootUefiStruct uefi{};
        DWORD bytes = GetFirmwareEnvironmentVariableW(kUefiFlipVar, kUefiFlipGuid, &uefi, sizeof(uefi));
        if (bytes == 0) return false;
        outOn = (uefi.flipToBootEn != 0);
        return true;
    }
    return false;
}

bool FeatureManager::SetFlipToStartOn(bool on) {
    if (caps_.flipToStart == FlipToStartBackend::Capability) {
        WmiParam p[2] = { WmiParam::FromUint(L"IDs", kCapFlipToStart), WmiParam::FromInt(L"value", on ? 1 : 0) };
        return wmi_.CallVoid(L"LENOVO_OTHER_METHOD", L"SetFeatureValue", p, 2);
    }

    if (caps_.flipToStart == FlipToStartBackend::Uefi) {
        EnablePrivilege(SE_SYSTEM_ENVIRONMENT_NAME);
        FlipToBootUefiStruct uefi{};
        uefi.flipToBootEn = on ? 1 : 0;
        constexpr DWORD attrs = 0x00000001u | 0x00000002u | 0x00000004u; // NV | BS | RT
        return SetFirmwareEnvironmentVariableExW(kUefiFlipVar, kUefiFlipGuid, &uefi, sizeof(uefi), attrs) != FALSE;
    }
    return false;
}

bool FeatureManager::GetIgpuMode(int32_t& outMode) {
    if (caps_.igpuBackend == IgpuBackend::Capability) {
        WmiParam p = WmiParam::FromUint(L"IDs", kCapIgpuMode);
        return wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"GetFeatureValue", &p, 1, L"Value", outMode);
    }
    if (caps_.igpuBackend == IgpuBackend::Flags) {
        int32_t flags = 0;
        if (!wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"Get_Device_Current_Support_Feature", nullptr, 0, L"Flag", flags)) {
            return false;
        }
        outMode = 0;
        if (IsBitSet32(flags, 0)) outMode = 1; // IGPUOnly
        if (IsBitSet32(flags, 1)) outMode = 2; // Auto
        return true;
    }
    if (caps_.igpuBackend == IgpuBackend::Gamezone) {
        return wmi_.CallInt(L"LENOVO_GAMEZONE_DATA", L"GetIGPUModeStatus", nullptr, 0, L"Data", outMode);
    }
    return false;
}

FeatureSetStatus FeatureManager::SetIgpuMode(int32_t mode) {
    if (caps_.igpuBackend == IgpuBackend::Capability) {
        WmiParam p[2] = { WmiParam::FromUint(L"IDs", kCapIgpuMode), WmiParam::FromInt(L"value", mode) };
        if (!wmi_.CallVoid(L"LENOVO_OTHER_METHOD", L"SetFeatureValue", p, 2)) return FeatureSetStatus::Failed;
        int32_t status = 1;
        WmiParam ps = WmiParam::FromUint(L"IDs", kCapIgpuModeChangeStatus);
        if (wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"GetFeatureValue", &ps, 1, L"Value", status) && status == 0) {
            return FeatureSetStatus::DgpuActiveWarning;
        }
        return FeatureSetStatus::Ok;
    }

    if (caps_.igpuBackend == IgpuBackend::Flags) {
        WmiParam p[2] = { WmiParam::FromInt(L"FunctionID", 1), WmiParam::FromInt(L"value", mode) };
        int32_t ret = 1;
        if (!wmi_.CallInt(L"LENOVO_OTHER_METHOD", L"Set_Device_Current_Support_Feature", p, 2, L"ret", ret)) {
            return FeatureSetStatus::Failed;
        }
        return (ret == 0) ? FeatureSetStatus::DgpuActiveWarning : FeatureSetStatus::Ok;
    }

    if (caps_.igpuBackend == IgpuBackend::Gamezone) {
        WmiParam p = WmiParam::FromInt(L"mode", mode);
        if (!wmi_.CallVoid(L"LENOVO_GAMEZONE_DATA", L"SetIGPUModeStatus", &p, 1)) {
            return FeatureSetStatus::Failed;
        }
        // Notify firmware of dGPU status after switch (1 when not IGPUOnly, 0 when IGPUOnly).
        WmiParam pn = WmiParam::FromInt(L"Status", (mode == 1) ? 0 : 1);
        wmi_.CallVoid(L"LENOVO_GAMEZONE_DATA", L"NotifyDGPUStatus", &pn, 1);
        return FeatureSetStatus::Ok;
    }
    return FeatureSetStatus::Failed;
}

bool FeatureManager::GetGpuWorkingMode(GpuWorkingModeState& outState) {
    if (caps_.biosUmaSupported) {
        wchar_t curBios[128] = {};
        if (wmi_.ReadBiosSetting(L"GraphicsDevice", curBios, 128) &&
            ContainsInsensitive(curBios, L"UMA")) {
            outState = GpuWorkingModeState::UMA;
            return true;
        }
    }

    int32_t gsync = 0; // GSyncState.Off (0) = Hybrid when GSync unsupported
    if (caps_.gsyncSupported) {
        if (!wmi_.CallInt(L"LENOVO_GAMEZONE_DATA", L"GetGSyncStatus", nullptr, 0, L"Data", gsync)) {
            return false;
        }
    }

    int32_t igpu = 0;
    if (caps_.igpuBackend != IgpuBackend::None) {
        GetIgpuMode(igpu);
    }

    if (gsync != 0) {
        outState = GpuWorkingModeState::Discrete;
        return true;
    }

    switch (igpu) {
        case 1:  outState = GpuWorkingModeState::HybridIGPUOnly; break;
        case 2:  outState = GpuWorkingModeState::HybridAuto; break;
        default: outState = GpuWorkingModeState::Hybrid; break;
    }
    return true;
}

FeatureSetStatus FeatureManager::SetGpuWorkingMode(GpuWorkingModeState state) {
    if (!caps_.IsGpuModeSupported()) return FeatureSetStatus::Failed;

    GpuWorkingModeState resolved = state;
    if (!ResolveGpuMode(state, resolved)) return FeatureSetStatus::Failed;
    state = resolved;

    if (state == GpuWorkingModeState::UMA && caps_.biosUmaSupported) {
        WmiParam p1 = WmiParam::FromStr(L"parameter", L"GraphicsDevice,UMA Graphics,");
        if (!wmi_.CallVoid(L"Lenovo_SetBiosSetting", L"SetBiosSetting", &p1, 1)) return FeatureSetStatus::Failed;
        if (!wmi_.CallVoid(L"Lenovo_SaveBiosSettings", L"SaveBiosSettings", nullptr, 0)) return FeatureSetStatus::Failed;
        return FeatureSetStatus::RebootRequired;
    }

    bool biosChanged = false;
    if (caps_.biosUmaSupported) {
        wchar_t curBios[128] = {};
        if (wmi_.ReadBiosSetting(L"GraphicsDevice", curBios, 128)) {
            bool isDiscreteBios = ContainsInsensitive(curBios, L"Discrete");
            bool isUmaBios = ContainsInsensitive(curBios, L"UMA");
            if (state == GpuWorkingModeState::Discrete && !isDiscreteBios) {
                WmiParam p1 = WmiParam::FromStr(L"parameter", L"GraphicsDevice,Discrete Graphics,");
                wmi_.CallVoid(L"Lenovo_SetBiosSetting", L"SetBiosSetting", &p1, 1);
                wmi_.CallVoid(L"Lenovo_SaveBiosSettings", L"SaveBiosSettings", nullptr, 0);
                biosChanged = true;
            } else if (state != GpuWorkingModeState::Discrete && (isUmaBios || isDiscreteBios)) {
                WmiParam p1 = WmiParam::FromStr(L"parameter", L"GraphicsDevice,Switchable Graphics,");
                wmi_.CallVoid(L"Lenovo_SetBiosSetting", L"SetBiosSetting", &p1, 1);
                wmi_.CallVoid(L"Lenovo_SaveBiosSettings", L"SaveBiosSettings", nullptr, 0);
                biosChanged = true;
            }
        }
    }

    // GSync: 0 = Hybrid (GSync Off), 1 = dGPU (GSync On)
    int32_t targetGsync = (state == GpuWorkingModeState::Discrete) ? 1 : 0;
    int32_t targetIgpu = 0;
    if (state == GpuWorkingModeState::HybridIGPUOnly) targetIgpu = 1;
    else if (state == GpuWorkingModeState::HybridAuto) targetIgpu = 2;

    bool gsyncChanged = false;
    if (caps_.gsyncSupported) {
        int32_t curGsync = targetGsync;
        wmi_.CallInt(L"LENOVO_GAMEZONE_DATA", L"GetGSyncStatus", nullptr, 0, L"Data", curGsync);
        if (curGsync != targetGsync) {
            WmiParam p = WmiParam::FromInt(L"Data", targetGsync);
            if (!wmi_.CallVoid(L"LENOVO_GAMEZONE_DATA", L"SetGSyncStatus", &p, 1)) {
                return FeatureSetStatus::Failed;
            }
            gsyncChanged = true;
        }
    }

    if (caps_.igpuBackend != IgpuBackend::None) {
        int32_t curIgpu = targetIgpu;
        GetIgpuMode(curIgpu);
        if (curIgpu != targetIgpu) {
            FeatureSetStatus igpuRes = SetIgpuMode(targetIgpu);
            if (igpuRes == FeatureSetStatus::DgpuActiveWarning && !gsyncChanged) {
                return FeatureSetStatus::DgpuActiveWarning;
            }
            if (igpuRes == FeatureSetStatus::Failed) {
                return FeatureSetStatus::Failed;
            }
        }
    }

    return (gsyncChanged || biosChanged) ? FeatureSetStatus::RebootRequired : FeatureSetStatus::Ok;
}

bool FeatureManager::IsLenovoFnKeysRunning() const {
    if (IsServiceRunningByName(L"LenovoFnAndFunctionKeys")) return true;
    if (IsProcessRunningByName(L"LenovoUtilityUI.exe")) return true;
    if (IsProcessRunningByName(L"LenovoUtilityService.exe")) return true;
    if (IsProcessRunningByName(L"LenovoSmartKey.exe")) return true;
    return false;
}

const wchar_t* FeatureManager::PowerModeLabel(PowerModeState m) {
    switch (m) {
        case PowerModeState::Quiet:       return L"Quiet";
        case PowerModeState::Balance:     return L"Balance";
        case PowerModeState::Performance: return L"Performance";
        case PowerModeState::Extreme:     return L"Extreme";
        case PowerModeState::Custom:      return L"Custom";
        default:                          return L"Balance";
    }
}

const wchar_t* FeatureManager::BatteryModeLabel(BatteryModeState m) {
    switch (m) {
        case BatteryModeState::Conservation: return L"Conservation";
        case BatteryModeState::Normal:       return L"Normal";
        case BatteryModeState::RapidCharge:  return L"Rapid Charge";
        default:                             return L"Normal";
    }
}

const wchar_t* FeatureManager::AlwaysOnUsbLabel(AlwaysOnUsbState s) {
    switch (s) {
        case AlwaysOnUsbState::Off:            return L"Off";
        case AlwaysOnUsbState::OnWhenSleeping: return L"When Sleeping";
        case AlwaysOnUsbState::OnAlways:       return L"Always";
        default:                               return L"Off";
    }
}

const wchar_t* FeatureManager::InstantBootLabel(InstantBootState s) {
    switch (s) {
        case InstantBootState::Off:                   return L"Off";
        case InstantBootState::AcAdapter:             return L"AC Adapter";
        case InstantBootState::UsbPowerDelivery:      return L"USB-PD";
        case InstantBootState::AcAndUsbPowerDelivery: return L"AC + USB-PD";
        default:                                      return L"Off";
    }
}

const wchar_t* FeatureManager::GpuModeLabel(GpuWorkingModeState s) {
    switch (s) {
        case GpuWorkingModeState::Hybrid:         return L"Hybrid";
        case GpuWorkingModeState::HybridIGPUOnly: return L"Hybrid-iGPU";
        case GpuWorkingModeState::HybridAuto:     return L"Hybrid-Auto";
        case GpuWorkingModeState::Discrete:       return L"dGPU";
        case GpuWorkingModeState::UMA:            return L"UMA";
        default:                                  return L"Hybrid";
    }
}
