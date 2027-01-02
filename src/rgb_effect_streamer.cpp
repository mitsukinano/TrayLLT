#include "rgb_effect_streamer.h"
#include "wmi_client.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <objbase.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr uint32_t kCapCpuTemp = 0x05040000u;
constexpr uint32_t kCapGpuTemp = 0x05050000u;

struct ThermalSample {
    bool valid = false;
    int cpuC = -1;
    int gpuC = -1;
    int maxC = -1;
};

int ReadWmiTemp(WmiClient& wmi, uint32_t capId, int32_t sensorId) {
    int32_t val = -1;
    WmiParam capParam = WmiParam::FromUint(L"IDs", capId);
    if (wmi.CallInt(L"LENOVO_OTHER_METHOD", L"GetFeatureValue", &capParam, 1, L"Value", val) &&
        val > 0 && val < 150) {
        return static_cast<int>(val);
    }
    WmiParam sParam = WmiParam::FromInt(L"SensorID", sensorId);
    if (wmi.CallInt(L"LENOVO_FAN_METHOD", L"Fan_GetCurrentSensorTemperature",
                    &sParam, 1, L"CurrentSensorTemperature", val) &&
        val > 0 && val < 150) {
        return static_cast<int>(val);
    }
    return -1;
}

ThermalSample ReadThermalSampleWmi(WmiClient& wmi) {
    ThermalSample out{};
    if (!wmi.IsConnected()) {
        if (!wmi.Connect()) return out;
    }
    out.cpuC = ReadWmiTemp(wmi, kCapCpuTemp, 4);
    out.gpuC = ReadWmiTemp(wmi, kCapGpuTemp, 5);
    int maxVal = -1;
    if (out.cpuC > maxVal) maxVal = out.cpuC;
    if (out.gpuC > maxVal) maxVal = out.gpuC;
    if (maxVal > 0) {
        out.maxC = maxVal;
        out.valid = true;
    }
    return out;
}

struct FastRng {
    uint32_t state = 0x9E3779B9u;
    void Seed(uint32_t s) { state = (s != 0) ? s : 0x9E3779B9u; }
    uint32_t Next() {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return x;
    }
    int Range(int lo, int hi) {
        if (hi <= lo) return lo;
        return lo + static_cast<int>(Next() % static_cast<uint32_t>(hi - lo + 1));
    }
};

struct RgbF {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
};

RgbF UnpackColor(uint32_t c) {
    return {
        static_cast<float>((c >> 16) & 0xFFu),
        static_cast<float>((c >> 8) & 0xFFu),
        static_cast<float>(c & 0xFFu)
    };
}

uint8_t ClampByte(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return static_cast<uint8_t>(v + 0.5f);
}

void PackZones(const RgbF zones[4], uint8_t out[12]) {
    for (int i = 0; i < 4; ++i) {
        out[i * 3 + 0] = ClampByte(zones[i].r);
        out[i * 3 + 1] = ClampByte(zones[i].g);
        out[i * 3 + 2] = ClampByte(zones[i].b);
    }
}

RgbF LerpRgb(const RgbF& a, const RgbF& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return {
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t
    };
}

RgbF SaturateHsv(RgbF c, float boost) {
    float r = std::clamp(c.r / 255.0f, 0.0f, 1.0f);
    float g = std::clamp(c.g / 255.0f, 0.0f, 1.0f);
    float b = std::clamp(c.b / 255.0f, 0.0f, 1.0f);

    float mx = std::max(r, std::max(g, b));
    float mn = std::min(r, std::min(g, b));
    float d = mx - mn;

    float h = 0.0f;
    if (d > 1e-5f) {
        if (mx == r)      h = std::fmod(((g - b) / d), 6.0f);
        else if (mx == g) h = ((b - r) / d) + 2.0f;
        else              h = ((r - g) / d) + 4.0f;
        if (h < 0.0f) h += 6.0f;
    }
    float s = (mx > 1e-5f) ? (d / mx) : 0.0f;
    float v = mx;

    if (s > 0.02f) {
        s = std::clamp(s + boost, 0.0f, 1.0f);
    }

    float ch = v * s;
    float x = ch * (1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f));
    float m = v - ch;
    float ro = 0.0f, go = 0.0f, bo = 0.0f;
    if (h < 1.0f)      { ro = ch; go = x;  bo = 0.0f; }
    else if (h < 2.0f) { ro = x;  go = ch; bo = 0.0f; }
    else if (h < 3.0f) { ro = 0.0f; go = ch; bo = x;  }
    else if (h < 4.0f) { ro = 0.0f; go = x;  bo = ch; }
    else if (h < 5.0f) { ro = x;  go = 0.0f; bo = ch; }
    else               { ro = ch; go = 0.0f; bo = x;  }

    return { (ro + m) * 255.0f, (go + m) * 255.0f, (bo + m) * 255.0f };
}

int MapVkToZone(DWORD vk, DWORD flags) {
    const bool extended = (flags & LLKHF_EXTENDED) != 0;

    if (vk == VK_RETURN) {
        return extended ? 3 : 2;
    }

    switch (vk) {
        // Zone 1 (index 0)
        case VK_ESCAPE:
        case VK_F1: case VK_F2: case VK_F3: case VK_F4:
        case VK_OEM_3:
        case '1': case '2': case '3': case '4':
        case VK_TAB:
        case 'Q': case 'W': case 'E':
        case VK_CAPITAL:
        case 'A': case 'S': case 'D':
        case VK_LSHIFT: case VK_SHIFT:
        case 'Z': case 'X':
        case VK_LCONTROL: case VK_CONTROL:
        case VK_LWIN:
        case VK_LMENU: case VK_MENU:
            return 0;

        // Zone 2 (index 1)
        case VK_F5: case VK_F6: case VK_F7: case VK_F8: case VK_F9: case VK_F10:
        case '5': case '6': case '7': case '8': case '9':
        case 'R': case 'T': case 'Y': case 'U': case 'I':
        case 'F': case 'G': case 'H': case 'J': case 'K':
        case 'C': case 'V': case 'B': case 'N': case 'M':
        case VK_OEM_COMMA:
        case VK_SPACE:
        case VK_RMENU:
            return 1;

        // Zone 3 (index 2)
        case VK_F11: case VK_F12:
        case VK_INSERT: case VK_DELETE:
        case '0':
        case VK_OEM_MINUS: case VK_OEM_PLUS:
        case VK_BACK:
        case 'O': case 'P':
        case VK_OEM_4: case VK_OEM_6:
        case 'L':
        case VK_OEM_1: case VK_OEM_7: case VK_OEM_5:
        case VK_OEM_PERIOD: case VK_OEM_2:
        case VK_RSHIFT:
        case VK_RCONTROL:
        case VK_RWIN:
        case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
            return 2;

        // Zone 4 (index 3)
        case VK_HOME: case VK_END:
        case VK_PRIOR: case VK_NEXT:
        case VK_NUMLOCK:
        case VK_DIVIDE: case VK_MULTIPLY: case VK_SUBTRACT: case VK_ADD: case VK_DECIMAL:
        case VK_NUMPAD0: case VK_NUMPAD1: case VK_NUMPAD2: case VK_NUMPAD3: case VK_NUMPAD4:
        case VK_NUMPAD5: case VK_NUMPAD6: case VK_NUMPAD7: case VK_NUMPAD8: case VK_NUMPAD9:
            return 3;

        default:
            return -1;
    }
}

class AmbientCapturer {
public:
    ~AmbientCapturer() { ReleaseAll(); }

    void ReleaseAll() {
        ReleaseDxgi();
        ReleaseGdi();
        useGdi_ = false;
        dxgiFailCount_ = 0;
        dxgiReady_ = false;
    }

    bool Sample(RgbF outZones[4]) {
        if (!useGdi_) {
            if (!dxgiReady_) {
                if (!InitDxgi()) {
                    useGdi_ = true;
                }
            }
            if (!useGdi_ && dxgiReady_) {
                int res = CaptureDxgi(outZones);
                if (res == 1) {
                    dxgiFailCount_ = 0;
                    return true;
                }
                if (res == 0) {
                    return false;
                }
                ReleaseDxgi();
                ++dxgiFailCount_;
                if (dxgiFailCount_ >= 2) {
                    useGdi_ = true;
                }
                return CaptureGdi(outZones);
            }
        }
        return CaptureGdi(outZones);
    }

private:
    void ReleaseDxgi() {
        if (staging_) { staging_->Release(); staging_ = nullptr; }
        if (dupl_)    { dupl_->Release();    dupl_    = nullptr; }
        if (ctx_)     { ctx_->Release();     ctx_     = nullptr; }
        if (dev_)     { dev_->Release();     dev_     = nullptr; }
        stagingW_ = 0;
        stagingH_ = 0;
        dxgiReady_ = false;
    }

    void ReleaseGdi() {
        if (gdiBmp_) { DeleteObject(gdiBmp_); gdiBmp_ = nullptr; }
        if (gdiDc_)  { DeleteDC(gdiDc_);      gdiDc_  = nullptr; }
        gdiBits_ = nullptr;
    }

    bool InitDxgi() {
        ReleaseDxgi();

        IDXGIFactory1* factory = nullptr;
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) || !factory) {
            return false;
        }

        HMONITOR primaryMon = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        IDXGIAdapter1* targetAdapter = nullptr;
        IDXGIOutput* targetOutput = nullptr;

        for (UINT a = 0; !targetOutput; ++a) {
            IDXGIAdapter1* adapter = nullptr;
            if (factory->EnumAdapters1(a, &adapter) == DXGI_ERROR_NOT_FOUND) break;
            if (!adapter) break;

            for (UINT o = 0; ; ++o) {
                IDXGIOutput* output = nullptr;
                if (adapter->EnumOutputs(o, &output) == DXGI_ERROR_NOT_FOUND) break;
                if (!output) break;

                DXGI_OUTPUT_DESC desc{};
                if (SUCCEEDED(output->GetDesc(&desc)) && desc.AttachedToDesktop) {
                    if (desc.Monitor == primaryMon ||
                        (desc.DesktopCoordinates.left <= 0 && desc.DesktopCoordinates.right > 0 &&
                         desc.DesktopCoordinates.top <= 0 && desc.DesktopCoordinates.bottom > 0)) {
                        targetAdapter = adapter;
                        targetOutput = output;
                        break;
                    }
                }
                output->Release();
            }

            if (!targetOutput) {
                adapter->Release();
            }
        }

        factory->Release();

        if (!targetAdapter || !targetOutput) {
            if (targetOutput) targetOutput->Release();
            if (targetAdapter) targetAdapter->Release();
            return false;
        }

        D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
        HRESULT hr = D3D11CreateDevice(
            targetAdapter,
            D3D_DRIVER_TYPE_UNKNOWN,
            nullptr,
            0,
            nullptr,
            0,
            D3D11_SDK_VERSION,
            &dev_,
            &fl,
            &ctx_);

        IDXGIOutput1* output1 = nullptr;
        if (SUCCEEDED(hr) && dev_ && ctx_) {
            hr = targetOutput->QueryInterface(__uuidof(IDXGIOutput1), reinterpret_cast<void**>(&output1));
        }
        if (SUCCEEDED(hr) && output1) {
            hr = output1->DuplicateOutput(dev_, &dupl_);
        }

        if (output1) output1->Release();
        targetOutput->Release();
        targetAdapter->Release();

        if (FAILED(hr) || !dupl_) {
            ReleaseDxgi();
            return false;
        }

        dxgiReady_ = true;
        return true;
    }

    int CaptureDxgi(RgbF outZones[4]) {
        if (!dupl_ || !dev_ || !ctx_) return -1;

        DXGI_OUTDUPL_FRAME_INFO info{};
        IDXGIResource* res = nullptr;
        HRESULT hr = dupl_->AcquireNextFrame(0, &info, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            return 0;
        }
        if (FAILED(hr) || !res) {
            return -1;
        }

        ID3D11Texture2D* tex = nullptr;
        hr = res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex));
        res->Release();

        if (FAILED(hr) || !tex) {
            dupl_->ReleaseFrame();
            return -1;
        }

        D3D11_TEXTURE2D_DESC desc{};
        tex->GetDesc(&desc);

        if (!staging_ || stagingW_ != desc.Width || stagingH_ != desc.Height) {
            if (staging_) { staging_->Release(); staging_ = nullptr; }
            D3D11_TEXTURE2D_DESC sd{};
            sd.Width = desc.Width;
            sd.Height = desc.Height;
            sd.MipLevels = 1;
            sd.ArraySize = 1;
            sd.Format = desc.Format;
            sd.SampleDesc.Count = 1;
            sd.Usage = D3D11_USAGE_STAGING;
            sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(dev_->CreateTexture2D(&sd, nullptr, &staging_)) || !staging_) {
                tex->Release();
                dupl_->ReleaseFrame();
                return -1;
            }
            stagingW_ = desc.Width;
            stagingH_ = desc.Height;
        }

        ctx_->CopyResource(staging_, tex);
        tex->Release();

        D3D11_MAPPED_SUBRESOURCE mapped{};
        hr = ctx_->Map(staging_, 0, D3D11_MAP_READ, 0, &mapped);
        if (FAILED(hr) || !mapped.pData) {
            dupl_->ReleaseFrame();
            return -1;
        }

        const UINT w = desc.Width;
        const UINT h = desc.Height;
        const UINT stepX = std::max<UINT>(1u, w / 160u);
        const UINT stepY = std::max<UINT>(1u, h / 90u);
        const bool isRgba = (desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM ||
                             desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);

        double sumR[4] = {}, sumG[4] = {}, sumB[4] = {};
        uint64_t cnt[4] = {};
        const auto* base = static_cast<const uint8_t*>(mapped.pData);

        for (UINT y = 0; y < h; y += stepY) {
            const uint8_t* row = base + static_cast<size_t>(y) * mapped.RowPitch;
            for (UINT x = 0; x < w; x += stepX) {
                UINT z = (x * 4u) / w;
                if (z > 3u) z = 3u;
                const uint8_t* px = row + static_cast<size_t>(x) * 4u;
                if (isRgba) {
                    sumR[z] += px[0];
                    sumG[z] += px[1];
                    sumB[z] += px[2];
                } else {
                    sumB[z] += px[0];
                    sumG[z] += px[1];
                    sumR[z] += px[2];
                }
                ++cnt[z];
            }
        }

        ctx_->Unmap(staging_, 0);
        dupl_->ReleaseFrame();

        for (int z = 0; z < 4; ++z) {
            if (cnt[z] > 0) {
                double inv = 1.0 / static_cast<double>(cnt[z]);
                outZones[z] = {
                    static_cast<float>(sumR[z] * inv),
                    static_cast<float>(sumG[z] * inv),
                    static_cast<float>(sumB[z] * inv)
                };
            } else {
                outZones[z] = {};
            }
        }
        return 1;
    }

    bool CaptureGdi(RgbF outZones[4]) {
        constexpr int kW = 64;
        constexpr int kH = 36;

        if (!gdiDc_ || !gdiBmp_ || !gdiBits_) {
            ReleaseGdi();
            HDC screenDc = GetDC(nullptr);
            if (!screenDc) return false;
            gdiDc_ = CreateCompatibleDC(screenDc);
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = kW;
            bmi.bmiHeader.biHeight = -kH;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            gdiBmp_ = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &gdiBits_, nullptr, 0);
            ReleaseDC(nullptr, screenDc);
            if (!gdiDc_ || !gdiBmp_ || !gdiBits_) {
                ReleaseGdi();
                return false;
            }
            SelectObject(gdiDc_, gdiBmp_);
            SetStretchBltMode(gdiDc_, COLORONCOLOR);
        }

        HDC screenDc = GetDC(nullptr);
        if (!screenDc) return false;
        int sw = GetSystemMetrics(SM_CXSCREEN);
        int sh = GetSystemMetrics(SM_CYSCREEN);
        bool ok = (sw > 0 && sh > 0) &&
                  (StretchBlt(gdiDc_, 0, 0, kW, kH, screenDc, 0, 0, sw, sh, SRCCOPY) != FALSE);
        ReleaseDC(nullptr, screenDc);
        if (!ok) return false;

        double sumR[4] = {}, sumG[4] = {}, sumB[4] = {};
        uint64_t cnt[4] = {};
        const auto* px = static_cast<const uint8_t*>(gdiBits_);

        for (int y = 0; y < kH; ++y) {
            for (int x = 0; x < kW; ++x) {
                int z = (x * 4) / kW;
                if (z > 3) z = 3;
                const uint8_t* p = px + static_cast<size_t>((y * kW + x) * 4);
                sumB[z] += p[0];
                sumG[z] += p[1];
                sumR[z] += p[2];
                ++cnt[z];
            }
        }

        for (int z = 0; z < 4; ++z) {
            if (cnt[z] > 0) {
                double inv = 1.0 / static_cast<double>(cnt[z]);
                outZones[z] = {
                    static_cast<float>(sumR[z] * inv),
                    static_cast<float>(sumG[z] * inv),
                    static_cast<float>(sumB[z] * inv)
                };
            } else {
                outZones[z] = {};
            }
        }
        return true;
    }

    ID3D11Device* dev_ = nullptr;
    ID3D11DeviceContext* ctx_ = nullptr;
    IDXGIOutputDuplication* dupl_ = nullptr;
    ID3D11Texture2D* staging_ = nullptr;
    UINT stagingW_ = 0;
    UINT stagingH_ = 0;
    bool dxgiReady_ = false;
    bool useGdi_ = false;
    int dxgiFailCount_ = 0;

    HDC gdiDc_ = nullptr;
    HBITMAP gdiBmp_ = nullptr;
    void* gdiBits_ = nullptr;
};

} // namespace

KeyTap& GetKeyTap() {
    static KeyTap sTap;
    return sTap;
}

void KeyTap::OnKey(DWORD vkCode, DWORD flags, bool isDown) {
    int z = MapVkToZone(vkCode, flags);
    if (isDown) {
        lastKeyTickMs.store(GetTickCount64(), std::memory_order_release);
        if (z >= 0 && z < 4) {
            zoneDownMask.fetch_or(static_cast<uint8_t>(1u << z), std::memory_order_acq_rel);
            zoneHitCounter[z].fetch_add(1u, std::memory_order_relaxed);
        }
    } else {
        if (z >= 0 && z < 4) {
            zoneDownMask.fetch_and(static_cast<uint8_t>(~(1u << z)), std::memory_order_acq_rel);
        }
    }
}

RgbEffectStreamer::RgbEffectStreamer(KeyboardRgbHid& hid)
    : hid_(hid) {
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    wakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
}

RgbEffectStreamer::~RgbEffectStreamer() {
    Stop();
    if (stopEvent_) { CloseHandle(stopEvent_); stopEvent_ = nullptr; }
    if (wakeEvent_) { CloseHandle(wakeEvent_); wakeEvent_ = nullptr; }
}

bool RgbEffectStreamer::Start(const KeyboardPresetData& preset, int brightnessHw, bool acOnline) {
    Stop();

    if (!stopEvent_ || !wakeEvent_) return false;

    preset_ = preset;
    preset_.speed = std::clamp(preset_.speed, 1, 4);
    if (preset_.targetFps != 15 && preset_.targetFps != 30 && preset_.targetFps != 60) {
        preset_.targetFps = 30;
    }
    brightness_ = (brightnessHw <= 1) ? 1 : 2;
    ac_.store(acOnline, std::memory_order_release);
    fps_.store(0, std::memory_order_relaxed);

    if (!ShouldPause()) {
        hid_.ResetDedupe();
        hid_.SendHardware(RgbHwEffect::Static, 0, brightness_, preset_.zones);
    }

    ResetEvent(stopEvent_);
    ResetEvent(wakeEvent_);
    running_.store(true, std::memory_order_release);

    thread_ = CreateThread(nullptr, 0, &RgbEffectStreamer::ThreadProc, this, 0, nullptr);
    if (!thread_) {
        running_.store(false, std::memory_order_release);
        return false;
    }
    return true;
}

void RgbEffectStreamer::Stop() {
    running_.store(false, std::memory_order_release);
    if (stopEvent_) SetEvent(stopEvent_);
    if (wakeEvent_) SetEvent(wakeEvent_);

    if (thread_) {
        WaitForSingleObject(thread_, 2000);
        CloseHandle(thread_);
        thread_ = nullptr;
    }
    fps_.store(0, std::memory_order_relaxed);
}

StreamerStatus RgbEffectStreamer::Status() const {
    StreamerStatus st{};
    st.running = running_.load(std::memory_order_acquire);
    st.pausedOnBattery = st.running && preset_.pauseOnBattery && !ac_.load(std::memory_order_acquire);
    st.pausedOther = st.running && (pauseMask_.load(std::memory_order_acquire) != 0);
    st.actualFps = (st.pausedOnBattery || st.pausedOther) ? 0 : fps_.load(std::memory_order_relaxed);
    st.effect = preset_.effect;
    return st;
}

void RgbEffectStreamer::SetAcOnline(bool online) {
    bool prev = ac_.exchange(online, std::memory_order_acq_rel);
    if (prev != online && wakeEvent_) {
        SetEvent(wakeEvent_);
    }
}

void RgbEffectStreamer::SetPauseReason(StreamPauseReason r, bool set) {
    uint8_t bit = static_cast<uint8_t>(r);
    uint8_t prev = set
        ? pauseMask_.fetch_or(bit, std::memory_order_acq_rel)
        : pauseMask_.fetch_and(static_cast<uint8_t>(~bit), std::memory_order_acq_rel);
    uint8_t next = set
        ? static_cast<uint8_t>(prev | bit)
        : static_cast<uint8_t>(prev & static_cast<uint8_t>(~bit));
    if (prev != next && wakeEvent_) {
        SetEvent(wakeEvent_);
    }
}

bool RgbEffectStreamer::ShouldPause() const {
    if (pauseMask_.load(std::memory_order_acquire) != 0) return true;
    if (preset_.pauseOnBattery && !ac_.load(std::memory_order_acquire)) return true;
    return false;
}

DWORD WINAPI RgbEffectStreamer::ThreadProc(LPVOID p) {
    auto* self = static_cast<RgbEffectStreamer*>(p);
    self->Loop();
    return 0;
}

void RgbEffectStreamer::Loop() {
    HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    WmiClient thermalWmi;

    const int targetFps = (preset_.targetFps == 15 || preset_.targetFps == 30 || preset_.targetFps == 60)
                              ? preset_.targetFps
                              : 30;
    const DWORD framePeriodMs = std::max<DWORD>(1u, static_cast<DWORD>(1000 / targetFps));
    const int speed = std::clamp(preset_.speed, 1, 4);
    const bool dirRight = (preset_.direction != 0);

    RgbF baseZones[4] = {};
    for (int i = 0; i < 4; ++i) {
        baseZones[i] = UnpackColor(preset_.zones[i]);
    }

    RgbF wavePalette[4] = { baseZones[0], baseZones[1], baseZones[2], baseZones[3] };
    if (preset_.zones[0] == preset_.zones[1] &&
        preset_.zones[1] == preset_.zones[2] &&
        preset_.zones[2] == preset_.zones[3]) {
        wavePalette[0] = { 255.0f, 30.0f, 30.0f };
        wavePalette[1] = { 30.0f, 255.0f, 80.0f };
        wavePalette[2] = { 30.0f, 140.0f, 255.0f };
        wavePalette[3] = { 210.0f, 40.0f, 255.0f };
    }

    FastRng rng;
    rng.Seed(static_cast<uint32_t>(GetTickCount64() ^ reinterpret_cast<uintptr_t>(this)));

    RgbF current[4] = { baseZones[0], baseZones[1], baseZones[2], baseZones[3] };
    RgbF black[4] = {};

    int lightningPhase = 0;
    int lightningZone = 0;
    ULONGLONG lightningStartMs = 0;
    ULONGLONG lightningDurMs = 1;

    AmbientCapturer ambient;
    RgbF ambientSmooth[4] = {};
    bool ambientHaveFirst = false;

    double wavePhase = 0.0;

    RgbF swipeFrom[4] = { baseZones[0], baseZones[1], baseZones[2], baseZones[3] };
    RgbF swipeTo[4] = {};
    ULONGLONG swipeStepStartMs = GetTickCount64();
    auto advanceSwipe = [&]() {
        for (int i = 0; i < 4; ++i) swipeFrom[i] = swipeTo[i];
        if (!dirRight) {
            for (int i = 0; i < 4; ++i) swipeTo[i] = swipeFrom[(i + 3) & 3];
        } else {
            for (int i = 0; i < 4; ++i) swipeTo[i] = swipeFrom[(i + 1) & 3];
        }
        swipeStepStartMs = GetTickCount64();
    };
    for (int i = 0; i < 4; ++i) swipeTo[i] = baseZones[i];
    advanceSwipe();

    static constexpr RgbF kDiscoPalette[6] = {
        { 255.0f,   0.0f,   0.0f },
        { 255.0f, 255.0f,   0.0f },
        {   0.0f, 255.0f,   0.0f },
        {   0.0f, 255.0f, 255.0f },
        {   0.0f,   0.0f, 255.0f },
        { 255.0f,   0.0f, 255.0f },
    };
    ULONGLONG lastDiscoTickMs = 0;
    RgbF discoZones[4] = {};

    static constexpr RgbF kXmasPalette[4] = {
        { 255.0f,  10.0f,  10.0f },
        { 255.0f, 255.0f,  20.0f },
        {  30.0f, 255.0f,  30.0f },
        {  70.0f,  70.0f, 255.0f },
    };
    static constexpr RgbF kSnowWhite = { 255.0f, 255.0f, 255.0f };
    int xmasSub = rng.Range(0, 3);
    int xmasStep = 0;
    ULONGLONG xmasStepStartMs = GetTickCount64();
    RgbF xmasFrom[4] = {};
    RgbF xmasTo[4] = {};
    int xmasColorA = 0;
    int xmasColorB = 2;

    auto pickNextXmasSub = [&]() {
        int next = rng.Range(0, 3);
        if (next == xmasSub) next = (next + 1) & 3;
        xmasSub = next;
        xmasStep = 0;
        xmasColorA = rng.Range(0, 3);
        xmasColorB = (xmasColorA + rng.Range(1, 3)) & 3;
    };

    auto setupXmasTarget = [&]() {
        for (int i = 0; i < 4; ++i) xmasFrom[i] = xmasTo[i];
        xmasStepStartMs = GetTickCount64();

        if (xmasSub == 0) {
            const RgbF& c = kXmasPalette[xmasStep & 3];
            for (int i = 0; i < 4; ++i) xmasTo[i] = c;
            ++xmasStep;
            if (xmasStep >= 4) pickNextXmasSub();
        } else if (xmasSub == 1) {
            bool flip = (xmasStep & 1) != 0;
            for (int i = 0; i < 4; ++i) {
                bool even = (i & 1) == 0;
                xmasTo[i] = (even ^ flip) ? kXmasPalette[xmasColorA] : kXmasPalette[xmasColorB];
            }
            ++xmasStep;
            if (xmasStep >= 6) pickNextXmasSub();
        } else if (xmasSub == 2) {
            if (xmasStep < 4) {
                int z = dirRight ? (3 - xmasStep) : xmasStep;
                xmasTo[z] = kXmasPalette[xmasColorA];
            } else {
                int wIdx = xmasStep - 4;
                int z = dirRight ? (3 - wIdx) : wIdx;
                xmasTo[z] = {};
            }
            ++xmasStep;
            if (xmasStep >= 8) pickNextXmasSub();
        } else {
            bool flip = (xmasStep & 1) != 0;
            for (int i = 0; i < 4; ++i) {
                bool even = (i & 1) == 0;
                xmasTo[i] = (even ^ flip) ? kSnowWhite : kXmasPalette[xmasColorA];
            }
            ++xmasStep;
            if (xmasStep >= 6) pickNextXmasSub();
        }
    };
    setupXmasTarget();

    ULONGLONG fadeStartMs = 0;
    bool fadingOut = false;
    bool fadedBlack = false;
    ULONGLONG initKeyTick = GetKeyTap().lastKeyTickMs.load(std::memory_order_acquire);
    if (initKeyTick == 0) {
        initKeyTick = GetTickCount64();
    }
    ULONGLONG lastKnownKeyTick = initKeyTick;

    uint32_t lastHitCount[4] = {};
    for (int i = 0; i < 4; ++i) {
        lastHitCount[i] = GetKeyTap().zoneHitCounter[i].load(std::memory_order_relaxed);
    }
    struct RippleWave {
        int zone = 0;
        int dir = 0;
        RgbF color{};
        ULONGLONG nextStepMs = 0;
        bool active = false;
    };
    RippleWave waves[16] = {};
    float zoneGlow[4] = {};
    RgbF zoneGlowColor[4] = { baseZones[0], baseZones[1], baseZones[2], baseZones[3] };

    ULONGLONG lastThermalPollMs = 0;
    float emaTempC = 45.0f;
    bool haveThermalSample = false;

    ULONGLONG fpsWindowStart = GetTickCount64();
    int fpsFrames = 0;
    ULONGLONG prevTickMs = fpsWindowStart;
    bool wasPaused = false;

    HANDLE waits[2] = { stopEvent_, wakeEvent_ };

    while (running_.load(std::memory_order_acquire)) {
        if (ShouldPause()) {
            if (!wasPaused) {
                wasPaused = true;
                ambient.ReleaseAll();
                ambientHaveFirst = false;
                fps_.store(0, std::memory_order_relaxed);
                if (pauseMask_.load(std::memory_order_acquire) == 0 && preset_.pauseOnBattery && !ac_.load(std::memory_order_acquire)) {
                    uint8_t dimFrame[12] = {};
                    PackZones(baseZones, dimFrame);
                    hid_.SendStaticFrame(dimFrame, 1);
                }
            }
            DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (w == WAIT_OBJECT_0 || !running_.load(std::memory_order_acquire)) break;
            continue;
        }

        if (wasPaused) {
            wasPaused = false;
            if (restoreCb_) {
                restoreCb_(restoreUser_);
            }
            hid_.Open(true);
            hid_.ResetDedupe();
            prevTickMs = GetTickCount64();
            fpsWindowStart = prevTickMs;
            fpsFrames = 0;
        }

        const ULONGLONG nowMs = GetTickCount64();
        const float dtSec = std::clamp(static_cast<float>(nowMs - prevTickMs) / 1000.0f, 0.001f, 0.25f);
        prevTickMs = nowMs;

        switch (preset_.effect) {
            case KbEffect::Lightning: {
                if (lightningStartMs == 0) {
                    lightningZone = rng.Range(0, 3);
                    lightningPhase = 0;
                    lightningStartMs = nowMs;
                    lightningDurMs = static_cast<ULONGLONG>(std::max(50, rng.Range(250, 1000) / speed));
                }
                ULONGLONG elapsed = nowMs - lightningStartMs;
                if (lightningPhase == 0) {
                    float t = static_cast<float>(elapsed) / static_cast<float>(lightningDurMs);
                    if (t >= 1.0f) {
                        for (int i = 0; i < 4; ++i) current[i] = {};
                        lightningPhase = 1;
                        lightningStartMs = nowMs;
                        lightningDurMs = static_cast<ULONGLONG>(std::max(50, rng.Range(100, 2000) / speed));
                    } else {
                        for (int i = 0; i < 4; ++i) current[i] = {};
                        current[lightningZone] = LerpRgb(baseZones[lightningZone], RgbF{}, t);
                    }
                } else {
                    for (int i = 0; i < 4; ++i) current[i] = {};
                    if (elapsed >= lightningDurMs) {
                        lightningZone = rng.Range(0, 3);
                        lightningPhase = 0;
                        lightningStartMs = nowMs;
                        lightningDurMs = static_cast<ULONGLONG>(std::max(50, rng.Range(250, 1000) / speed));
                        current[lightningZone] = baseZones[lightningZone];
                    }
                }
                break;
            }

            case KbEffect::Ambient: {
                RgbF raw[4] = {};
                if (ambient.Sample(raw)) {
                    for (int i = 0; i < 4; ++i) {
                        RgbF boosted = SaturateHsv(raw[i], 0.35f);
                        if (!ambientHaveFirst) {
                            ambientSmooth[i] = boosted;
                        } else {
                            ambientSmooth[i] = LerpRgb(ambientSmooth[i], boosted, 0.35f);
                        }
                    }
                    ambientHaveFirst = true;
                }
                for (int i = 0; i < 4; ++i) {
                    current[i] = ambientSmooth[i];
                }
                break;
            }

            case KbEffect::SmoothWave: {
                const double angularVel = 0.45 * static_cast<double>(speed);
                wavePhase += (dirRight ? -angularVel : angularVel) * static_cast<double>(dtSec);
                wavePhase = std::fmod(wavePhase, 4.0);
                if (wavePhase < 0.0) wavePhase += 4.0;

                for (int z = 0; z < 4; ++z) {
                    double pos = std::fmod(wavePhase + static_cast<double>(z), 4.0);
                    if (pos < 0.0) pos += 4.0;
                    int idx0 = static_cast<int>(pos) & 3;
                    int idx1 = (idx0 + 1) & 3;
                    float frac = static_cast<float>(pos - std::floor(pos));
                    current[z] = LerpRgb(wavePalette[idx0], wavePalette[idx1], frac);
                }
                break;
            }

            case KbEffect::Swipe: {
                const ULONGLONG stepMs = static_cast<ULONGLONG>(1500 / speed);
                ULONGLONG elapsed = nowMs - swipeStepStartMs;
                if (elapsed >= stepMs) {
                    advanceSwipe();
                    elapsed = 0;
                }
                float t = static_cast<float>(elapsed) / static_cast<float>(std::max<ULONGLONG>(1u, stepMs));
                for (int i = 0; i < 4; ++i) {
                    current[i] = LerpRgb(swipeFrom[i], swipeTo[i], t);
                }
                break;
            }

            case KbEffect::Disco: {
                const ULONGLONG intervalMs = static_cast<ULONGLONG>(500 / speed);
                if (lastDiscoTickMs == 0 || (nowMs - lastDiscoTickMs) >= intervalMs) {
                    lastDiscoTickMs = nowMs;
                    int z = rng.Range(0, 3);
                    int c = rng.Range(0, 5);
                    discoZones[z] = kDiscoPalette[c];
                }
                for (int i = 0; i < 4; ++i) {
                    current[i] = discoZones[i];
                }
                break;
            }

            case KbEffect::Christmas: {
                const ULONGLONG stepMs = static_cast<ULONGLONG>(std::max(150, 900 / speed));
                ULONGLONG elapsed = nowMs - xmasStepStartMs;
                if (elapsed >= stepMs) {
                    setupXmasTarget();
                    elapsed = 0;
                }
                float t = static_cast<float>(elapsed) / static_cast<float>(stepMs);
                for (int i = 0; i < 4; ++i) {
                    current[i] = LerpRgb(xmasFrom[i], xmasTo[i], t);
                }
                break;
            }

            case KbEffect::Fade: {
                KeyTap& tap = GetKeyTap();
                ULONGLONG keyTick = tap.lastKeyTickMs.load(std::memory_order_acquire);
                uint8_t held = tap.zoneDownMask.load(std::memory_order_acquire);
                if (keyTick > lastKnownKeyTick) {
                    lastKnownKeyTick = keyTick;
                }
                const ULONGLONG idleLimitMs = static_cast<ULONGLONG>(20000 / speed);
                if (held != 0 || (nowMs - lastKnownKeyTick) < idleLimitMs) {
                    fadingOut = false;
                    fadedBlack = false;
                    for (int i = 0; i < 4; ++i) current[i] = baseZones[i];
                } else if (!fadedBlack) {
                    if (!fadingOut) {
                        fadingOut = true;
                        fadeStartMs = nowMs;
                    }
                    float t = static_cast<float>(nowMs - fadeStartMs) / 700.0f;
                    if (t >= 1.0f) {
                        fadedBlack = true;
                        for (int i = 0; i < 4; ++i) current[i] = {};
                    } else {
                        for (int i = 0; i < 4; ++i) current[i] = LerpRgb(baseZones[i], black[i], t);
                    }
                } else {
                    for (int i = 0; i < 4; ++i) current[i] = {};
                }
                break;
            }

            case KbEffect::Ripple: {
                KeyTap& tap = GetKeyTap();
                uint8_t held = tap.zoneDownMask.load(std::memory_order_acquire);
                const ULONGLONG propMs = static_cast<ULONGLONG>(std::max(40, 200 / speed));

                auto spawnWave = [&](int startZone, int dir, const RgbF& col) {
                    int nextZone = startZone + dir;
                    if (nextZone < 0 || nextZone > 3) return;
                    for (auto& w : waves) {
                        if (!w.active) {
                            w.active = true;
                            w.zone = nextZone;
                            w.dir = dir;
                            w.color = col;
                            w.nextStepMs = nowMs + propMs;
                            return;
                        }
                    }
                };

                for (int z = 0; z < 4; ++z) {
                    uint32_t hits = tap.zoneHitCounter[z].load(std::memory_order_relaxed);
                    if (hits != lastHitCount[z]) {
                        lastHitCount[z] = hits;
                        zoneGlow[z] = 1.0f;
                        zoneGlowColor[z] = baseZones[z];
                        spawnWave(z, -1, baseZones[z]);
                        spawnWave(z, +1, baseZones[z]);
                    } else if ((held & (1u << z)) != 0) {
                        zoneGlow[z] = 1.0f;
                        zoneGlowColor[z] = baseZones[z];
                    }
                }

                for (auto& w : waves) {
                    if (!w.active) continue;
                    if (nowMs >= w.nextStepMs) {
                        if (w.zone >= 0 && w.zone < 4) {
                            zoneGlow[w.zone] = 1.0f;
                            zoneGlowColor[w.zone] = w.color;
                        }
                        w.zone += w.dir;
                        if (w.zone < 0 || w.zone > 3) {
                            w.active = false;
                        } else {
                            w.nextStepMs = nowMs + propMs;
                        }
                    }
                }

                const float decayRate = 2.2f * static_cast<float>(speed);
                for (int z = 0; z < 4; ++z) {
                    if ((held & (1u << z)) == 0) {
                        zoneGlow[z] = std::max(0.0f, zoneGlow[z] - decayRate * dtSec);
                    }
                    current[z] = {
                        zoneGlowColor[z].r * zoneGlow[z],
                        zoneGlowColor[z].g * zoneGlow[z],
                        zoneGlowColor[z].b * zoneGlow[z]
                    };
                }
                break;
            }

            case KbEffect::Temperature: {
                if (lastThermalPollMs == 0 || (nowMs - lastThermalPollMs) >= 500u) {
                    lastThermalPollMs = nowMs;
                    ThermalSample sample = ReadThermalSampleWmi(thermalWmi);
                    if (sample.valid && sample.maxC > 0) {
                        float rawC = static_cast<float>(sample.maxC);
                        if (!haveThermalSample) {
                            emaTempC = rawC;
                            haveThermalSample = true;
                        } else {
                            emaTempC = emaTempC * 0.85f + rawC * 0.15f;
                        }
                    }
                }

                static constexpr RgbF kCool = {   0.0f, 255.0f, 0.0f };
                static constexpr RgbF kWarm = { 255.0f, 191.0f, 0.0f };
                static constexpr RgbF kHot  = { 255.0f,   0.0f, 0.0f };

                RgbF col{};
                if (emaTempC <= 35.0f) {
                    col = kCool;
                } else if (emaTempC <= 62.0f) {
                    col = LerpRgb(kCool, kWarm, (emaTempC - 35.0f) / 27.0f);
                } else if (emaTempC < 88.0f) {
                    col = LerpRgb(kWarm, kHot, (emaTempC - 62.0f) / 26.0f);
                } else {
                    col = kHot;
                }
                for (int i = 0; i < 4; ++i) current[i] = col;
                break;
            }

            default:
                for (int i = 0; i < 4; ++i) current[i] = baseZones[i];
                break;
        }

        uint8_t frame[12] = {};
        PackZones(current, frame);
        hid_.SendStaticFrame(frame, brightness_);

        ++fpsFrames;
        if ((nowMs - fpsWindowStart) >= 1000u) {
            fps_.store(fpsFrames, std::memory_order_relaxed);
            fpsFrames = 0;
            fpsWindowStart = nowMs;
        }

        DWORD waitRes = WaitForMultipleObjects(2, waits, FALSE, framePeriodMs);
        if (waitRes == WAIT_OBJECT_0 || !running_.load(std::memory_order_acquire)) {
            break;
        }
    }

    ambient.ReleaseAll();
    thermalWmi.Disconnect();
    if (SUCCEEDED(comHr)) {
        CoUninitialize();
    }
}
