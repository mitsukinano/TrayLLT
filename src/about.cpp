#include "about.h"
#include "resource_ids.h"
#include "ui_common.h"

#include <shellapi.h>
#include <wincodec.h>
#include <winhttp.h>
#include <windowsx.h>
#include <algorithm>
#include <cstring>
#include <cwchar>

namespace {

constexpr wchar_t kAboutClassName[] = L"TrayLLT_AboutWindowClass";
constexpr UINT WM_APP_AVATAR_READY = WM_APP + 62;

constexpr float kAboutClientW = 360.0f;
constexpr float kAboutClientH = 374.0f;

constexpr wchar_t kAppVersionText[] = L"v0.3.0";
constexpr wchar_t kAuthorHandle[]   = L"@mitsukinano";
constexpr wchar_t kRepoSlug[]       = L"mitsukinano/TrayLLT";
constexpr wchar_t kLicenseText[]    = L"GPL-3.0";
constexpr wchar_t kAuthorUrl[]      = L"https://github.com/mitsukinano";
constexpr wchar_t kRepoUrl[]        = L"https://github.com/mitsukinano/TrayLLT";

enum AboutHitId : int {
    HitNone = -1,
    HitDevUrl = 1,
    HitRepoUrl = 2,
};

bool BuildCachedAvatarPath(wchar_t* outPath, DWORD cap, bool createDir) {
    if (!outPath || cap == 0) return false;
    outPath[0] = L'\0';
    wchar_t localApp[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;

    wchar_t dir[MAX_PATH] = {};
    swprintf_s(dir, MAX_PATH, L"%ls\\TrayLLT", localApp);
    if (createDir) {
        CreateDirectoryW(dir, nullptr);
    }
    swprintf_s(outPath, cap, L"%ls\\author_avatar.png", dir);
    return true;
}

bool HasValidImageMagic(const uint8_t* data, DWORD len) {
    if (!data || len < 12) return false;
    // PNG
    if (data[0] == 0x89 && data[1] == 0x50 && data[2] == 0x4E && data[3] == 0x47) return true;
    // JPEG
    if (data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) return true;
    // RIFF/WEBP
    if (data[0] == 'R' && data[1] == 'I' && data[2] == 'F' && data[3] == 'F') return true;
    return false;
}

ID2D1Bitmap* DecodeBytesToD2DBitmap(ID2D1RenderTarget* rt, const uint8_t* bytes, DWORD len) {
    if (!rt || !bytes || len == 0) return nullptr;

    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IWICImagingFactory, reinterpret_cast<void**>(&wic))) || !wic) {
        return nullptr;
    }

    ID2D1Bitmap* bmp = nullptr;
    IWICStream* stream = nullptr;
    if (SUCCEEDED(wic->CreateStream(&stream)) && stream) {
        if (SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes), len))) {
            IWICBitmapDecoder* decoder = nullptr;
            if (SUCCEEDED(wic->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) && decoder) {
                IWICBitmapFrameDecode* frame = nullptr;
                if (SUCCEEDED(decoder->GetFrame(0, &frame)) && frame) {
                    IWICFormatConverter* conv = nullptr;
                    if (SUCCEEDED(wic->CreateFormatConverter(&conv)) && conv) {
                        if (SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppPBGRA,
                                                       WICBitmapDitherTypeNone, nullptr, 0.0,
                                                       WICBitmapPaletteTypeCustom))) {
                            rt->CreateBitmapFromWicBitmap(conv, nullptr, &bmp);
                        }
                        conv->Release();
                    }
                    frame->Release();
                }
                decoder->Release();
            }
        }
        stream->Release();
    }

    wic->Release();
    return bmp;
}

bool ReadFileCapped(const wchar_t* path, uint8_t*& outBuf, DWORD& outLen) {
    outBuf = nullptr;
    outLen = 0;
    HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hFile, &sz) || sz.QuadPart <= 12 || sz.QuadPart > 2 * 1024 * 1024) {
        CloseHandle(hFile);
        return false;
    }

    DWORD bytesToRead = static_cast<DWORD>(sz.QuadPart);
    auto* buf = static_cast<uint8_t*>(HeapAlloc(GetProcessHeap(), 0, bytesToRead));
    DWORD read = 0;
    bool ok = buf && ReadFile(hFile, buf, bytesToRead, &read, nullptr) && read == bytesToRead && HasValidImageMagic(buf, read);
    CloseHandle(hFile);

    if (!ok) {
        if (buf) HeapFree(GetProcessHeap(), 0, buf);
        return false;
    }

    outBuf = buf;
    outLen = read;
    return true;
}

DWORD WINAPI AvatarSyncWorkerProc(LPVOID param) {
    HWND notifyHwnd = reinterpret_cast<HWND>(param);

    HINTERNET hSession = WinHttpOpen(
        L"TrayLLT/0.3",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) {
        hSession = WinHttpOpen(
            L"TrayLLT/0.3",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
    }
    if (!hSession) return 0;

    WinHttpSetTimeouts(hSession, 4000, 4000, 4000, 6000);

    HINTERNET hConnect = WinHttpConnect(hSession, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = hConnect ? WinHttpOpenRequest(
        hConnect, L"GET", L"/mitsukinano.png?size=200",
        nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;

    bool savedUpdated = false;
    if (hRequest) {
        DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

        if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(hRequest, nullptr)) {
            DWORD statusCode = 0;
            DWORD statusSize = sizeof(statusCode);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, nullptr);

            if (statusCode == 200) {
                constexpr DWORD kMaxAvatarBytes = 1024u * 1024u;
                auto* buf = static_cast<uint8_t*>(HeapAlloc(GetProcessHeap(), 0, kMaxAvatarBytes));
                DWORD totalRead = 0;
                if (buf) {
                    DWORD avail = 0;
                    while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                        if (totalRead + avail > kMaxAvatarBytes) {
                            totalRead = 0;
                            break;
                        }
                        DWORD chunk = 0;
                        if (!WinHttpReadData(hRequest, buf + totalRead, avail, &chunk) || chunk == 0) {
                            break;
                        }
                        totalRead += chunk;
                    }

                    if (totalRead > 16 && HasValidImageMagic(buf, totalRead)) {
                        wchar_t finalPath[MAX_PATH] = {};
                        if (BuildCachedAvatarPath(finalPath, MAX_PATH, true)) {
                            wchar_t tmpPath[MAX_PATH] = {};
                            swprintf_s(tmpPath, MAX_PATH, L"%ls.tmp", finalPath);
                            HANDLE hOut = CreateFileW(tmpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                                      FILE_ATTRIBUTE_NORMAL, nullptr);
                            if (hOut != INVALID_HANDLE_VALUE) {
                                DWORD written = 0;
                                bool wrote = WriteFile(hOut, buf, totalRead, &written, nullptr) && written == totalRead;
                                CloseHandle(hOut);
                                if (wrote) {
                                    savedUpdated = (MoveFileExW(tmpPath, finalPath, MOVEFILE_REPLACE_EXISTING) != FALSE);
                                }
                                if (!savedUpdated) {
                                    DeleteFileW(tmpPath);
                                }
                            }
                        }
                    }
                    HeapFree(GetProcessHeap(), 0, buf);
                }
            }
        }
        WinHttpCloseHandle(hRequest);
    }
    if (hConnect) WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    if (savedUpdated && notifyHwnd && IsWindow(notifyHwnd)) {
        PostMessageW(notifyHwnd, WM_APP_AVATAR_READY, 0, 0);
    }
    return 0;
}

} // namespace

AboutWindow::~AboutWindow() {
    Shutdown();
}

bool AboutWindow::Init(HINSTANCE hInst) {
    if (hwnd_) return true;
    hInst_ = hInst;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst_;
    wc.hIcon = LoadIconW(hInst_, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kAboutClassName;
    RegisterClassExW(&wc);

    constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    hwnd_ = CreateWindowExW(
        0,
        kAboutClassName,
        L"About TrayLLT",
        kStyle,
        CW_USEDEFAULT, CW_USEDEFAULT, 376, 412,
        nullptr, nullptr, hInst_, this);

    if (!hwnd_) return false;
    UiApplyDwmDarkWindow(hwnd_);
    RebuildHits();
    return true;
}

void AboutWindow::Shutdown() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    ReleaseD2D();
}

void AboutWindow::Show(HWND ownerHwnd) {
    if (!hwnd_) return;
    if (!IsWindowVisible(hwnd_)) {
        UiCenterWindowForClientDip(hwnd_, kAboutClientW, kAboutClientH, ownerHwnd);
    }
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
    StartAvatarSyncIfNeeded();
}

void AboutWindow::Hide() {
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
}

bool AboutWindow::IsVisible() const {
    return hwnd_ && IsWindowVisible(hwnd_);
}

void AboutWindow::StartAvatarSyncIfNeeded() {
    if (avatarSyncStarted_ || !hwnd_) return;
    avatarSyncStarted_ = true;
    HANDLE hThread = CreateThread(nullptr, 0, AvatarSyncWorkerProc, hwnd_, 0, nullptr);
    if (hThread) {
        CloseHandle(hThread);
    } else {
        avatarSyncStarted_ = false;
    }
}

void AboutWindow::EnsureAvatarBitmap() {
    if (!rt_ || (!avatarDirty_ && avatarBmp_)) return;
    UiSafeRelease(avatarBmp_);
    avatarDirty_ = false;

    wchar_t cachedPath[MAX_PATH] = {};
    if (BuildCachedAvatarPath(cachedPath, MAX_PATH, false)) {
        uint8_t* diskBytes = nullptr;
        DWORD diskLen = 0;
        if (ReadFileCapped(cachedPath, diskBytes, diskLen)) {
            avatarBmp_ = DecodeBytesToD2DBitmap(rt_, diskBytes, diskLen);
            HeapFree(GetProcessHeap(), 0, diskBytes);
            if (avatarBmp_) return;
        }
    }

    HRSRC res = FindResourceW(hInst_, MAKEINTRESOURCEW(IDR_AUTHOR_AVATAR), RT_RCDATA);
    if (!res) return;
    DWORD resLen = SizeofResource(hInst_, res);
    HGLOBAL hMem = LoadResource(hInst_, res);
    const void* resPtr = hMem ? LockResource(hMem) : nullptr;
    if (resPtr && resLen > 0) {
        avatarBmp_ = DecodeBytesToD2DBitmap(rt_, static_cast<const uint8_t*>(resPtr), resLen);
    }
}

void AboutWindow::RebuildHits() {
    hitCount_ = 0;
    hits_[hitCount_++] = { HitDevUrl,  D2D1::RectF(150.0f, 250.0f, 326.0f, 274.0f) };
    hits_[hitCount_++] = { HitRepoUrl, D2D1::RectF(150.0f, 278.0f, 326.0f, 302.0f) };
}

int AboutWindow::HitTestDip(float dx, float dy) const {
    for (int i = 0; i < hitCount_; ++i) {
        if (UiPointInRectF(dx, dy, hits_[i].rect)) return hits_[i].id;
    }
    return HitNone;
}

LRESULT CALLBACK AboutWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AboutWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<AboutWindow*>(cs->lpCreateParams);
        if (self) {
            self->hwnd_ = hwnd;
        }
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<AboutWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->HandleMessage(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT AboutWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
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

        case WM_MOUSEMOVE: {
            if (!trackingMouse_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                trackingMouse_ = true;
            }
            UINT dpi = GetDpiForWindow(hwnd);
            if (dpi == 0) dpi = 96;
            const float scale = static_cast<float>(dpi) / 96.0f;
            int hit = HitTestDip(static_cast<float>(GET_X_LPARAM(lParam)) / scale,
                                 static_cast<float>(GET_Y_LPARAM(lParam)) / scale);
            if (hit != hoverId_) {
                hoverId_ = hit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            if (hoverId_ != HitNone) {
                hoverId_ = HitNone;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONUP: {
            UINT dpi = GetDpiForWindow(hwnd);
            if (dpi == 0) dpi = 96;
            const float scale = static_cast<float>(dpi) / 96.0f;
            int hit = HitTestDip(static_cast<float>(GET_X_LPARAM(lParam)) / scale,
                                 static_cast<float>(GET_Y_LPARAM(lParam)) / scale);
            if (hit == HitDevUrl) {
                ShellExecuteW(hwnd, L"open", kAuthorUrl, nullptr, nullptr, SW_SHOWNORMAL);
            } else if (hit == HitRepoUrl) {
                ShellExecuteW(hwnd, L"open", kRepoUrl, nullptr, nullptr, SW_SHOWNORMAL);
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                Hide();
                return 0;
            }
            break;

        case WM_CLOSE:
            Hide();
            return 0;

        case WM_DPICHANGED:
            UiHandleDpiChanged(hwnd, rt_, wParam, lParam);
            return 0;

        case WM_APP_AVATAR_READY:
            avatarDirty_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool AboutWindow::EnsureD2D() {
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
        avatarDirty_ = true;
    }
    if (!dwFactory_) {
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(&dwFactory_))) || !dwFactory_) {
            return false;
        }
    }

    return UiMakeTextFormat(dwFactory_, 20.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, titleFmt_) &&
           UiMakeTextFormat(dwFactory_, 12.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, subFmt_) &&
           UiMakeTextFormat(dwFactory_, 12.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING, labelRightFmt_) &&
           UiMakeTextFormat(dwFactory_, 12.0f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_LEADING, valueFmt_) &&
           UiMakeTextFormat(dwFactory_, 18.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, monoFallbackFmt_);
}

void AboutWindow::ReleaseD2D() {
    icons_.Release();
    UiSafeRelease(avatarBmp_);
    UiSafeRelease(titleFmt_);
    UiSafeRelease(subFmt_);
    UiSafeRelease(labelRightFmt_);
    UiSafeRelease(valueFmt_);
    UiSafeRelease(monoFallbackFmt_);
    UiSafeRelease(dwFactory_);
    UiSafeRelease(rt_);
    UiSafeRelease(d2dFactory_);
    avatarDirty_ = true;
}

void AboutWindow::Render() {
    if (!EnsureD2D() || !rt_) return;
    EnsureAvatarBitmap();

    rt_->BeginDraw();
    rt_->Clear(D2D1::ColorF(0x0B0B0C, 1.0f));

    ID2D1SolidColorBrush* avatarBg = nullptr;
    ID2D1SolidColorBrush* avatarRing = nullptr;
    ID2D1SolidColorBrush* whiteBrush = nullptr;
    ID2D1SolidColorBrush* pureWhite = nullptr;
    ID2D1SolidColorBrush* mutedBrush = nullptr;
    ID2D1SolidColorBrush* valueBrush = nullptr;

    rt_->CreateSolidColorBrush(D2D1::ColorF(0x141416, 1.0f), &avatarBg);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0x3F3F46, 1.0f), &avatarRing);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0xF4F4F5, 1.0f), &whiteBrush);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0xFFFFFF, 1.0f), &pureWhite);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0x71717A, 1.0f), &mutedBrush);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0xE4E4E7, 1.0f), &valueBrush);

    // Circular GitHub avatar (104 x 104 DIP centered)
    const float cx = kAboutClientW * 0.5f;
    const float cy = 92.0f;
    const float r = 52.0f;
    D2D1_ELLIPSE avatarCircle = D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r);

    if (avatarBg) rt_->FillEllipse(avatarCircle, avatarBg);

    if (avatarBmp_) {
        D2D1_SIZE_F bmpSz = avatarBmp_->GetSize();
        if (bmpSz.width > 0.0f && bmpSz.height > 0.0f) {
            ID2D1BitmapBrush* bmpBrush = nullptr;
            D2D1_BITMAP_BRUSH_PROPERTIES props = D2D1::BitmapBrushProperties(
                D2D1_EXTEND_MODE_CLAMP,
                D2D1_EXTEND_MODE_CLAMP,
                D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            if (SUCCEEDED(rt_->CreateBitmapBrush(avatarBmp_, props, &bmpBrush)) && bmpBrush) {
                const float diam = r * 2.0f;
                const float scale = (std::max)(diam / bmpSz.width, diam / bmpSz.height);
                const float drawW = bmpSz.width * scale;
                const float drawH = bmpSz.height * scale;
                const float tx = (cx - r) + (diam - drawW) * 0.5f;
                const float ty = (cy - r) + (diam - drawH) * 0.5f;
                bmpBrush->SetTransform(
                    D2D1::Matrix3x2F::Scale(scale, scale) *
                    D2D1::Matrix3x2F::Translation(tx, ty));
                rt_->FillEllipse(avatarCircle, bmpBrush);
                bmpBrush->Release();
            }
        }
    } else if (valueBrush && monoFallbackFmt_) {
        rt_->DrawTextW(L"MN", 2, monoFallbackFmt_, D2D1::RectF(cx - r, cy - r, cx + r, cy + r), valueBrush);
    }
    if (avatarRing) rt_->DrawEllipse(avatarCircle, avatarRing, 1.2f);

    if (whiteBrush) {
        rt_->DrawTextW(L"TrayLLT", 7, titleFmt_, D2D1::RectF(24.0f, 160.0f, kAboutClientW - 24.0f, 188.0f), whiteBrush);
    }
    if (mutedBrush) {
        rt_->DrawTextW(kAuthorHandle, static_cast<UINT32>(wcslen(kAuthorHandle)), subFmt_,
                       D2D1::RectF(24.0f, 187.0f, kAboutClientW - 24.0f, 208.0f), mutedBrush);
    }

    auto measureVal = [&](const wchar_t* s) -> float {
        IDWriteTextLayout* layout = nullptr;
        float w = 0.0f;
        if (dwFactory_ && valueFmt_ &&
            SUCCEEDED(dwFactory_->CreateTextLayout(s, static_cast<UINT32>(wcslen(s)), valueFmt_, 200.0f, 24.0f, &layout)) && layout) {
            DWRITE_TEXT_METRICS m{};
            if (SUCCEEDED(layout->GetMetrics(&m))) w = m.widthIncludingTrailingWhitespace;
            layout->Release();
        }
        return w;
    };

    auto drawInfoRow = [&](float y, const wchar_t* label, const wchar_t* val, bool isLink, int hitId) {
        rt_->DrawTextW(label, static_cast<UINT32>(wcslen(label)), labelRightFmt_,
                       D2D1::RectF(28.0f, y, 138.0f, y + 22.0f), mutedBrush);
        bool hovered = isLink && (hoverId_ == hitId);
        ID2D1Brush* vBrush = hovered ? pureWhite : valueBrush;
        rt_->DrawTextW(val, static_cast<UINT32>(wcslen(val)), valueFmt_,
                       D2D1::RectF(152.0f, y, 336.0f, y + 22.0f), vBrush);
        if (isLink) {
            float tw = measureVal(val);
            icons_.Draw(d2dFactory_, rt_, LucideIcon::ExternalLink,
                        152.0f + tw + 6.0f, y + 5.5f, 11.0f,
                        hovered ? whiteBrush : mutedBrush, 1.5f);
        }
    };

    drawInfoRow(224.0f, L"Version",    kAppVersionText, false, HitNone);
    drawInfoRow(251.0f, L"Developer",  kAuthorHandle,   true,  HitDevUrl);
    drawInfoRow(279.0f, L"Repository", kRepoSlug,       true,  HitRepoUrl);
    drawInfoRow(306.0f, L"License",    kLicenseText,    false, HitNone);

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        ReleaseD2D();
    }

    UiSafeRelease(avatarBg);
    UiSafeRelease(avatarRing);
    UiSafeRelease(whiteBrush);
    UiSafeRelease(pureWhite);
    UiSafeRelease(mutedBrush);
    UiSafeRelease(valueBrush);
}
