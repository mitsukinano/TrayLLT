#include "listeners.h"

namespace {

constexpr DWORD kIoctlKeyWaitHandle = 0x831020D8u;
constexpr DWORD kIoctlKeyValue      = 0x831020CCu;

bool BindDriverWaitEvent(HANDLE hDriver, HANDLE hEvent) {
    uint64_t buf[2] = { static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hEvent)), 0 };
    DWORD bytesReturned = 0;
    return DeviceIoControl(
        hDriver,
        kIoctlKeyWaitHandle,
        buf,
        sizeof(buf),
        nullptr,
        0,
        &bytesReturned,
        nullptr) != FALSE;
}

bool ReadDriverKeyValue(HANDLE hDriver, uint32_t& outVal) {
    uint32_t inBuf = 0;
    uint32_t outBuf = 0;
    DWORD bytesReturned = 0;
    if (!DeviceIoControl(
            hDriver,
            kIoctlKeyValue,
            &inBuf,
            sizeof(inBuf),
            &outBuf,
            sizeof(outBuf),
            &bytesReturned,
            nullptr)) {
        return false;
    }
    outVal = outBuf;
    return true;
}

} // namespace

HardwareListeners::HardwareListeners(WmiClient& wmi)
    : wmi_(wmi) {}

HardwareListeners::~HardwareListeners() {
    Stop();
}

void HardwareListeners::Start(HWND notifyHwnd, bool listenForDriverKeys) {
    if (running_.load(std::memory_order_relaxed)) return;

    hwnd_ = notifyHwnd;
    // The EnergyDrv key wait handle competes with Lenovo Hotkeys for Fn+Q.
    // ITS reports mode changes via the slider watcher, including after resume.
    if (!listenForDriverKeys) {
        running_.store(true, std::memory_order_release);
        StartWmiSubscriptions();
        return;
    }

    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    resumeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!stopEvent_ || !resumeEvent_) {
        if (stopEvent_) { CloseHandle(stopEvent_); stopEvent_ = nullptr; }
        if (resumeEvent_) { CloseHandle(resumeEvent_); resumeEvent_ = nullptr; }
        return;
    }

    running_.store(true, std::memory_order_release);
    driverThread_ = CreateThread(nullptr, 0, &HardwareListeners::DriverKeyThreadProc, this, 0, nullptr);
    StartWmiSubscriptions();
}

void HardwareListeners::Stop() {
    if (!running_.exchange(false, std::memory_order_acq_rel)) {
        StopWmiSubscriptions();
        return;
    }

    if (stopEvent_) {
        SetEvent(stopEvent_);
    }

    if (driverThread_) {
        WaitForSingleObject(driverThread_, 3000);
        CloseHandle(driverThread_);
        driverThread_ = nullptr;
    }

    if (stopEvent_) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
    if (resumeEvent_) {
        CloseHandle(resumeEvent_);
        resumeEvent_ = nullptr;
    }

    StopWmiSubscriptions();
}

void HardwareListeners::OnPowerResume() {
    if (resumeEvent_) {
        SetEvent(resumeEvent_);
    }
    StopWmiSubscriptions();
    StartWmiSubscriptions();
}

void HardwareListeners::StartWmiSubscriptions() {
    if (!hwnd_) return;
    if (!utilitySink_) {
        utilitySink_ = wmi_.SubscribeIntEvent(
            L"SELECT * FROM LENOVO_UTILITY_EVENT",
            L"PressTypeDataVal",
            hwnd_,
            WM_APP_UTILITY_EVENT);
    }
    if (!thermalSink_) {
        thermalSink_ = wmi_.SubscribeIntEvent(
            L"SELECT * FROM LENOVO_GAMEZONE_SMART_FAN_MODE_EVENT",
            L"mode",
            hwnd_,
            WM_APP_THERMAL_EVENT);
    }
    if (!winKeySink_) {
        winKeySink_ = wmi_.SubscribeIntEvent(
            L"SELECT * FROM LENOVO_GAMEZONE_KEYLOCK_STATUS_EVENT",
            L"KeyLockState",
            hwnd_,
            WM_APP_WINKEY_EVENT);
    }
    if (!lightProfileSink_) {
        lightProfileSink_ = wmi_.SubscribeIntEvent(
            L"SELECT * FROM LENOVO_GAMEZONE_LIGHT_PROFILE_CHANGE_EVENT",
            L"EventId",
            hwnd_,
            WM_APP_LIGHT_PROFILE_EVENT);
    }
}

void HardwareListeners::StopWmiSubscriptions() {
    if (utilitySink_) {
        wmi_.Unsubscribe(utilitySink_);
        utilitySink_ = nullptr;
    }
    if (thermalSink_) {
        wmi_.Unsubscribe(thermalSink_);
        thermalSink_ = nullptr;
    }
    if (winKeySink_) {
        wmi_.Unsubscribe(winKeySink_);
        winKeySink_ = nullptr;
    }
    if (lightProfileSink_) {
        wmi_.Unsubscribe(lightProfileSink_);
        lightProfileSink_ = nullptr;
    }
}

DWORD WINAPI HardwareListeners::DriverKeyThreadProc(LPVOID param) {
    auto* self = static_cast<HardwareListeners*>(param);
    self->DriverKeyLoop();
    return 0;
}

void HardwareListeners::DriverKeyLoop() {
    HANDLE keyEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!keyEvent) return;

    HANDLE hDriver = INVALID_HANDLE_VALUE;
    bool forceRebind = false;
    while (running_.load(std::memory_order_acquire)) {
        if (forceRebind || hDriver == INVALID_HANDLE_VALUE) {
            forceRebind = false;
            if (hDriver != INVALID_HANDLE_VALUE) {
                CloseHandle(hDriver);
                hDriver = INVALID_HANDLE_VALUE;
            }
            hDriver = EnergyDriverClient::OpenRawHandle();
            if (hDriver == INVALID_HANDLE_VALUE) {
                if (WaitForSingleObject(stopEvent_, 2000) == WAIT_OBJECT_0) break;
                continue;
            }
            ResetEvent(keyEvent);
            if (!BindDriverWaitEvent(hDriver, keyEvent)) {
                CloseHandle(hDriver);
                hDriver = INVALID_HANDLE_VALUE;
                if (WaitForSingleObject(stopEvent_, 2000) == WAIT_OBJECT_0) break;
                continue;
            }
            uint32_t discard = 0;
            ReadDriverKeyValue(hDriver, discard);
        }

        HANDLE waits[3] = { stopEvent_, resumeEvent_, keyEvent };
        DWORD res = WaitForMultipleObjects(3, waits, FALSE, INFINITE);
        if (res == WAIT_OBJECT_0 || !running_.load(std::memory_order_acquire)) {
            break;
        }
        if (res == WAIT_OBJECT_0 + 1) {
            forceRebind = true;
            continue;
        }
        if (res == WAIT_OBJECT_0 + 2) {
            uint32_t val = 0;
            if (ReadDriverKeyValue(hDriver, val)) {
                if (val != 0 && hwnd_ && IsWindow(hwnd_)) {
                    PostMessageW(hwnd_, WM_APP_DRIVER_KEY, static_cast<WPARAM>(val), 0);
                }
                ResetEvent(keyEvent);
            } else {
                CloseHandle(hDriver);
                hDriver = INVALID_HANDLE_VALUE;
            }
        }
    }

    if (hDriver != INVALID_HANDLE_VALUE) {
        CloseHandle(hDriver);
    }
    CloseHandle(keyEvent);
}
