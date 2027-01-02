#pragma once
#include <windows.h>
#include <cstdint>

// Raw HID transport for Lenovo keyboard lighting (VID 0x048D).
//  4-Zone RGB: (PID & 0xFF00) == 0xC900, FeatureReportByteLength == 0x21 (33).
//  Spectrum  : FeatureReportByteLength == 0x03C0 (960).

#pragma pack(push, 1)
struct LenovoRgbKeyboardState {
    uint8_t header[2];   // { 0xCC, 0x16 }
    uint8_t effect;      // 0 Off, 1 Static, 3 Breath, 4 Wave, 6 Smooth
    uint8_t speed;       // 1..4 (0 when Static)
    uint8_t brightness;  // 0 Off, 1 Low, 2 High
    uint8_t zone1[3];
    uint8_t zone2[3];
    uint8_t zone3[3];
    uint8_t zone4[3];
    uint8_t padding;     // 0
    uint8_t waveLtr;     // 1 when Wave Left->Right
    uint8_t waveRtl;     // 1 when Wave Right->Left
    uint8_t unused[13];
};
#pragma pack(pop)
static_assert(sizeof(LenovoRgbKeyboardState) == 33, "RGB packet must be 33 bytes");

enum class RgbHwEffect : int { Off = 0, Static, Breath, Smooth, WaveLtr, WaveRtl };

class KeyboardRgbHid {
public:
    KeyboardRgbHid() = default;
    ~KeyboardRgbHid();
    KeyboardRgbHid(const KeyboardRgbHid&) = delete;
    KeyboardRgbHid& operator=(const KeyboardRgbHid&) = delete;

    bool Open(bool forceRefresh = false);  // finds 4-zone device
    void Close();
    bool IsOpen() const { return h4zone_ != INVALID_HANDLE_VALUE; }
    bool Is4ZoneAvailable();               // probe without keeping handle

    // Hardware effect; colors are 0xRRGGBB x4. brightness: 0 off, 1 low, 2 high. speed 1..4.
    bool SendHardware(RgbHwEffect effect, int speed, int brightness, const uint32_t zones[4]);
    // Raw software frame: Static effect with 4 zone colors (used by the streamer). Thread-safe. Dedupes identical frames.
    bool SendStaticFrame(const uint8_t rgb12[12], int brightness);
    void ResetDedupe();

    // Spectrum basic
    bool OpenSpectrum(bool forceRefresh = false);
    bool IsSpectrumAvailable() const { return hSpectrum_ != INVALID_HANDLE_VALUE; }
    bool SpectrumGetBrightness(int& out);   // 0..9
    bool SpectrumSetBrightness(int v);
    bool SpectrumGetProfile(int& out);
    bool SpectrumSetProfile(int v);         // 1..6
    bool SpectrumGetLogo(bool& on);
    bool SpectrumSetLogo(bool on);

private:
    HANDLE h4zone_ = INVALID_HANDLE_VALUE;
    HANDLE hSpectrum_ = INVALID_HANDLE_VALUE;
    CRITICAL_SECTION lock_{};
    bool lockInit_ = false;
    uint8_t last_[33] = {};
    bool haveLast_ = false;
    void EnsureLock();
};
