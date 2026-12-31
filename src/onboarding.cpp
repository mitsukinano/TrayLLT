#include "onboarding.h"
#include "ui_common.h"

#include <shellapi.h>
#include <wincodec.h>
#include <windowsx.h>
#include <algorithm>
#include <cwchar>

namespace {

constexpr wchar_t kOnboardingClassName[] = L"TrayLLT_OnboardingWindowClass";
constexpr UINT WM_APP_DISABLER_DONE = WM_APP + 61;

constexpr float kClientW = 504.0f;
constexpr float kClientH = 436.0f;
constexpr float kStepperH = 47.0f;
constexpr float kFooterH  = 54.0f;

enum HitId : int {
    HitNone = -1,
    HitStep1 = 1,
    HitStep2 = 2,
    HitStep3 = 3,
    HitStart = 10,
    HitSkip = 11,
    HitBack = 12,
    HitNext = 13,
    HitRecheck = 20,
    HitSupport = 21,
    HitDisableAll = 30,
    HitCardActionBase = 40, // + static_cast<int>(SoftwareTarget)
    HitToggleStartup = 50,
    HitToggleSmartFn = 51,
    HitPreviewOsd = 52,
    HitToggleOsd = 53,
    HitPosBC = 60,
    HitPosBR = 61,
    HitPosTC = 62,
    HitPosTR = 63,
    HitDoneQuickPanel = 70,
    HitDoneAbout = 71,
};

struct DisablerWorkerArgs {
    HWND notifyHwnd = nullptr;
    bool allActive = false;
    SoftwareTarget target = SoftwareTarget::Vantage;
    bool enable = false;
};

struct DisablerWorkerResult {
    SoftwareDisablerReport report{};
    wchar_t note[128] = {};
};

DWORD WINAPI DisablerWorkerProc(LPVOID param) {
    auto* args = static_cast<DisablerWorkerArgs*>(param);
    if (!args) return 0;

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    auto* res = new DisablerWorkerResult{};
    if (args->allActive) {
        SoftwareDisablerReport initial = ProbeLenovoSoftware();
        bool anyReboot = false;
        int touched = 0;
        for (size_t i = 0; i < static_cast<size_t>(SoftwareTarget::Count); ++i) {
            if (initial.items[i].status == SoftwareStatus::Enabled) {
                SoftwareActionResult ar = SetLenovoSoftwareEnabled(initial.items[i].target, false);
                if (ar.rebootRequired) anyReboot = true;
                ++touched;
            }
        }
        res->report = ProbeLenovoSoftware();
        if (touched == 0) {
            wcscpy_s(res->note, 128, L"No active Lenovo services to disable.");
        } else if (anyReboot || res->report.NeedsReboot()) {
            wcscpy_s(res->note, 128, L"Disabled; restart Windows to apply all changes.");
        } else {
            wcscpy_s(res->note, 128, L"Detected Lenovo software disabled.");
        }
    } else {
        SoftwareActionResult ar = SetLenovoSoftwareEnabled(args->target, args->enable);
        res->report = ProbeLenovoSoftware();
        wcscpy_s(res->note, 128, ar.message);
    }

    HWND targetHwnd = args->notifyHwnd;
    delete args;
    CoUninitialize();

    if (targetHwnd && IsWindow(targetHwnd)) {
        if (!PostMessageW(targetHwnd, WM_APP_DISABLER_DONE, 0, reinterpret_cast<LPARAM>(res))) {
            delete res;
        }
    } else {
        delete res;
    }
    return 0;
}

const wchar_t* SeriesDisplayName(MachineSeries s) {
    switch (s) {
        case MachineSeries::ModernLegion:
        case MachineSeries::LegacyLegion: return L"Legion Series";
        case MachineSeries::LOQ:          return L"LOQ Series";
        case MachineSeries::IdeaPad:      return L"IdeaPad Series";
        case MachineSeries::Yoga:         return L"Yoga Series";
        case MachineSeries::ThinkBook:    return L"ThinkBook Series";
        default:                          return L"Lenovo System";
    }
}

void ReadRegistryStringValue(HKEY root, const wchar_t* subKey, const wchar_t* valName, wchar_t* outBuf, DWORD cap) {
    if (!outBuf || cap == 0) return;
    outBuf[0] = L'\0';
    DWORD bytes = cap * sizeof(wchar_t);
    if (RegGetValueW(root, subKey, valName, RRF_RT_REG_SZ, nullptr, outBuf, &bytes) != ERROR_SUCCESS) {
        outBuf[0] = L'\0';
    }
}

bool ContainsWordInsensitive(const wchar_t* hay, const wchar_t* needle) {
    if (!hay || !needle || !needle[0]) return false;
    size_t hLen = wcslen(hay);
    size_t nLen = wcslen(needle);
    if (hLen < nLen) return false;
    for (size_t i = 0; i <= hLen - nLen; ++i) {
        if (_wcsnicmp(hay + i, needle, nLen) == 0) return true;
    }
    return false;
}

void ReadWindowsLabel(wchar_t* outBuf, size_t cap) {
    if (!outBuf || cap == 0) return;
    constexpr wchar_t kNtVerKey[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";

    wchar_t buildStr[32] = {};
    wchar_t dispVer[32] = {};
    ReadRegistryStringValue(HKEY_LOCAL_MACHINE, kNtVerKey, L"CurrentBuildNumber", buildStr, 32);
    if (buildStr[0] == L'\0') {
        ReadRegistryStringValue(HKEY_LOCAL_MACHINE, kNtVerKey, L"CurrentBuild", buildStr, 32);
    }
    ReadRegistryStringValue(HKEY_LOCAL_MACHINE, kNtVerKey, L"DisplayVersion", dispVer, 32);
    if (dispVer[0] == L'\0') {
        ReadRegistryStringValue(HKEY_LOCAL_MACHINE, kNtVerKey, L"ReleaseId", dispVer, 32);
    }

    int build = _wtoi(buildStr);
    const wchar_t* osVer = (build >= 22000) ? L"Windows 11" : L"Windows 10";
    if (dispVer[0] != L'\0') {
        swprintf_s(outBuf, cap, L"%ls %ls", osVer, dispVer);
    } else if (buildStr[0] != L'\0') {
        swprintf_s(outBuf, cap, L"%ls (%ls)", osVer, buildStr);
    } else {
        wcscpy_s(outBuf, cap, L"Windows");
    }
}

float MeasureTextWidth(IDWriteFactory* dw, IDWriteTextFormat* fmt, const wchar_t* text) {
    if (!dw || !fmt || !text || !text[0]) return 0.0f;
    IDWriteTextLayout* layout = nullptr;
    float w = 0.0f;
    if (SUCCEEDED(dw->CreateTextLayout(text, static_cast<UINT32>(wcslen(text)), fmt, 460.0f, 40.0f, &layout)) && layout) {
        DWRITE_TEXT_METRICS m{};
        if (SUCCEEDED(layout->GetMetrics(&m))) {
            w = m.widthIncludingTrailingWhitespace;
        }
        layout->Release();
    }
    return w;
}

void DrawTrayLMark(ID2D1Factory* factory, ID2D1RenderTarget* rt, ID2D1Brush* brush, float left, float top, float sizeDip, float strokeDip) {
    if (!rt || !brush) return;
    const float sx = sizeDip / 16.0f;
    ID2D1StrokeStyle* roundCaps = nullptr;
    if (factory) {
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
        factory->CreateStrokeStyle(&props, nullptr, 0, &roundCaps);
    }
    rt->DrawLine(D2D1::Point2F(left + 3.8f * sx, top + 3.2f * sx),
                 D2D1::Point2F(left + 3.8f * sx, top + 12.6f * sx), brush, strokeDip, roundCaps);
    rt->DrawLine(D2D1::Point2F(left + 3.8f * sx, top + 12.6f * sx),
                 D2D1::Point2F(left + 12.2f * sx, top + 12.6f * sx), brush, strokeDip, roundCaps);
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(left + 11.6f * sx, top + 4.1f * sx),
                                  1.85f * sx, 1.85f * sx), brush);
    if (roundCaps) roundCaps->Release();
}

ID2D1Bitmap* LoadAppIconBitmap(HINSTANCE hInst, ID2D1RenderTarget* rt) {
    if (!hInst || !rt) return nullptr;
    HICON hIcon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 256, 256, LR_DEFAULTCOLOR));
    if (!hIcon) {
        hIcon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR));
    }
    if (!hIcon) return nullptr;

    ID2D1Bitmap* outBmp = nullptr;
    IWICImagingFactory* wic = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_IWICImagingFactory, reinterpret_cast<void**>(&wic))) && wic) {
        IWICBitmap* wicBmp = nullptr;
        if (SUCCEEDED(wic->CreateBitmapFromHICON(hIcon, &wicBmp)) && wicBmp) {
            IWICFormatConverter* conv = nullptr;
            if (SUCCEEDED(wic->CreateFormatConverter(&conv)) && conv) {
                if (SUCCEEDED(conv->Initialize(wicBmp, GUID_WICPixelFormat32bppPBGRA,
                                               WICBitmapDitherTypeNone, nullptr, 0.0,
                                               WICBitmapPaletteTypeCustom))) {
                    rt->CreateBitmapFromWicBitmap(conv, nullptr, &outBmp);
                }
                conv->Release();
            }
            wicBmp->Release();
        }
        wic->Release();
    }
    DestroyIcon(hIcon);
    return outBmp;
}

void DrawLaptopIllustration(ID2D1Factory* factory, ID2D1RenderTarget* rt, float left, float top) {
    if (!factory || !rt) return;

    // Lid frame (x: +10..+94, y: +3..+59 inside 104x68 box)
    D2D1_ROUNDED_RECT lid = D2D1::RoundedRect(
        D2D1::RectF(left + 10.0f, top + 3.0f, left + 94.0f, top + 59.0f), 6.0f, 6.0f);
    D2D1_ROUNDED_RECT screen = D2D1::RoundedRect(
        D2D1::RectF(left + 14.0f, top + 7.0f, left + 90.0f, top + 55.0f), 3.0f, 3.0f);

    ID2D1SolidColorBrush* lidBg = nullptr;
    ID2D1SolidColorBrush* lidBorder = nullptr;
    ID2D1SolidColorBrush* scrBorder = nullptr;
    ID2D1SolidColorBrush* camBrush = nullptr;
    ID2D1SolidColorBrush* markBrush = nullptr;
    ID2D1SolidColorBrush* baseBorder = nullptr;
    ID2D1SolidColorBrush* notchBrush = nullptr;

    rt->CreateSolidColorBrush(D2D1::ColorF(0x0E0E11, 1.0f), &lidBg);
    rt->CreateSolidColorBrush(D2D1::ColorF(0x3F3F46, 1.0f), &lidBorder);
    rt->CreateSolidColorBrush(D2D1::ColorF(0x232329, 1.0f), &scrBorder);
    rt->CreateSolidColorBrush(D2D1::ColorF(0x52525B, 1.0f), &camBrush);
    rt->CreateSolidColorBrush(D2D1::ColorF(0xE4E4E7, 0.9f), &markBrush);
    rt->CreateSolidColorBrush(D2D1::ColorF(0x52525B, 1.0f), &baseBorder);
    rt->CreateSolidColorBrush(D2D1::ColorF(0x141418, 1.0f), &notchBrush);

    if (lidBg)     rt->FillRoundedRectangle(lid, lidBg);
    if (lidBorder) rt->DrawRoundedRectangle(lid, lidBorder, 1.2f);

    // Subtle dark diagonal screen gradient matching _REF ONBOARDING
    D2D1_GRADIENT_STOP scrStops[2] = {
        { 0.0f, D2D1::ColorF(0x1E1E24, 1.0f) },
        { 1.0f, D2D1::ColorF(0x111114, 1.0f) }
    };
    ID2D1GradientStopCollection* scrStopCol = nullptr;
    if (SUCCEEDED(rt->CreateGradientStopCollection(scrStops, 2, &scrStopCol)) && scrStopCol) {
        ID2D1LinearGradientBrush* scrGrad = nullptr;
        if (SUCCEEDED(rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(
                    D2D1::Point2F(left + 14.0f, top + 7.0f),
                    D2D1::Point2F(left + 90.0f, top + 55.0f)),
                scrStopCol, &scrGrad)) && scrGrad) {
            rt->FillRoundedRectangle(screen, scrGrad);
            scrGrad->Release();
        }
        scrStopCol->Release();
    }
    if (scrBorder) rt->DrawRoundedRectangle(screen, scrBorder, 0.8f);
    if (camBrush)  rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(left + 52.0f, top + 5.0f), 1.0f, 1.0f), camBrush);

    if (markBrush) {
        DrawTrayLMark(factory, rt, markBrush, left + 43.0f, top + 22.0f, 18.0f, 2.3f);
    }

    // Laptop base deck
    ID2D1PathGeometry* baseGeom = nullptr;
    if (SUCCEEDED(factory->CreatePathGeometry(&baseGeom)) && baseGeom) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(baseGeom->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(left + 2.0f, top + 59.0f), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(left + 102.0f, top + 59.0f));
            sink->AddLine(D2D1::Point2F(left + 98.5f, top + 63.5f));
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(left + 96.0f, top + 64.8f), D2D1::SizeF(3.0f, 3.0f), 0,
                                          D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->AddLine(D2D1::Point2F(left + 8.0f, top + 64.8f));
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(left + 5.5f, top + 63.5f), D2D1::SizeF(3.0f, 3.0f), 0,
                                          D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            sink->Release();

            D2D1_GRADIENT_STOP baseStops[3] = {
                { 0.0f, D2D1::ColorF(0x27272D, 1.0f) },
                { 0.5f, D2D1::ColorF(0x3A3A42, 1.0f) },
                { 1.0f, D2D1::ColorF(0x27272D, 1.0f) }
            };
            ID2D1GradientStopCollection* stopCol = nullptr;
            if (SUCCEEDED(rt->CreateGradientStopCollection(baseStops, 3, &stopCol)) && stopCol) {
                ID2D1LinearGradientBrush* baseGrad = nullptr;
                if (SUCCEEDED(rt->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(
                            D2D1::Point2F(left + 2.0f, top + 59.0f),
                            D2D1::Point2F(left + 102.0f, top + 65.0f)),
                        stopCol, &baseGrad)) && baseGrad) {
                    rt->FillGeometry(baseGeom, baseGrad);
                    baseGrad->Release();
                }
                stopCol->Release();
            }
            if (baseBorder) rt->DrawGeometry(baseGeom, baseBorder, 0.9f);
        }
        baseGeom->Release();
    }

    if (notchBrush) {
        rt->FillRoundedRectangle(D2D1::RoundedRect(
            D2D1::RectF(left + 44.0f, top + 59.0f, left + 60.0f, top + 61.0f), 1.0f, 1.0f), notchBrush);
    }

    UiSafeRelease(lidBg);
    UiSafeRelease(lidBorder);
    UiSafeRelease(scrBorder);
    UiSafeRelease(camBrush);
    UiSafeRelease(markBrush);
    UiSafeRelease(baseBorder);
    UiSafeRelease(notchBrush);
}

} // namespace

OnboardingWindow::~OnboardingWindow() {
    Shutdown();
}

bool OnboardingWindow::Init(HINSTANCE hInst, const OnboardingCallbacks& cb) {
    if (hwnd_) return true;
    hInst_ = hInst;
    cb_ = cb;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst_;
    wc.hIcon = LoadIconW(hInst_, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kOnboardingClassName;
    RegisterClassExW(&wc);

    constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    hwnd_ = CreateWindowExW(
        0,
        kOnboardingClassName,
        L"TrayLLT Setup",
        kStyle,
        CW_USEDEFAULT, CW_USEDEFAULT, 520, 480,
        nullptr, nullptr, hInst_, this);

    if (!hwnd_) return false;
    UiApplyDwmDarkWindow(hwnd_);
    return true;
}

void OnboardingWindow::Shutdown() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    ReleaseD2D();
}

void OnboardingWindow::Show(const MachineSummary& machine, const AppConfig& cfg,
                            const SoftwareDisablerReport& report, OnboardingStep initialStep) {
    if (!hwnd_) return;
    machine_ = machine;
    cfg_ = cfg;
    report_ = report;
    step_ = initialStep;
    statusNote_[0] = L'\0';
    driverOk_ = cb_.isDriverConnected ? cb_.isDriverConnected(cb_.user) : false;
    wmiOk_ = cb_.isWmiConnected ? cb_.isWmiConnected(cb_.user) : false;
    startupEnabled_ = cb_.isStartupEnabled ? cb_.isStartupEnabled(cb_.user) : false;
    RefreshSystemStrings();
    RebuildHits();

    if (!IsWindowVisible(hwnd_)) {
        UiCenterWindowForClientDip(hwnd_, kClientW, kClientH, nullptr);
    } else if (IsIconic(hwnd_)) {
        ShowWindow(hwnd_, SW_RESTORE);
    }
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void OnboardingWindow::Hide() {
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
}

bool OnboardingWindow::IsVisible() const {
    return hwnd_ && IsWindowVisible(hwnd_);
}

void OnboardingWindow::SyncConfig(const AppConfig& cfg) {
    cfg_ = cfg;
    if (IsVisible()) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void OnboardingWindow::RefreshSystemStrings() {
    wchar_t sysVer[128] = {};
    ReadRegistryStringValue(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\BIOS", L"SystemVersion", sysVer, 128);

    const wchar_t* titleSrc = machine_.productName;
    if (sysVer[0] != L'\0' && _wcsicmp(sysVer, L"None") != 0 &&
        !ContainsWordInsensitive(sysVer, L"To be filled") &&
        ContainsWordInsensitive(sysVer, L"Lenovo")) {
        titleSrc = sysVer;
    } else if (machine_.family[0] != L'\0' && ContainsWordInsensitive(machine_.family, L"Lenovo")) {
        titleSrc = machine_.family;
    } else if (sysVer[0] != L'\0' && _wcsicmp(sysVer, L"None") != 0) {
        titleSrc = sysVer;
    }
    wcscpy_s(modelDisplay_, 128, titleSrc[0] ? titleSrc : L"Lenovo PC");

    const wchar_t* mtm = machine_.productName;
    const wchar_t* seriesStr = SeriesDisplayName(machine_.series);
    if (mtm[0] != L'\0' && _wcsicmp(mtm, modelDisplay_) != 0) {
        swprintf_s(subDisplay_, 128, L"%ls \u00B7 %ls", mtm, seriesStr);
    } else {
        wcscpy_s(subDisplay_, 128, seriesStr);
    }

    ReadRegistryStringValue(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\BIOS", L"BIOSVersion", biosVersion_, 64);
    if (biosVersion_[0] == L'\0') {
        wcscpy_s(biosVersion_, 64, L"Unknown");
    }

    ReadWindowsLabel(windowsLabel_, 64);
}

LRESULT CALLBACK OnboardingWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    OnboardingWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<OnboardingWindow*>(cs->lpCreateParams);
        if (self) {
            self->hwnd_ = hwnd;
        }
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<OnboardingWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->HandleMessage(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT OnboardingWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            Render();
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, hoverId_ != HitNone ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_MOUSEMOVE:
            OnMouseMovePx(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            if (hoverId_ != HitNone) {
                hoverId_ = HitNone;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONUP:
            OnLButtonUpPx(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_CLOSE:
            FinishWizard(false);
            return 0;

        case WM_DPICHANGED:
            UiHandleDpiChanged(hwnd, rt_, wParam, lParam);
            return 0;

        case WM_APP_DISABLER_DONE: {
            auto* res = reinterpret_cast<DisablerWorkerResult*>(lParam);
            workerBusy_ = false;
            workingAll_ = false;
            busyTarget_ = -1;
            if (res) {
                report_ = res->report;
                wcscpy_s(statusNote_, 128, res->note);
                delete res;
            }
            if (cb_.onSoftwareChanged) {
                cb_.onSoftwareChanged(cb_.user);
            }
            RebuildHits();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool OnboardingWindow::EnsureD2D() {
    if (!d2dFactory_) {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2dFactory_)) || !d2dFactory_) {
            return false;
        }
    }
    if (!rt_) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        UINT w = static_cast<UINT>((std::max)(1L, rc.right - rc.left));
        UINT h = static_cast<UINT>((std::max)(1L, rc.bottom - rc.top));
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties();
        D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
            hwnd_, D2D1::SizeU(w, h), D2D1_PRESENT_OPTIONS_NONE);
        if (FAILED(d2dFactory_->CreateHwndRenderTarget(rtProps, hwndProps, &rt_)) || !rt_) {
            return false;
        }
        UINT dpi = GetDpiForWindow(hwnd_);
        if (dpi == 0) dpi = 96;
        rt_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
    }
    if (rt_ && !appIconBmp_) {
        appIconBmp_ = LoadAppIconBitmap(hInst_, rt_);
    }
    if (!dwFactory_) {
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(&dwFactory_))) || !dwFactory_) {
            return false;
        }
    }

    return UiMakeTextFormat(dwFactory_, 24.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, heroTitleFmt_) &&
           UiMakeTextFormat(dwFactory_, 19.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, modelTitleFmt_) &&
           UiMakeTextFormat(dwFactory_, 14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, headingFmt_) &&
           UiMakeTextFormat(dwFactory_, 12.0f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_LEADING, bodyFmt_) &&
           UiMakeTextFormat(dwFactory_, 12.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, bodyCenterFmt_) &&
           UiMakeTextFormat(dwFactory_, 12.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING, labelRightFmt_) &&
           UiMakeTextFormat(dwFactory_, 11.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, smallFmt_) &&
           UiMakeTextFormat(dwFactory_, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, smallCenterFmt_) &&
           UiMakeTextFormat(dwFactory_, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, btnFmt_);
}

void OnboardingWindow::ReleaseD2D() {
    icons_.Release();
    UiSafeRelease(appIconBmp_);
    UiSafeRelease(heroTitleFmt_);
    UiSafeRelease(modelTitleFmt_);
    UiSafeRelease(headingFmt_);
    UiSafeRelease(bodyFmt_);
    UiSafeRelease(bodyCenterFmt_);
    UiSafeRelease(labelRightFmt_);
    UiSafeRelease(smallFmt_);
    UiSafeRelease(smallCenterFmt_);
    UiSafeRelease(btnFmt_);
    UiSafeRelease(dwFactory_);
    UiSafeRelease(rt_);
    UiSafeRelease(d2dFactory_);
}

void OnboardingWindow::RebuildHits() {
    hitCount_ = 0;
    auto add = [&](int id, D2D1_RECT_F r) {
        if (hitCount_ < 32) {
            hits_[hitCount_++] = { id, r };
        }
    };

    if (step_ == OnboardingStep::Start) {
        add(HitStart, D2D1::RectF(143.0f, 210.0f, 361.0f, 249.0f));
        add(HitSkip,  D2D1::RectF(204.0f, 263.0f, 300.0f, 287.0f));
        return;
    }

    if (step_ == OnboardingStep::Done) {
        const float btnTop = report_.NeedsReboot() ? 228.0f : 216.0f;
        add(HitDoneQuickPanel, D2D1::RectF(143.0f, btnTop, 361.0f, btnTop + 39.0f));
        add(HitDoneAbout,      D2D1::RectF(200.0f, btnTop + 51.0f, 304.0f, btnTop + 77.0f));
        return;
    }

    // Stepper tabs
    add(HitStep1, D2D1::RectF(20.0f, 8.0f, 108.0f, 39.0f));
    add(HitStep2, D2D1::RectF(122.0f, 8.0f, 242.0f, 39.0f));
    add(HitStep3, D2D1::RectF(256.0f, 8.0f, 376.0f, 39.0f));

    // Footer buttons
    const float footerTop = kClientH - kFooterH;
    add(HitSkip, D2D1::RectF(18.0f, footerTop + 12.0f, 100.0f, footerTop + 42.0f));
    if (step_ != OnboardingStep::System) {
        add(HitBack, D2D1::RectF(330.0f, footerTop + 12.5f, 400.0f, footerTop + 41.5f));
    }
    add(HitNext, D2D1::RectF(410.0f, footerTop + 12.5f, 482.0f, footerTop + 41.5f));

    if (step_ == OnboardingStep::System) {
        if (!driverOk_) {
            add(HitSupport, D2D1::RectF(126.0f, 306.0f, 264.0f, 335.0f));
            add(HitRecheck, D2D1::RectF(274.0f, 306.0f, 378.0f, 335.0f));
        } else {
            add(HitRecheck, D2D1::RectF(200.0f, 306.0f, 304.0f, 335.0f));
        }
    } else if (step_ == OnboardingStep::Apps) {
        float y = 98.0f;
        int shown = 0;
        for (size_t i = 0; i < static_cast<size_t>(SoftwareTarget::Count); ++i) {
            if (report_.items[i].status == SoftwareStatus::NotFound) continue;
            const float cardH = (report_.items[i].status == SoftwareStatus::RebootRequired) ? 56.0f : 48.0f;
            add(HitCardActionBase + static_cast<int>(i),
                D2D1::RectF(388.0f, y + (cardH - 28.0f) * 0.5f, 468.0f, y + (cardH + 28.0f) * 0.5f));
            y += cardH + 9.0f;
            ++shown;
        }
        if (shown == 0) {
            y += 58.0f;
        }
        add(HitDisableAll, D2D1::RectF(22.0f, y + 6.0f, 174.0f, y + 35.0f));
    } else if (step_ == OnboardingStep::Preferences) {
        add(HitToggleStartup, D2D1::RectF(424.0f, 110.0f, 468.0f, 138.0f));
        add(HitToggleSmartFn, D2D1::RectF(424.0f, 168.0f, 468.0f, 196.0f));
        add(HitPreviewOsd,    D2D1::RectF(346.0f, 226.0f, 416.0f, 254.0f));
        add(HitToggleOsd,     D2D1::RectF(424.0f, 226.0f, 468.0f, 254.0f));
        add(HitPosBC,         D2D1::RectF(38.0f,  274.0f, 138.0f, 299.0f));
        add(HitPosBR,         D2D1::RectF(145.0f, 274.0f, 235.0f, 299.0f));
        add(HitPosTC,         D2D1::RectF(242.0f, 274.0f, 322.0f, 299.0f));
        add(HitPosTR,         D2D1::RectF(329.0f, 274.0f, 401.0f, 299.0f));
    }
}

void OnboardingWindow::Render() {
    if (!EnsureD2D() || !rt_) return;

    rt_->BeginDraw();
    rt_->Clear(D2D1::ColorF(0x0B0B0C, 1.0f));

    ID2D1SolidColorBrush* cardBg = nullptr;
    ID2D1SolidColorBrush* cardBorder = nullptr;
    ID2D1SolidColorBrush* hairlineBrush = nullptr;
    ID2D1SolidColorBrush* footerBg = nullptr;
    ID2D1SolidColorBrush* darkBtnBg = nullptr;
    ID2D1SolidColorBrush* darkBtnHover = nullptr;
    ID2D1SolidColorBrush* whiteBrush = nullptr;
    ID2D1SolidColorBrush* whiteHover = nullptr;
    ID2D1SolidColorBrush* darkText = nullptr;
    ID2D1SolidColorBrush* mutedBrush = nullptr;
    ID2D1SolidColorBrush* subTextBrush = nullptr;
    ID2D1SolidColorBrush* emeraldBrush = nullptr;
    ID2D1SolidColorBrush* amberBrush = nullptr;
    ID2D1SolidColorBrush* badgePassed = nullptr;

    rt_->CreateSolidColorBrush(D2D1::ColorF(0x141416, 1.0f), &cardBg);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0x26262B, 1.0f), &cardBorder);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0x1A1A1E, 1.0f), &hairlineBrush);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0x0E0E10, 1.0f), &footerBg);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0x1D1D21, 1.0f), &darkBtnBg);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0x27272A, 1.0f), &darkBtnHover);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0xF4F4F5, 1.0f), &whiteBrush);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0xE4E4E7, 1.0f), &whiteHover);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0x0B0B0C, 1.0f), &darkText);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0x71717A, 1.0f), &mutedBrush);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0xA1A1AA, 1.0f), &subTextBrush);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0x34D399, 1.0f), &emeraldBrush);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0xFCD34D, 1.0f), &amberBrush);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0x26262B, 1.0f), &badgePassed);

    auto findHitRect = [&](int id) -> D2D1_RECT_F {
        for (int i = 0; i < hitCount_; ++i) {
            if (hits_[i].id == id) return hits_[i].rect;
        }
        return D2D1::RectF(0, 0, 0, 0);
    };

    if (step_ == OnboardingStep::Start) {
        UiDrawBottomRadialGlow(d2dFactory_, rt_, D2D1::RectF(0, 0, kClientW, kClientH), 0xFFFFFF, 0.09f);

        const float textW = MeasureTextWidth(dwFactory_, heroTitleFmt_, L"TrayLLT");
        const float iconSize = 28.0f;
        const float gap = 10.0f;
        const float lockW = iconSize + gap + textW;
        const float startX = (kClientW - lockW) * 0.5f;
        if (appIconBmp_) {
            rt_->DrawBitmap(appIconBmp_,
                            D2D1::RectF(startX, 144.0f, startX + iconSize, 144.0f + iconSize),
                            1.0f,
                            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        } else if (whiteBrush) {
            DrawTrayLMark(d2dFactory_, rt_, whiteBrush, startX + 2.0f, 146.0f, 24.0f, 3.0f);
        }
        if (whiteBrush) {
            rt_->DrawTextW(L"TrayLLT", 7, heroTitleFmt_,
                           D2D1::RectF(startX + iconSize + gap, 141.0f, startX + iconSize + gap + textW + 6.0f, 175.0f),
                           whiteBrush);
        }

        D2D1_RECT_F startBtn = findHitRect(HitStart);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(startBtn, 6.0f, 6.0f),
                                  hoverId_ == HitStart ? whiteHover : whiteBrush);
        if (darkText) rt_->DrawTextW(L"Start", 5, btnFmt_, startBtn, darkText);

        D2D1_RECT_F skipRect = findHitRect(HitSkip);
        rt_->DrawTextW(L"Skip Setup", 10, smallCenterFmt_, skipRect,
                       hoverId_ == HitSkip ? whiteHover : mutedBrush);
    } else if (step_ == OnboardingStep::Done) {
        UiDrawBottomRadialGlow(d2dFactory_, rt_, D2D1::RectF(0, 0, kClientW, kClientH), 0xFFFFFF, 0.09f);

        const bool reboot = report_.NeedsReboot();
        const float titleTop = reboot ? 156.0f : 164.0f;
        if (whiteBrush) {
            rt_->DrawTextW(L"You're all set.", 15, heroTitleFmt_,
                           D2D1::RectF(40.0f, titleTop, kClientW - 40.0f, titleTop + 34.0f), whiteBrush);
        }
        if (reboot && mutedBrush) {
            rt_->DrawTextW(L"Restart Windows to finish disabling all Lenovo services.", 56, smallCenterFmt_,
                           D2D1::RectF(40.0f, titleTop + 38.0f, kClientW - 40.0f, titleTop + 58.0f), mutedBrush);
        }

        D2D1_RECT_F qpRect = findHitRect(HitDoneQuickPanel);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(qpRect, 6.0f, 6.0f),
                                  hoverId_ == HitDoneQuickPanel ? whiteHover : whiteBrush);
        if (darkText) rt_->DrawTextW(L"Open Quick Panel", 16, btnFmt_, qpRect, darkText);

        D2D1_RECT_F aboutRect = findHitRect(HitDoneAbout);
        rt_->DrawTextW(L"About TrayLLT", 13, smallCenterFmt_, aboutRect,
                       hoverId_ == HitDoneAbout ? whiteHover : mutedBrush);
    } else {
        // Stepper bar
        if (hairlineBrush) {
            rt_->DrawLine(D2D1::Point2F(0.0f, kStepperH), D2D1::Point2F(kClientW, kStepperH), hairlineBrush, 1.0f);
        }
        struct StepMeta { int num; const wchar_t* label; const wchar_t* numTxt; float badgeX; float textW; };
        const StepMeta metas[3] = {
            { 1, L"System",      L"1", 22.0f,  52.0f },
            { 2, L"Lenovo Apps", L"2", 124.0f, 84.0f },
            { 3, L"Preferences", L"3", 258.0f, 82.0f },
        };
        const int curIdx = static_cast<int>(step_);
        for (int i = 0; i < 3; ++i) {
            const StepMeta& m = metas[i];
            bool active = (curIdx == m.num);
            bool passed = (curIdx > m.num);
            D2D1_ROUNDED_RECT badge = D2D1::RoundedRect(
                D2D1::RectF(m.badgeX, 13.5f, m.badgeX + 20.0f, 33.5f), 10.0f, 10.0f);
            if (active) {
                rt_->FillRoundedRectangle(badge, whiteBrush);
                rt_->DrawTextW(m.numTxt, 1, smallCenterFmt_, badge.rect, darkText);
            } else if (passed) {
                rt_->FillRoundedRectangle(badge, badgePassed);
                icons_.Draw(d2dFactory_, rt_, LucideIcon::Check, m.badgeX + 4.5f, 18.0f, 11.0f, whiteBrush, 1.8f);
            } else {
                rt_->FillRoundedRectangle(badge, cardBg);
                rt_->DrawRoundedRectangle(badge, cardBorder, 1.0f);
                rt_->DrawTextW(m.numTxt, 1, smallCenterFmt_, badge.rect, mutedBrush);
            }

            ID2D1Brush* labelBrush = active ? static_cast<ID2D1Brush*>(whiteBrush)
                                   : passed ? static_cast<ID2D1Brush*>(subTextBrush)
                                            : static_cast<ID2D1Brush*>(mutedBrush);
            rt_->DrawTextW(m.label, static_cast<UINT32>(wcslen(m.label)),
                           active ? btnFmt_ : bodyFmt_,
                           D2D1::RectF(m.badgeX + 27.0f, 13.0f, m.badgeX + 27.0f + m.textW, 34.0f),
                           labelBrush);
            if (i < 2) {
                float chevX = m.badgeX + 27.0f + m.textW + 6.0f;
                rt_->DrawTextW(L"\u203A", 1, bodyFmt_,
                               D2D1::RectF(chevX, 12.0f, chevX + 12.0f, 33.0f), cardBorder);
            }
        }

        if (step_ == OnboardingStep::System) {
            DrawLaptopIllustration(d2dFactory_, rt_, (kClientW - 104.0f) * 0.5f, 70.0f);

            if (whiteBrush) {
                rt_->DrawTextW(modelDisplay_, static_cast<UINT32>(wcslen(modelDisplay_)), modelTitleFmt_,
                               D2D1::RectF(24.0f, 144.0f, kClientW - 24.0f, 170.0f), whiteBrush);
            }
            if (mutedBrush) {
                rt_->DrawTextW(subDisplay_, static_cast<UINT32>(wcslen(subDisplay_)), bodyCenterFmt_,
                               D2D1::RectF(24.0f, 170.0f, kClientW - 24.0f, 189.0f), mutedBrush);
            }

            auto drawSpecRow = [&](float y, const wchar_t* key, const wchar_t* val,
                                   bool withIcon, bool iconOk) {
                rt_->DrawTextW(key, static_cast<UINT32>(wcslen(key)), labelRightFmt_,
                               D2D1::RectF(96.0f, y, 224.0f, y + 20.0f), mutedBrush);
                float valLeft = 238.0f;
                ID2D1Brush* valBrush = whiteHover;
                if (withIcon) {
                    ID2D1Brush* icBrush = iconOk ? emeraldBrush : amberBrush;
                    icons_.Draw(d2dFactory_, rt_,
                                iconOk ? LucideIcon::Check : LucideIcon::TriangleAlert,
                                valLeft, y + 3.5f, 13.0f, icBrush, 1.7f);
                    valLeft += 18.0f;
                    valBrush = icBrush;
                }
                rt_->DrawTextW(val, static_cast<UINT32>(wcslen(val)), bodyFmt_,
                               D2D1::RectF(valLeft, y, 420.0f, y + 20.0f), valBrush);
            };

            drawSpecRow(206.0f, L"BIOS", biosVersion_, false, true);
            drawSpecRow(229.0f, L"Windows", windowsLabel_, false, true);
            drawSpecRow(252.0f, L"EnergyDrv", driverOk_ ? L"Connected" : L"Missing", true, driverOk_);
            drawSpecRow(275.0f, L"ACPI / WMI", wmiOk_ ? L"Ready" : L"Unavailable", true, wmiOk_);

            if (!driverOk_) {
                D2D1_RECT_F supRect = findHitRect(HitSupport);
                rt_->FillRoundedRectangle(D2D1::RoundedRect(supRect, 6.0f, 6.0f),
                                          hoverId_ == HitSupport ? whiteHover : whiteBrush);
                icons_.Draw(d2dFactory_, rt_, LucideIcon::ExternalLink, supRect.left + 12.0f, supRect.top + 8.0f, 13.0f, darkText, 1.7f);
                rt_->DrawTextW(L"Lenovo Support", 14, btnFmt_,
                               D2D1::RectF(supRect.left + 26.0f, supRect.top, supRect.right - 8.0f, supRect.bottom), darkText);
            }

            D2D1_RECT_F recRect = findHitRect(HitRecheck);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(recRect, 6.0f, 6.0f),
                                      hoverId_ == HitRecheck ? darkBtnHover : darkBtnBg);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(recRect, 6.0f, 6.0f), cardBorder, 1.0f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::RefreshCw, recRect.left + 14.0f, recRect.top + 8.0f, 13.0f, subTextBrush, 1.6f);
            rt_->DrawTextW(L"Re-check", 8, bodyFmt_,
                           D2D1::RectF(recRect.left + 32.0f, recRect.top, recRect.right - 8.0f, recRect.bottom), whiteHover);

            if (statusNote_[0] != L'\0' && mutedBrush) {
                rt_->DrawTextW(statusNote_, static_cast<UINT32>(wcslen(statusNote_)), smallCenterFmt_,
                               D2D1::RectF(24.0f, 344.0f, kClientW - 24.0f, 366.0f), mutedBrush);
            }
        } else if (step_ == OnboardingStep::Apps) {
            rt_->DrawTextW(L"Disable Conflicting Lenovo Software", 35, headingFmt_,
                           D2D1::RectF(22.0f, 66.0f, 482.0f, 88.0f), whiteBrush);

            float y = 98.0f;
            int shown = 0;
            for (size_t i = 0; i < static_cast<size_t>(SoftwareTarget::Count); ++i) {
                const SoftwareItemState& item = report_.items[i];
                if (item.status == SoftwareStatus::NotFound) continue;

                const bool isReboot = (item.status == SoftwareStatus::RebootRequired);
                const bool isEnabled = (item.status == SoftwareStatus::Enabled);
                const bool isCardBusy = workerBusy_ && (workingAll_ || busyTarget_ == static_cast<int>(i));
                const float cardH = isReboot ? 56.0f : 48.0f;

                D2D1_ROUNDED_RECT card = D2D1::RoundedRect(D2D1::RectF(22.0f, y, 482.0f, y + cardH), 8.0f, 8.0f);
                rt_->FillRoundedRectangle(card, cardBg);
                rt_->DrawRoundedRectangle(card, cardBorder, 1.0f);

                if (isCardBusy) {
                    icons_.Draw(d2dFactory_, rt_, LucideIcon::RefreshCw, 38.0f, y + (cardH - 16.0f) * 0.5f, 16.0f, mutedBrush, 1.6f);
                } else if (isEnabled) {
                    icons_.Draw(d2dFactory_, rt_, LucideIcon::Circle, 38.0f, y + (cardH - 16.0f) * 0.5f, 16.0f, mutedBrush, 1.6f);
                } else {
                    icons_.Draw(d2dFactory_, rt_, LucideIcon::CircleCheck, 38.0f, y + (cardH - 16.0f) * 0.5f, 16.0f, emeraldBrush, 1.6f);
                }

                if (isReboot) {
                    rt_->DrawTextW(item.displayName, static_cast<UINT32>(wcslen(item.displayName)), bodyFmt_,
                                   D2D1::RectF(66.0f, y + 8.0f, 376.0f, y + 28.0f), whiteBrush);
                    rt_->DrawTextW(L"Restart required", 16, smallFmt_,
                                   D2D1::RectF(66.0f, y + 28.0f, 376.0f, y + 46.0f), mutedBrush);
                } else {
                    rt_->DrawTextW(item.displayName, static_cast<UINT32>(wcslen(item.displayName)), bodyFmt_,
                                   D2D1::RectF(66.0f, y, 376.0f, y + cardH), whiteBrush);
                }

                int hitId = HitCardActionBase + static_cast<int>(i);
                D2D1_RECT_F btnR = findHitRect(hitId);
                bool hov = (hoverId_ == hitId) && !workerBusy_;
                if (isCardBusy) {
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(btnR, 6.0f, 6.0f), darkBtnBg);
                    rt_->DrawRoundedRectangle(D2D1::RoundedRect(btnR, 6.0f, 6.0f), cardBorder, 1.0f);
                    rt_->DrawTextW(L"...", 3, bodyCenterFmt_, btnR, mutedBrush);
                } else if (isEnabled) {
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(btnR, 6.0f, 6.0f), hov ? whiteHover : whiteBrush);
                    rt_->DrawTextW(L"Disable", 7, btnFmt_, btnR, darkText);
                } else {
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(btnR, 6.0f, 6.0f), hov ? darkBtnHover : darkBtnBg);
                    rt_->DrawRoundedRectangle(D2D1::RoundedRect(btnR, 6.0f, 6.0f), cardBorder, 1.0f);
                    rt_->DrawTextW(L"Re-enable", 9, bodyCenterFmt_, btnR, whiteHover);
                }

                y += cardH + 9.0f;
                ++shown;
            }

            if (shown == 0) {
                D2D1_ROUNDED_RECT emptyCard = D2D1::RoundedRect(D2D1::RectF(22.0f, y, 482.0f, y + 50.0f), 8.0f, 8.0f);
                rt_->FillRoundedRectangle(emptyCard, cardBg);
                rt_->DrawRoundedRectangle(emptyCard, cardBorder, 1.0f);
                rt_->DrawTextW(L"No conflicting Lenovo apps detected.", 36, bodyCenterFmt_, emptyCard.rect, subTextBrush);
                y += 58.0f;
            }

            D2D1_RECT_F allBtn = findHitRect(HitDisableAll);
            const bool canDisableAll = !workerBusy_ && report_.HasAnyActiveConflict();
            if (canDisableAll) {
                rt_->FillRoundedRectangle(D2D1::RoundedRect(allBtn, 6.0f, 6.0f),
                                          hoverId_ == HitDisableAll ? whiteHover : whiteBrush);
                rt_->DrawTextW(L"Disable All Detected", 20, btnFmt_, allBtn, darkText);
            } else {
                rt_->FillRoundedRectangle(D2D1::RoundedRect(allBtn, 6.0f, 6.0f), darkBtnBg);
                rt_->DrawRoundedRectangle(D2D1::RoundedRect(allBtn, 6.0f, 6.0f), cardBorder, 1.0f);
                const wchar_t* lbl = (workerBusy_ && workingAll_) ? L"Disabling..." : L"Disable All Detected";
                rt_->DrawTextW(lbl, static_cast<UINT32>(wcslen(lbl)), smallCenterFmt_, allBtn, mutedBrush);
            }

            if (statusNote_[0] != L'\0' && mutedBrush) {
                rt_->DrawTextW(statusNote_, static_cast<UINT32>(wcslen(statusNote_)), bodyFmt_,
                               D2D1::RectF(186.0f, allBtn.top, 482.0f, allBtn.bottom), mutedBrush);
            }
        } else if (step_ == OnboardingStep::Preferences) {
            rt_->DrawTextW(L"Preferences", 11, headingFmt_,
                           D2D1::RectF(22.0f, 66.0f, 482.0f, 88.0f), whiteBrush);

            auto drawTogglePill = [&](int hitId, bool on) {
                D2D1_RECT_F r = findHitRect(hitId);
                bool hov = (hoverId_ == hitId);
                if (on) {
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(r, 6.0f, 6.0f), hov ? whiteHover : whiteBrush);
                    rt_->DrawTextW(L"On", 2, btnFmt_, r, darkText);
                } else {
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(r, 6.0f, 6.0f), hov ? darkBtnHover : darkBtnBg);
                    rt_->DrawRoundedRectangle(D2D1::RoundedRect(r, 6.0f, 6.0f), cardBorder, 1.0f);
                    rt_->DrawTextW(L"Off", 3, bodyCenterFmt_, r, subTextBrush);
                }
            };

            // Card 1: Run at Windows Startup
            D2D1_ROUNDED_RECT c1 = D2D1::RoundedRect(D2D1::RectF(22.0f, 100.0f, 482.0f, 148.0f), 8.0f, 8.0f);
            rt_->FillRoundedRectangle(c1, cardBg);
            rt_->DrawRoundedRectangle(c1, cardBorder, 1.0f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::Power, 38.0f, 116.5f, 15.0f, subTextBrush, 1.6f);
            rt_->DrawTextW(L"Run at Windows Startup", 22, bodyFmt_,
                           D2D1::RectF(63.0f, 100.0f, 400.0f, 148.0f), whiteBrush);
            drawTogglePill(HitToggleStartup, startupEnabled_);

            // Card 2: Smart Fn Lock
            D2D1_ROUNDED_RECT c2 = D2D1::RoundedRect(D2D1::RectF(22.0f, 158.0f, 482.0f, 206.0f), 8.0f, 8.0f);
            rt_->FillRoundedRectangle(c2, cardBg);
            rt_->DrawRoundedRectangle(c2, cardBorder, 1.0f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::Keyboard, 38.0f, 174.5f, 15.0f, subTextBrush, 1.6f);
            rt_->DrawTextW(L"Smart Fn Lock", 13, bodyFmt_,
                           D2D1::RectF(63.0f, 158.0f, 400.0f, 206.0f), whiteBrush);
            drawTogglePill(HitToggleSmartFn, cfg_.smartFnEnabled);

            // Card 3: OSD Notifications
            D2D1_ROUNDED_RECT c3 = D2D1::RoundedRect(D2D1::RectF(22.0f, 216.0f, 482.0f, 310.0f), 8.0f, 8.0f);
            rt_->FillRoundedRectangle(c3, cardBg);
            rt_->DrawRoundedRectangle(c3, cardBorder, 1.0f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::Bell, 38.0f, 232.5f, 15.0f, subTextBrush, 1.6f);
            rt_->DrawTextW(L"OSD Notifications", 17, bodyFmt_,
                           D2D1::RectF(63.0f, 216.0f, 336.0f, 264.0f), whiteBrush);

            D2D1_RECT_F prevR = findHitRect(HitPreviewOsd);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(prevR, 6.0f, 6.0f),
                                      hoverId_ == HitPreviewOsd ? darkBtnHover : darkBtnBg);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(prevR, 6.0f, 6.0f), cardBorder, 1.0f);
            rt_->DrawTextW(L"Preview", 7, bodyCenterFmt_, prevR, whiteHover);
            drawTogglePill(HitToggleOsd, cfg_.showNotifications);

            rt_->DrawLine(D2D1::Point2F(38.0f, 264.0f), D2D1::Point2F(466.0f, 264.0f), hairlineBrush, 1.0f);

            struct PosMeta { int hitId; OsdPosition pos; const wchar_t* label; };
            const PosMeta posList[4] = {
                { HitPosBC, OsdPosition::BottomCenter, L"Bottom Center" },
                { HitPosBR, OsdPosition::BottomRight,  L"Bottom Right" },
                { HitPosTC, OsdPosition::TopCenter,    L"Top Center" },
                { HitPosTR, OsdPosition::TopRight,     L"Top Right" },
            };
            for (const auto& pm : posList) {
                D2D1_RECT_F r = findHitRect(pm.hitId);
                bool sel = (cfg_.notificationPosition == pm.pos);
                bool hov = (hoverId_ == pm.hitId);
                if (sel) {
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(r, 5.0f, 5.0f), whiteBrush);
                    rt_->DrawTextW(pm.label, static_cast<UINT32>(wcslen(pm.label)), btnFmt_, r, darkText);
                } else {
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(r, 5.0f, 5.0f), hov ? darkBtnBg : cardBg);
                    rt_->DrawRoundedRectangle(D2D1::RoundedRect(r, 5.0f, 5.0f), cardBorder, 1.0f);
                    rt_->DrawTextW(pm.label, static_cast<UINT32>(wcslen(pm.label)), smallCenterFmt_, r,
                                   hov ? whiteBrush : subTextBrush);
                }
            }
        }

        // Footer bar
        const float footerTop = kClientH - kFooterH;
        if (footerBg) {
            rt_->FillRectangle(D2D1::RectF(0.0f, footerTop, kClientW, kClientH), footerBg);
        }
        if (hairlineBrush) {
            rt_->DrawLine(D2D1::Point2F(0.0f, footerTop), D2D1::Point2F(kClientW, footerTop), hairlineBrush, 1.0f);
        }

        D2D1_RECT_F skipR = findHitRect(HitSkip);
        rt_->DrawTextW(L"Skip Setup", 10, bodyFmt_,
                       D2D1::RectF(skipR.left + 4.0f, skipR.top, skipR.right, skipR.bottom),
                       hoverId_ == HitSkip ? whiteHover : mutedBrush);

        if (step_ != OnboardingStep::System) {
            D2D1_RECT_F backR = findHitRect(HitBack);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(backR, 6.0f, 6.0f),
                                      hoverId_ == HitBack ? darkBtnHover : darkBtnBg);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(backR, 6.0f, 6.0f), cardBorder, 1.0f);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::ArrowLeft, backR.left + 10.0f, backR.top + 8.0f, 13.0f, whiteBrush, 1.7f);
            rt_->DrawTextW(L"Back", 4, bodyFmt_,
                           D2D1::RectF(backR.left + 27.0f, backR.top, backR.right - 6.0f, backR.bottom), whiteBrush);
        }

        D2D1_RECT_F nextR = findHitRect(HitNext);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(nextR, 6.0f, 6.0f),
                                  hoverId_ == HitNext ? whiteHover : whiteBrush);
        rt_->DrawTextW(L"Next", 4, btnFmt_,
                       D2D1::RectF(nextR.left + 8.0f, nextR.top, nextR.right - 22.0f, nextR.bottom), darkText);
        icons_.Draw(d2dFactory_, rt_, LucideIcon::ArrowRight, nextR.right - 22.0f, nextR.top + 8.0f, 13.0f, darkText, 1.8f);
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        ReleaseD2D();
    }

    UiSafeRelease(cardBg);
    UiSafeRelease(cardBorder);
    UiSafeRelease(hairlineBrush);
    UiSafeRelease(footerBg);
    UiSafeRelease(darkBtnBg);
    UiSafeRelease(darkBtnHover);
    UiSafeRelease(whiteBrush);
    UiSafeRelease(whiteHover);
    UiSafeRelease(darkText);
    UiSafeRelease(mutedBrush);
    UiSafeRelease(subTextBrush);
    UiSafeRelease(emeraldBrush);
    UiSafeRelease(amberBrush);
    UiSafeRelease(badgePassed);
}

int OnboardingWindow::HitTestDip(float dx, float dy) const {
    for (int i = 0; i < hitCount_; ++i) {
        if (UiPointInRectF(dx, dy, hits_[i].rect)) {
            return hits_[i].id;
        }
    }
    return HitNone;
}

void OnboardingWindow::OnMouseMovePx(int px, int py) {
    if (!trackingMouse_) {
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd_;
        TrackMouseEvent(&tme);
        trackingMouse_ = true;
    }

    UINT dpi = GetDpiForWindow(hwnd_);
    if (dpi == 0) dpi = 96;
    const float scale = static_cast<float>(dpi) / 96.0f;
    int hit = HitTestDip(static_cast<float>(px) / scale, static_cast<float>(py) / scale);
    if (hit != hoverId_) {
        hoverId_ = hit;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void OnboardingWindow::OnLButtonUpPx(int px, int py) {
    UINT dpi = GetDpiForWindow(hwnd_);
    if (dpi == 0) dpi = 96;
    const float scale = static_cast<float>(dpi) / 96.0f;
    int hit = HitTestDip(static_cast<float>(px) / scale, static_cast<float>(py) / scale);
    if (hit == HitNone) return;

    switch (hit) {
        case HitStep1:
        case HitStep2:
        case HitStep3:
            step_ = static_cast<OnboardingStep>(hit);
            statusNote_[0] = L'\0';
            RebuildHits();
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;

        case HitStart:
            step_ = OnboardingStep::System;
            statusNote_[0] = L'\0';
            RebuildHits();
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;

        case HitSkip:
            FinishWizard(false);
            break;

        case HitBack:
            if (step_ == OnboardingStep::Apps) step_ = OnboardingStep::System;
            else if (step_ == OnboardingStep::Preferences) step_ = OnboardingStep::Apps;
            statusNote_[0] = L'\0';
            RebuildHits();
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;

        case HitNext:
            if (step_ == OnboardingStep::System) step_ = OnboardingStep::Apps;
            else if (step_ == OnboardingStep::Apps) step_ = OnboardingStep::Preferences;
            else if (step_ == OnboardingStep::Preferences) step_ = OnboardingStep::Done;
            statusNote_[0] = L'\0';
            RebuildHits();
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;

        case HitRecheck:
            driverOk_ = cb_.recheckDriver ? cb_.recheckDriver(cb_.user) : false;
            wmiOk_ = cb_.isWmiConnected ? cb_.isWmiConnected(cb_.user) : false;
            wcscpy_s(statusNote_, 128, driverOk_ ? L"EnergyDrv connected." : L"EnergyDrv still missing.");
            RebuildHits();
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;

        case HitSupport:
            ShellExecuteW(hwnd_, L"open", L"https://pcsupport.lenovo.com/", nullptr, nullptr, SW_SHOWNORMAL);
            wcscpy_s(statusNote_, 128, L"Opened pcsupport.lenovo.com.");
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;

        case HitDisableAll:
            if (!workerBusy_ && report_.HasAnyActiveConflict()) {
                StartSoftwareWorker(true, SoftwareTarget::Vantage, false);
            }
            break;

        case HitToggleStartup:
            if (cb_.setStartupEnabled) {
                if (cb_.setStartupEnabled(cb_.user, !startupEnabled_)) {
                    startupEnabled_ = !startupEnabled_;
                }
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;

        case HitToggleSmartFn:
            cfg_.smartFnEnabled = !cfg_.smartFnEnabled;
            if (cb_.onSmartFnToggled) cb_.onSmartFnToggled(cb_.user, cfg_.smartFnEnabled);
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;

        case HitPreviewOsd:
            if (!cfg_.showNotifications) {
                cfg_.showNotifications = true;
                if (cb_.onOsdToggled) cb_.onOsdToggled(cb_.user, true);
            }
            if (cb_.onPreviewOsd) cb_.onPreviewOsd(cb_.user);
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;

        case HitToggleOsd:
            cfg_.showNotifications = !cfg_.showNotifications;
            if (cb_.onOsdToggled) cb_.onOsdToggled(cb_.user, cfg_.showNotifications);
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;

        case HitPosBC:
        case HitPosBR:
        case HitPosTC:
        case HitPosTR: {
            OsdPosition pos = (hit == HitPosBR) ? OsdPosition::BottomRight
                            : (hit == HitPosTC) ? OsdPosition::TopCenter
                            : (hit == HitPosTR) ? OsdPosition::TopRight
                                                : OsdPosition::BottomCenter;
            cfg_.notificationPosition = pos;
            if (!cfg_.showNotifications) {
                cfg_.showNotifications = true;
                if (cb_.onOsdToggled) cb_.onOsdToggled(cb_.user, true);
            }
            if (cb_.onOsdPositionChanged) cb_.onOsdPositionChanged(cb_.user, pos);
            if (cb_.onPreviewOsd) cb_.onPreviewOsd(cb_.user);
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;
        }

        case HitDoneQuickPanel:
            FinishWizard(true);
            break;

        case HitDoneAbout:
            if (cb_.onOpenAbout) {
                cb_.onOpenAbout(cb_.user, hwnd_);
            }
            break;

        default:
            if (hit >= HitCardActionBase && hit < HitCardActionBase + static_cast<int>(SoftwareTarget::Count)) {
                if (!workerBusy_) {
                    int idx = hit - HitCardActionBase;
                    bool enable = (report_.items[idx].status != SoftwareStatus::Enabled);
                    StartSoftwareWorker(false, static_cast<SoftwareTarget>(idx), enable);
                }
            }
            break;
    }
}

void OnboardingWindow::StartSoftwareWorker(bool allActive, SoftwareTarget target, bool enable) {
    auto* args = new DisablerWorkerArgs{};
    args->notifyHwnd = hwnd_;
    args->allActive = allActive;
    args->target = target;
    args->enable = enable;

    workerBusy_ = true;
    workingAll_ = allActive;
    busyTarget_ = allActive ? -1 : static_cast<int>(target);
    statusNote_[0] = L'\0';
    InvalidateRect(hwnd_, nullptr, FALSE);

    HANDLE hThread = CreateThread(nullptr, 0, DisablerWorkerProc, args, 0, nullptr);
    if (hThread) {
        CloseHandle(hThread);
    } else {
        delete args;
        workerBusy_ = false;
        workingAll_ = false;
        busyTarget_ = -1;
    }
}

void OnboardingWindow::FinishWizard(bool openQuickPanel) {
    Hide();
    if (cb_.onCompleted) {
        cb_.onCompleted(cb_.user, openQuickPanel);
    }
}
