#include "keyboard_rgb_hid.h"

#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <cstring>

namespace {

constexpr USHORT kLenovoVendorId = 0x048Du;
constexpr USHORT k4ZonePidMask   = 0xFF00u;
constexpr USHORT k4ZonePidPrefix = 0xC900u;

constexpr USHORT k4ZoneFeatureLen   = 0x0021u; // 33 bytes
constexpr USHORT kSpectrumFeatureLen = 0x03C0u; // 960 bytes

// Upstream LENOVO_SPECTRUM_OPERATION_TYPE (LenovoLegionToolkit.Lib/Native.cs)
constexpr uint8_t kSpecOpProfileChange = 0xC8u;
constexpr uint8_t kSpecOpProfile       = 0xCAu;
constexpr uint8_t kSpecOpGetBrightness = 0xCDu;
constexpr uint8_t kSpecOpBrightness    = 0xCEu;
constexpr uint8_t kSpecOpGetLogoStatus = 0xA5u;
constexpr uint8_t kSpecOpLogoStatus    = 0xA6u;

int ClampInt(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

HANDLE FindHidDevice(USHORT requiredFeatureLen, bool require4ZonePid) {
    GUID hidGuid{};
    HidD_GetHidGuid(&hidGuid);

    HDEVINFO hDevInfo = SetupDiGetClassDevsW(
        &hidGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (hDevInfo == INVALID_HANDLE_VALUE) {
        return INVALID_HANDLE_VALUE;
    }

    HANDLE found = INVALID_HANDLE_VALUE;
    SP_DEVICE_INTERFACE_DATA ifData{};
    ifData.cbSize = sizeof(ifData);

    for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(hDevInfo, nullptr, &hidGuid, idx, &ifData); ++idx) {
        DWORD reqSize = 0;
        SetupDiGetDeviceInterfaceDetailW(hDevInfo, &ifData, nullptr, 0, &reqSize, nullptr);
        if (reqSize == 0 || reqSize > 4096) {
            continue;
        }

        uint8_t detailBuf[4096] = {};
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detailBuf);
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        if (!SetupDiGetDeviceInterfaceDetailW(hDevInfo, &ifData, detail, reqSize, nullptr, nullptr)) {
            continue;
        }

        HANDLE h = CreateFileW(
            detail->DevicePath,
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            continue;
        }

        HIDD_ATTRIBUTES attrs{};
        attrs.Size = sizeof(attrs);
        bool match = false;
        if (HidD_GetAttributes(h, &attrs) && attrs.VendorID == kLenovoVendorId) {
            bool pidOk = !require4ZonePid || ((attrs.ProductID & k4ZonePidMask) == k4ZonePidPrefix);
            if (pidOk) {
                PHIDP_PREPARSED_DATA preparsed = nullptr;
                if (HidD_GetPreparsedData(h, &preparsed) && preparsed) {
                    HIDP_CAPS caps{};
                    if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS) {
                        if (caps.FeatureReportByteLength == requiredFeatureLen) {
                            match = true;
                        }
                    }
                    HidD_FreePreparsedData(preparsed);
                }
            }
        }

        if (match) {
            found = h;
            break;
        }
        CloseHandle(h);
    }

    SetupDiDestroyDeviceInfoList(hDevInfo);
    return found;
}

bool SpectrumSetByte(HANDLE h, uint8_t op, uint8_t value) {
    if (h == INVALID_HANDLE_VALUE) return false;
    uint8_t buf[kSpectrumFeatureLen] = {};
    buf[0] = 0x07u;
    buf[1] = op;
    buf[2] = 0xC0u;
    buf[3] = 0x03u;
    buf[4] = value;
    return HidD_SetFeature(h, buf, sizeof(buf)) != FALSE;
}

bool SpectrumGetByte(HANDLE h, uint8_t op, uint8_t& outValue) {
    if (h == INVALID_HANDLE_VALUE) return false;
    uint8_t req[kSpectrumFeatureLen] = {};
    req[0] = 0x07u;
    req[1] = op;
    req[2] = 0xC0u;
    req[3] = 0x03u;
    if (!HidD_SetFeature(h, req, sizeof(req))) {
        return false;
    }

    uint8_t resp[kSpectrumFeatureLen] = {};
    resp[0] = 0x07u;
    if (!HidD_GetFeature(h, resp, sizeof(resp))) {
        return false;
    }
    outValue = resp[4];
    return true;
}

} // namespace

void KeyboardRgbHid::EnsureLock() {
    if (!lockInit_) {
        InitializeCriticalSection(&lock_);
        lockInit_ = true;
    }
}

KeyboardRgbHid::~KeyboardRgbHid() {
    Close();
    if (lockInit_) {
        DeleteCriticalSection(&lock_);
        lockInit_ = false;
    }
}

bool KeyboardRgbHid::Open(bool forceRefresh) {
    EnsureLock();
    EnterCriticalSection(&lock_);
    if (h4zone_ != INVALID_HANDLE_VALUE) {
        if (!forceRefresh) {
            LeaveCriticalSection(&lock_);
            return true;
        }
        CloseHandle(h4zone_);
        h4zone_ = INVALID_HANDLE_VALUE;
        haveLast_ = false;
    }

    h4zone_ = FindHidDevice(k4ZoneFeatureLen, true);
    bool ok = (h4zone_ != INVALID_HANDLE_VALUE);
    LeaveCriticalSection(&lock_);
    return ok;
}

void KeyboardRgbHid::Close() {
    EnsureLock();
    EnterCriticalSection(&lock_);
    if (h4zone_ != INVALID_HANDLE_VALUE) {
        CloseHandle(h4zone_);
        h4zone_ = INVALID_HANDLE_VALUE;
    }
    if (hSpectrum_ != INVALID_HANDLE_VALUE) {
        CloseHandle(hSpectrum_);
        hSpectrum_ = INVALID_HANDLE_VALUE;
    }
    haveLast_ = false;
    LeaveCriticalSection(&lock_);
}

bool KeyboardRgbHid::Is4ZoneAvailable() {
    EnsureLock();
    EnterCriticalSection(&lock_);
    if (h4zone_ != INVALID_HANDLE_VALUE) {
        LeaveCriticalSection(&lock_);
        return true;
    }
    LeaveCriticalSection(&lock_);

    HANDLE h = FindHidDevice(k4ZoneFeatureLen, true);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        return true;
    }
    return false;
}

bool KeyboardRgbHid::SendHardware(RgbHwEffect effect, int speed, int brightness, const uint32_t zones[4]) {
    LenovoRgbKeyboardState pkt{};
    pkt.header[0] = 0xCCu;
    pkt.header[1] = 0x16u;

    if (effect == RgbHwEffect::Off || brightness <= 0) {
        pkt.effect = 0;
        pkt.speed = 0;
        pkt.brightness = 0;
    } else {
        // Upstream RGBKeyboardBacklightController.Convert mapping:
        // zones default to 0xFF and are populated only for Static and Breath.
        std::memset(pkt.zone1, 0xFF, 3);
        std::memset(pkt.zone2, 0xFF, 3);
        std::memset(pkt.zone3, 0xFF, 3);
        std::memset(pkt.zone4, 0xFF, 3);

        switch (effect) {
            case RgbHwEffect::Static:  pkt.effect = 1; break;
            case RgbHwEffect::Breath:  pkt.effect = 3; break;
            case RgbHwEffect::WaveLtr: pkt.effect = 4; pkt.waveLtr = 1; break;
            case RgbHwEffect::WaveRtl: pkt.effect = 4; pkt.waveRtl = 1; break;
            case RgbHwEffect::Smooth:  pkt.effect = 6; break;
            case RgbHwEffect::Off:     pkt.effect = 0; break;
        }

        pkt.brightness = static_cast<uint8_t>(ClampInt(brightness, 0, 2));

        if (effect != RgbHwEffect::Static) {
            pkt.speed = static_cast<uint8_t>(ClampInt(speed, 1, 4));
        } else {
            pkt.speed = 0;
        }

        if ((effect == RgbHwEffect::Static || effect == RgbHwEffect::Breath) && zones != nullptr) {
            uint8_t* dst[4] = { pkt.zone1, pkt.zone2, pkt.zone3, pkt.zone4 };
            for (int i = 0; i < 4; ++i) {
                dst[i][0] = static_cast<uint8_t>((zones[i] >> 16) & 0xFFu);
                dst[i][1] = static_cast<uint8_t>((zones[i] >> 8) & 0xFFu);
                dst[i][2] = static_cast<uint8_t>(zones[i] & 0xFFu);
            }
        }
    }

    EnsureLock();
    EnterCriticalSection(&lock_);
    if (h4zone_ == INVALID_HANDLE_VALUE) {
        h4zone_ = FindHidDevice(k4ZoneFeatureLen, true);
    }
    if (h4zone_ == INVALID_HANDLE_VALUE) {
        LeaveCriticalSection(&lock_);
        return false;
    }

    BOOL ok = HidD_SetFeature(h4zone_, &pkt, sizeof(pkt));
    if (!ok) {
        CloseHandle(h4zone_);
        h4zone_ = FindHidDevice(k4ZoneFeatureLen, true);
        if (h4zone_ != INVALID_HANDLE_VALUE) {
            ok = HidD_SetFeature(h4zone_, &pkt, sizeof(pkt));
        }
    }

    if (ok) {
        std::memcpy(last_, &pkt, sizeof(pkt));
        haveLast_ = true;
    }
    LeaveCriticalSection(&lock_);
    return ok != FALSE;
}

bool KeyboardRgbHid::SendStaticFrame(const uint8_t rgb12[12], int brightness) {
    if (!rgb12) {
        return false;
    }

    LenovoRgbKeyboardState pkt{};
    pkt.header[0] = 0xCCu;
    pkt.header[1] = 0x16u;
    pkt.effect = 1; // Static
    pkt.speed = 0;
    pkt.brightness = static_cast<uint8_t>(ClampInt(brightness, 0, 2));
    std::memcpy(pkt.zone1, rgb12 + 0, 3);
    std::memcpy(pkt.zone2, rgb12 + 3, 3);
    std::memcpy(pkt.zone3, rgb12 + 6, 3);
    std::memcpy(pkt.zone4, rgb12 + 9, 3);

    EnsureLock();
    EnterCriticalSection(&lock_);
    if (haveLast_ && std::memcmp(last_, &pkt, sizeof(pkt)) == 0) {
        LeaveCriticalSection(&lock_);
        return true;
    }

    if (h4zone_ == INVALID_HANDLE_VALUE) {
        h4zone_ = FindHidDevice(k4ZoneFeatureLen, true);
    }
    if (h4zone_ == INVALID_HANDLE_VALUE) {
        LeaveCriticalSection(&lock_);
        return false;
    }

    BOOL ok = HidD_SetFeature(h4zone_, &pkt, sizeof(pkt));
    if (!ok) {
        CloseHandle(h4zone_);
        h4zone_ = FindHidDevice(k4ZoneFeatureLen, true);
        if (h4zone_ != INVALID_HANDLE_VALUE) {
            ok = HidD_SetFeature(h4zone_, &pkt, sizeof(pkt));
        }
    }

    if (ok) {
        std::memcpy(last_, &pkt, sizeof(pkt));
        haveLast_ = true;
    }
    LeaveCriticalSection(&lock_);
    return ok != FALSE;
}

void KeyboardRgbHid::ResetDedupe() {
    EnsureLock();
    EnterCriticalSection(&lock_);
    haveLast_ = false;
    LeaveCriticalSection(&lock_);
}

bool KeyboardRgbHid::OpenSpectrum(bool forceRefresh) {
    EnsureLock();
    EnterCriticalSection(&lock_);
    if (hSpectrum_ != INVALID_HANDLE_VALUE) {
        if (!forceRefresh) {
            LeaveCriticalSection(&lock_);
            return true;
        }
        CloseHandle(hSpectrum_);
        hSpectrum_ = INVALID_HANDLE_VALUE;
    }

    hSpectrum_ = FindHidDevice(kSpectrumFeatureLen, false);
    bool ok = (hSpectrum_ != INVALID_HANDLE_VALUE);
    LeaveCriticalSection(&lock_);
    return ok;
}

bool KeyboardRgbHid::SpectrumGetBrightness(int& out) {
    out = 0;
    EnsureLock();
    EnterCriticalSection(&lock_);
    if (hSpectrum_ == INVALID_HANDLE_VALUE) {
        hSpectrum_ = FindHidDevice(kSpectrumFeatureLen, false);
    }
    uint8_t val = 0;
    bool ok = SpectrumGetByte(hSpectrum_, kSpecOpGetBrightness, val);
    LeaveCriticalSection(&lock_);
    if (ok) {
        out = ClampInt(static_cast<int>(val), 0, 9);
    }
    return ok;
}

bool KeyboardRgbHid::SpectrumSetBrightness(int v) {
    EnsureLock();
    EnterCriticalSection(&lock_);
    if (hSpectrum_ == INVALID_HANDLE_VALUE) {
        hSpectrum_ = FindHidDevice(kSpectrumFeatureLen, false);
    }
    bool ok = SpectrumSetByte(hSpectrum_, kSpecOpBrightness, static_cast<uint8_t>(ClampInt(v, 0, 9)));
    LeaveCriticalSection(&lock_);
    return ok;
}

bool KeyboardRgbHid::SpectrumGetProfile(int& out) {
    out = 1;
    EnsureLock();
    EnterCriticalSection(&lock_);
    if (hSpectrum_ == INVALID_HANDLE_VALUE) {
        hSpectrum_ = FindHidDevice(kSpectrumFeatureLen, false);
    }
    uint8_t val = 1;
    bool ok = SpectrumGetByte(hSpectrum_, kSpecOpProfile, val);
    LeaveCriticalSection(&lock_);
    if (ok) {
        out = ClampInt(static_cast<int>(val), 1, 6);
    }
    return ok;
}

bool KeyboardRgbHid::SpectrumSetProfile(int v) {
    EnsureLock();
    EnterCriticalSection(&lock_);
    if (hSpectrum_ == INVALID_HANDLE_VALUE) {
        hSpectrum_ = FindHidDevice(kSpectrumFeatureLen, false);
    }
    bool ok = SpectrumSetByte(hSpectrum_, kSpecOpProfileChange, static_cast<uint8_t>(ClampInt(v, 1, 6)));
    LeaveCriticalSection(&lock_);
    return ok;
}

bool KeyboardRgbHid::SpectrumGetLogo(bool& on) {
    on = false;
    EnsureLock();
    EnterCriticalSection(&lock_);
    if (hSpectrum_ == INVALID_HANDLE_VALUE) {
        hSpectrum_ = FindHidDevice(kSpectrumFeatureLen, false);
    }
    uint8_t val = 0;
    bool ok = SpectrumGetByte(hSpectrum_, kSpecOpGetLogoStatus, val);
    LeaveCriticalSection(&lock_);
    if (ok) {
        on = (val == 1);
    }
    return ok;
}

bool KeyboardRgbHid::SpectrumSetLogo(bool on) {
    EnsureLock();
    EnterCriticalSection(&lock_);
    if (hSpectrum_ == INVALID_HANDLE_VALUE) {
        hSpectrum_ = FindHidDevice(kSpectrumFeatureLen, false);
    }
    bool ok = SpectrumSetByte(hSpectrum_, kSpecOpLogoStatus, on ? 1u : 0u);
    LeaveCriticalSection(&lock_);
    return ok;
}
