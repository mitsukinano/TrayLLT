#pragma once

#include "config.h"
#include "keyboard_rgb_hid.h"

#include <windows.h>
#include <atomic>
#include <cstdint>

// Software streaming engine for the 9 experimental 4JX/L5P-Keyboard-RGB effects.
// One worker thread, paced at Target FPS, HID frame dedupe, <5 ms stop/join.
// Temperature is driven by lightweight WMI thermal sensors (no Vantage or NVAPI dependency).

struct KeyTap {
    std::atomic<ULONGLONG> lastKeyTickMs{0};
    std::atomic<uint8_t>   zoneDownMask{0};
    std::atomic<uint32_t>  zoneHitCounter[4] = {};
    void OnKey(DWORD vkCode, DWORD flags, bool isDown);
};
KeyTap& GetKeyTap();

enum class StreamPauseReason : uint8_t {
    None        = 0,
    Battery     = 1,
    Sleep       = 2,
    DisplayOff  = 4,
    SessionLock = 8,
};

struct StreamerStatus {
    bool running = false;
    bool pausedOnBattery = false;
    bool pausedOther = false;
    int  actualFps = 0;
    KbEffect effect = KbEffect::Static;
};

class RgbEffectStreamer {
public:
    explicit RgbEffectStreamer(KeyboardRgbHid& hid);
    ~RgbEffectStreamer();

    RgbEffectStreamer(const RgbEffectStreamer&) = delete;
    RgbEffectStreamer& operator=(const RgbEffectStreamer&) = delete;

    bool Start(const KeyboardPresetData& preset, int brightnessHw, bool acOnline);
    void Stop();
    bool IsRunning() const { return running_.load(std::memory_order_acquire); }
    StreamerStatus Status() const;

    void SetAcOnline(bool online);
    void SetPauseReason(StreamPauseReason r, bool set);
    void SetRestoreCallback(void (*cb)(void*), void* user) {
        restoreCb_ = cb;
        restoreUser_ = user;
    }

private:
    static DWORD WINAPI ThreadProc(LPVOID p);
    void Loop();
    bool ShouldPause() const;

    KeyboardRgbHid& hid_;
    HANDLE thread_ = nullptr;
    HANDLE stopEvent_ = nullptr;
    HANDLE wakeEvent_ = nullptr;
    std::atomic<bool> running_{false};
    std::atomic<bool> ac_{true};
    std::atomic<uint8_t> pauseMask_{0};
    std::atomic<int> fps_{0};
    KeyboardPresetData preset_{};
    int brightness_ = 2;
    void (*restoreCb_)(void*) = nullptr;
    void* restoreUser_ = nullptr;
};
