#include "energy_driver.h"

#include <cwchar>
#include <cwctype>

namespace {

constexpr wchar_t kEnergyDevicePath[] = L"\\\\.\\EnergyDrv";
constexpr DWORD kDeviceAccess = FILE_READ_DATA | FILE_WRITE_DATA;

constexpr DWORD kIoctlEnergySettings          = 0x831020E8u;
constexpr DWORD kIoctlBatteryChargeMode       = 0x831020F8u;
constexpr DWORD kIoctlBatteryNightCharge      = 0x83102150u;
constexpr DWORD kIoctlEnergyKeyboard          = 0x83102144u;

constexpr DWORD kCmdSettingsRead = 0x2u;
constexpr DWORD kCmdFnLockOn     = 0xEu;
constexpr DWORD kCmdFnLockOff    = 0xFu;
constexpr DWORD kFnLockBit       = (1u << 10);

constexpr DWORD kCmdBatteryRead  = 0xFFu;
constexpr DWORD kCmdNightRead    = 0x11u;

constexpr DWORD kKbReadCapability = 0x1u;
constexpr DWORD kKbReadStatus     = 0x2u;
constexpr DWORD kKbWriteStatus    = 0x3u;
constexpr DWORD kKbValidMask      = 0x1u;
constexpr DWORD kKbLevelMask      = 0xFu;
constexpr DWORD kKbLevelShift     = 16u;

class CsGuard {
public:
    explicit CsGuard(CRITICAL_SECTION& cs) : cs_(cs) { EnterCriticalSection(&cs_); }
    ~CsGuard() { LeaveCriticalSection(&cs_); }
    CsGuard(const CsGuard&) = delete;
    CsGuard& operator=(const CsGuard&) = delete;
private:
    CRITICAL_SECTION& cs_;
};

void ReadBiosRegString(const wchar_t* valueName, wchar_t* outBuf, DWORD capChars) {
    if (!outBuf || capChars == 0) return;
    outBuf[0] = L'\0';
    DWORD bytes = capChars * sizeof(wchar_t);
    LSTATUS st = RegGetValueW(
        HKEY_LOCAL_MACHINE,
        L"HARDWARE\\DESCRIPTION\\System\\BIOS",
        valueName,
        RRF_RT_REG_SZ,
        nullptr,
        outBuf,
        &bytes);
    if (st != ERROR_SUCCESS) {
        outBuf[0] = L'\0';
    }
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

bool IsModernLegionMachineType(const wchar_t* productName) {
    static const wchar_t* const kInvertedTypes[] = {
        L"83F0", L"83F1", L"83M0", L"83NX", L"83N2", L"83LY", L"83DG", L"83EW", L"83EG", L"83JJ",
        L"82RC", L"82RB", L"82TB", L"83EF", L"82RE", L"82RD", L"83Q7", L"83Q6", L"83RW", L"83VK",
        L"83DH", L"83EX", L"82Y5", L"82Y9", L"82YA", L"83D6",
        L"83LT", L"83F3", L"83DF", L"83F2", L"83LU", L"82WM", L"83NN", L"82WK", L"82JQ",
        L"83KY", L"83FD", L"82UH", L"82TD", L"82N6", L"83V9",
        L"83RU", L"83F5", L"83DE", L"82WR", L"82WQ", L"82WS",
        L"83G0", L"83EY", L"83E1"
    };
    for (const wchar_t* t : kInvertedTypes) {
        if (ContainsInsensitive(productName, t)) {
            return true;
        }
    }
    return false;
}

double TicksToMs(LONGLONG ticks, LONGLONG freq) {
    return (static_cast<double>(ticks) * 1000.0) / static_cast<double>(freq);
}

uint32_t ByteSwap32(uint32_t x) {
    return ((x & 0x000000FFu) << 24) |
           ((x & 0x0000FF00u) << 8)  |
           ((x & 0x00FF0000u) >> 8)  |
           ((x & 0xFF000000u) >> 24);
}

} // namespace

MachineSummary DetectMachineSummary() {
    MachineSummary ms;
    ReadBiosRegString(L"SystemProductName", ms.productName, 64);
    ReadBiosRegString(L"SystemFamily", ms.family, 128);
    if (ms.family[0] == L'\0') {
        ReadBiosRegString(L"SystemVersion", ms.family, 128);
    }

    if (IsModernLegionMachineType(ms.productName)) {
        ms.series = MachineSeries::ModernLegion;
        ms.autoInverted = true;
    } else if (ContainsInsensitive(ms.family, L"LOQ") || ContainsInsensitive(ms.productName, L"LOQ")) {
        ms.series = MachineSeries::LOQ;
        ms.autoInverted = false;
    } else if (ContainsInsensitive(ms.family, L"ThinkBook") || ContainsInsensitive(ms.productName, L"ThinkBook")) {
        ms.series = MachineSeries::ThinkBook;
        ms.autoInverted = false;
    } else if (ContainsInsensitive(ms.family, L"YOGA") || ContainsInsensitive(ms.productName, L"YOGA")) {
        ms.series = MachineSeries::Yoga;
        ms.autoInverted = false;
    } else if (ContainsInsensitive(ms.family, L"IdeaPad") || ContainsInsensitive(ms.productName, L"IdeaPad")) {
        ms.series = MachineSeries::IdeaPad;
        ms.autoInverted = false;
    } else if (ContainsInsensitive(ms.family, L"Legion") || ContainsInsensitive(ms.productName, L"Legion")) {
        ms.series = MachineSeries::LegacyLegion;
        ms.autoInverted = false;
    } else {
        ms.series = MachineSeries::Unknown;
        ms.autoInverted = false;
    }
    return ms;
}

EnergyDriverClient::EnergyDriverClient() {
    InitializeCriticalSection(&lock_);
}

EnergyDriverClient::~EnergyDriverClient() {
    Close();
    DeleteCriticalSection(&lock_);
}

void EnergyDriverClient::SetInverted(bool inverted) {
    CsGuard g(lock_);
    inverted_ = inverted;
}

bool EnergyDriverClient::IsInverted() const {
    return inverted_;
}

HANDLE EnergyDriverClient::OpenRawHandle(DWORD* outErr) {
    HANDLE h = CreateFileW(
        kEnergyDevicePath,
        kDeviceAccess,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (outErr) *outErr = GetLastError();
    } else if (outErr) {
        *outErr = ERROR_SUCCESS;
    }
    return h;
}

bool EnergyDriverClient::Open(DWORD* outErr) {
    CsGuard g(lock_);
    return OpenLocked(outErr);
}

void EnergyDriverClient::Close() {
    CsGuard g(lock_);
    CloseLocked();
}

bool EnergyDriverClient::IsConnected() const {
    return handle_ != INVALID_HANDLE_VALUE;
}

bool EnergyDriverClient::OpenLocked(DWORD* outErr) {
    CloseLocked();
    HANDLE h = OpenRawHandle(outErr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    handle_ = h;
    return true;
}

void EnergyDriverClient::CloseLocked() {
    if (handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }
}

bool EnergyDriverClient::SendIoctlLocked(DWORD ioctl, DWORD inVal, DWORD& outVal, DWORD& outErr) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (handle_ == INVALID_HANDLE_VALUE) {
            if (!OpenLocked(&outErr)) {
                return false;
            }
        }

        DWORD bytesReturned = 0;
        outVal = 0;
        if (DeviceIoControl(
                handle_,
                ioctl,
                &inVal,
                sizeof(inVal),
                &outVal,
                sizeof(outVal),
                &bytesReturned,
                nullptr)) {
            outErr = ERROR_SUCCESS;
            return true;
        }

        outErr = GetLastError();
        CloseLocked();
    }
    return false;
}

bool EnergyDriverClient::SendIoctl(DWORD ioctl, DWORD inVal, DWORD& outVal, DWORD* outErr) {
    CsGuard g(lock_);
    DWORD err = ERROR_SUCCESS;
    bool ok = SendIoctlLocked(ioctl, inVal, outVal, err);
    if (outErr) *outErr = err;
    return ok;
}

bool EnergyDriverClient::GetFnLockState(bool& outIsOn, DWORD* outErr) {
    CsGuard g(lock_);
    DWORD outVal = 0;
    DWORD err = ERROR_SUCCESS;
    if (!SendIoctlLocked(kIoctlEnergySettings, kCmdSettingsRead, outVal, err)) {
        if (outErr) *outErr = err;
        return false;
    }

    bool hwOn = (outVal & kFnLockBit) != 0;
    outIsOn = inverted_ ? !hwOn : hwOn;
    if (outErr) *outErr = ERROR_SUCCESS;
    return true;
}

bool EnergyDriverClient::SetFnLockState(bool on, DWORD* outErr) {
    CsGuard g(lock_);
    bool hwOn = inverted_ ? !on : on;
    DWORD cmd = hwOn ? kCmdFnLockOn : kCmdFnLockOff;
    DWORD outVal = 0;
    DWORD err = ERROR_SUCCESS;
    bool ok = SendIoctlLocked(kIoctlEnergySettings, cmd, outVal, err);
    if (outErr) *outErr = err;
    return ok;
}

bool EnergyDriverClient::GetBatteryMode(BatteryModeState& outState, DWORD* outErr) {
    CsGuard g(lock_);
    DWORD outVal = 0;
    DWORD err = ERROR_SUCCESS;
    if (!SendIoctlLocked(kIoctlBatteryChargeMode, kCmdBatteryRead, outVal, err)) {
        if (outErr) *outErr = err;
        return false;
    }

    if ((outVal & 0x20u) != 0) {
        outState = BatteryModeState::Conservation;
    } else if ((outVal & 0x04u) != 0) {
        outState = BatteryModeState::RapidCharge;
    } else {
        outState = BatteryModeState::Normal;
    }
    if (outErr) *outErr = ERROR_SUCCESS;
    return true;
}

bool EnergyDriverClient::SetBatteryMode(BatteryModeState state, DWORD* outErr) {
    DWORD code1 = 0;
    DWORD code2 = 0;
    switch (state) {
        case BatteryModeState::Conservation: code1 = 0x08u; code2 = 0x03u; break;
        case BatteryModeState::Normal:       code1 = 0x05u; code2 = 0x08u; break;
        case BatteryModeState::RapidCharge:  code1 = 0x05u; code2 = 0x07u; break;
        default: return false;
    }

    CsGuard g(lock_);
    DWORD outVal = 0;
    DWORD err = ERROR_SUCCESS;
    if (!SendIoctlLocked(kIoctlBatteryChargeMode, code1, outVal, err) ||
        !SendIoctlLocked(kIoctlBatteryChargeMode, code2, outVal, err)) {
        if (outErr) *outErr = err;
        return false;
    }
    if (outErr) *outErr = ERROR_SUCCESS;
    return true;
}

bool EnergyDriverClient::GetNightCharge(bool& outOn, DWORD* outErr) {
    CsGuard g(lock_);
    DWORD outVal = 0;
    DWORD err = ERROR_SUCCESS;
    if (!SendIoctlLocked(kIoctlBatteryNightCharge, kCmdNightRead, outVal, err)) {
        if (outErr) *outErr = err;
        return false;
    }

    // Bit 0 indicates hardware support for night charge; bit 4 indicates state.
    if ((outVal & 0x1u) == 0) {
        if (outErr) *outErr = ERROR_NOT_SUPPORTED;
        return false;
    }

    outOn = (outVal & (1u << 4)) != 0;
    if (outErr) *outErr = ERROR_SUCCESS;
    return true;
}

bool EnergyDriverClient::SetNightCharge(bool on, DWORD* outErr) {
    CsGuard g(lock_);
    DWORD cmd = on ? 0x80000012u : 0x12u;
    DWORD outVal = 0;
    DWORD err = ERROR_SUCCESS;
    bool ok = SendIoctlLocked(kIoctlBatteryNightCharge, cmd, outVal, err);
    if (outErr) *outErr = err;
    return ok;
}

bool EnergyDriverClient::GetAlwaysOnUsb(AlwaysOnUsbState& outState, DWORD* outErr) {
    CsGuard g(lock_);
    DWORD outVal = 0;
    DWORD err = ERROR_SUCCESS;
    if (!SendIoctlLocked(kIoctlEnergySettings, kCmdSettingsRead, outVal, err)) {
        if (outErr) *outErr = err;
        return false;
    }

    uint32_t rev = ByteSwap32(outVal);
    if (rev & (1u << 31)) {
        outState = (rev & (1u << 23)) ? AlwaysOnUsbState::OnAlways : AlwaysOnUsbState::OnWhenSleeping;
    } else {
        outState = AlwaysOnUsbState::Off;
    }
    if (outErr) *outErr = ERROR_SUCCESS;
    return true;
}

bool EnergyDriverClient::SetAlwaysOnUsb(AlwaysOnUsbState state, DWORD* outErr) {
    DWORD code1 = 0;
    DWORD code2 = 0;
    switch (state) {
        case AlwaysOnUsbState::Off:            code1 = 0xBu; code2 = 0x12u; break;
        case AlwaysOnUsbState::OnWhenSleeping: code1 = 0xAu; code2 = 0x12u; break;
        case AlwaysOnUsbState::OnAlways:       code1 = 0xAu; code2 = 0x13u; break;
        default: return false;
    }

    CsGuard g(lock_);
    DWORD outVal = 0;
    DWORD err = ERROR_SUCCESS;
    if (!SendIoctlLocked(kIoctlEnergySettings, code1, outVal, err) ||
        !SendIoctlLocked(kIoctlEnergySettings, code2, outVal, err)) {
        if (outErr) *outErr = err;
        return false;
    }
    if (outErr) *outErr = ERROR_SUCCESS;
    return true;
}

DriverBenchmarkResult EnergyDriverClient::RunBenchmark(int iterations) {
    DriverBenchmarkResult res;
    if (iterations < 1) iterations = 1;
    res.iterations = iterations;

    CsGuard g(lock_);

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);

    DWORD err = ERROR_SUCCESS;
    DWORD outVal = 0;
    if (!SendIoctlLocked(kIoctlEnergySettings, kCmdSettingsRead, outVal, err)) {
        res.ok = false;
        res.lastError = err;
        return res;
    }

    bool initialHwOn = (outVal & kFnLockBit) != 0;
    res.initialState = inverted_ ? !initialHwOn : initialHwOn;

    double readSum = 0.0;
    res.readMinMs = 1e9;
    res.readMaxMs = 0.0;

    for (int i = 0; i < iterations; ++i) {
        LARGE_INTEGER t0{}, t1{};
        QueryPerformanceCounter(&t0);
        if (!SendIoctlLocked(kIoctlEnergySettings, kCmdSettingsRead, outVal, err)) {
            res.ok = false;
            res.lastError = err;
            return res;
        }
        QueryPerformanceCounter(&t1);
        double ms = TicksToMs(t1.QuadPart - t0.QuadPart, freq.QuadPart);
        readSum += ms;
        if (ms < res.readMinMs) res.readMinMs = ms;
        if (ms > res.readMaxMs) res.readMaxMs = ms;
    }
    res.readAvgMs = readSum / iterations;

    double writeSum = 0.0;
    res.writeMinMs = 1e9;
    res.writeMaxMs = 0.0;
    bool targetHw = initialHwOn;

    for (int i = 0; i < iterations; ++i) {
        targetHw = !targetHw;
        DWORD cmd = targetHw ? kCmdFnLockOn : kCmdFnLockOff;

        LARGE_INTEGER t0{}, t1{};
        QueryPerformanceCounter(&t0);
        if (!SendIoctlLocked(kIoctlEnergySettings, cmd, outVal, err)) {
            SendIoctlLocked(kIoctlEnergySettings, initialHwOn ? kCmdFnLockOn : kCmdFnLockOff, outVal, err);
            res.ok = false;
            res.lastError = err;
            return res;
        }
        QueryPerformanceCounter(&t1);
        double ms = TicksToMs(t1.QuadPart - t0.QuadPart, freq.QuadPart);
        writeSum += ms;
        if (ms < res.writeMinMs) res.writeMinMs = ms;
        if (ms > res.writeMaxMs) res.writeMaxMs = ms;
    }

    if (targetHw != initialHwOn) {
        SendIoctlLocked(kIoctlEnergySettings, initialHwOn ? kCmdFnLockOn : kCmdFnLockOff, outVal, err);
    }

    res.writeAvgMs = writeSum / iterations;
    res.ok = true;
    res.lastError = ERROR_SUCCESS;
    return res;
}

bool EnergyDriverClient::GetWhiteBacklightMaxLevel(int& outMaxLevel, DWORD* outErr) {
    outMaxLevel = 0;
    CsGuard g(lock_);
    DWORD cap = 0;
    DWORD err = ERROR_SUCCESS;
    if (!SendIoctlLocked(kIoctlEnergyKeyboard, kKbReadCapability, cap, err)) {
        if (outErr) *outErr = err;
        return false;
    }
    if ((cap & kKbValidMask) != kKbValidMask) {
        if (outErr) *outErr = ERROR_NOT_SUPPORTED;
        return false;
    }
    int maxLevel = static_cast<int>(cap >> 1);
    if (maxLevel < 1) {
        if (outErr) *outErr = ERROR_NOT_SUPPORTED;
        return false;
    }
    outMaxLevel = maxLevel;
    if (outErr) *outErr = ERROR_SUCCESS;
    return true;
}

bool EnergyDriverClient::GetWhiteBacklightLevel(int& outLevel, DWORD* outErr) {
    outLevel = 0;
    CsGuard g(lock_);
    DWORD cap = 0;
    DWORD err = ERROR_SUCCESS;
    if (!SendIoctlLocked(kIoctlEnergyKeyboard, kKbReadCapability, cap, err)) {
        if (outErr) *outErr = err;
        return false;
    }
    if ((cap & kKbValidMask) != kKbValidMask) {
        if (outErr) *outErr = ERROR_NOT_SUPPORTED;
        return false;
    }
    DWORD guard = (cap & ~kKbValidMask) << 3;
    DWORD state = 0;
    if (!SendIoctlLocked(kIoctlEnergyKeyboard, guard | kKbReadStatus, state, err)) {
        if (outErr) *outErr = err;
        return false;
    }
    if ((state & kKbValidMask) != kKbValidMask) {
        if (outErr) *outErr = ERROR_INVALID_DATA;
        return false;
    }
    outLevel = static_cast<int>((state & kKbLevelMask) >> 1);
    if (outErr) *outErr = ERROR_SUCCESS;
    return true;
}

bool EnergyDriverClient::SetWhiteBacklightLevel(int level, DWORD* outErr) {
    if (level < 0) {
        if (outErr) *outErr = ERROR_INVALID_PARAMETER;
        return false;
    }
    CsGuard g(lock_);
    DWORD cap = 0;
    DWORD err = ERROR_SUCCESS;
    if (!SendIoctlLocked(kIoctlEnergyKeyboard, kKbReadCapability, cap, err)) {
        if (outErr) *outErr = err;
        return false;
    }
    if ((cap & kKbValidMask) != kKbValidMask) {
        if (outErr) *outErr = ERROR_NOT_SUPPORTED;
        return false;
    }
    if (static_cast<DWORD>(level) > (cap >> 1)) {
        if (outErr) *outErr = ERROR_INVALID_PARAMETER;
        return false;
    }
    DWORD guard = (cap & ~kKbValidMask) << 3;
    DWORD cmd = guard | (static_cast<DWORD>(level) << kKbLevelShift) | kKbWriteStatus;
    DWORD outVal = 0;
    bool ok = SendIoctlLocked(kIoctlEnergyKeyboard, cmd, outVal, err);
    if (outErr) *outErr = err;
    return ok;
}
