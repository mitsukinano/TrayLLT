#include "config.h"

#include <taskschd.h>
#include <algorithm>
#include <cwchar>

namespace {

constexpr wchar_t kSmartFnSection[] = L"SmartFnLock";
constexpr wchar_t kGeneralSection[] = L"General";
constexpr wchar_t kTaskName[] = L"TrayLLT_Autorun";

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

struct ScopedBstr {
    BSTR val = nullptr;
    explicit ScopedBstr(const wchar_t* s) : val(s ? SysAllocString(s) : nullptr) {}
    ~ScopedBstr() {
        if (val) SysFreeString(val);
    }
    ScopedBstr(const ScopedBstr&) = delete;
    ScopedBstr& operator=(const ScopedBstr&) = delete;
    operator BSTR() const { return val; }
};

int ClampInt(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

bool GetCurrentUserDomainName(wchar_t* outBuf, DWORD cap) {
    if (!outBuf || cap == 0) return false;
    outBuf[0] = L'\0';

    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        return false;
    }

    BYTE buf[512] = {};
    DWORD needed = 0;
    bool ok = false;
    if (GetTokenInformation(hToken, TokenUser, buf, sizeof(buf), &needed)) {
        auto* tu = reinterpret_cast<TOKEN_USER*>(buf);
        wchar_t name[128] = {};
        wchar_t domain[128] = {};
        DWORD nameLen = 128;
        DWORD domainLen = 128;
        SID_NAME_USE use{};
        if (LookupAccountSidW(nullptr, tu->User.Sid, name, &nameLen, domain, &domainLen, &use)) {
            if (domain[0] != L'\0') {
                swprintf_s(outBuf, cap, L"%ls\\%ls", domain, name);
            } else {
                swprintf_s(outBuf, cap, L"%ls", name);
            }
            ok = true;
        }
    }
    CloseHandle(hToken);
    return ok;
}

bool ConnectTaskFolder(ComPtr<ITaskService>& outSvc, ComPtr<ITaskFolder>& outRoot) {
    HRESULT hr = CoCreateInstance(
        CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
        IID_ITaskService, reinterpret_cast<void**>(outSvc.Put()));
    if (FAILED(hr) || !outSvc) return false;

    VARIANT empty{};
    VariantInit(&empty);
    hr = outSvc->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) return false;

    ScopedBstr rootPath(L"\\");
    hr = outSvc->GetFolder(rootPath, outRoot.Put());
    return SUCCEEDED(hr) && outRoot;
}

} // namespace

void GetExePath(wchar_t* outPath, DWORD cap) {
    if (!outPath || cap == 0) return;
    DWORD len = GetModuleFileNameW(nullptr, outPath, cap);
    if (len == 0 || len >= cap) {
        outPath[0] = L'\0';
    }
}

void GetExeDirectory(wchar_t* outDir, DWORD cap) {
    GetExePath(outDir, cap);
    wchar_t* lastSlash = wcsrchr(outDir, L'\\');
    if (lastSlash) {
        *lastSlash = L'\0';
    } else if (cap > 0) {
        outDir[0] = L'\0';
    }
}

void GetIniPath(wchar_t* outPath, DWORD cap) {
    wchar_t dir[MAX_PATH] = {};
    GetExeDirectory(dir, MAX_PATH);
    if (dir[0] != L'\0') {
        swprintf_s(outPath, cap, L"%ls\\TrayLLT.ini", dir);
    } else {
        swprintf_s(outPath, cap, L"TrayLLT.ini");
    }
}

AppConfig LoadConfig(bool* outIsFirstRun, bool* outHasOnboardingKey) {
    wchar_t iniPath[MAX_PATH] = {};
    GetIniPath(iniPath, MAX_PATH);

    const bool existed = (GetFileAttributesW(iniPath) != INVALID_FILE_ATTRIBUTES);
    if (outIsFirstRun) {
        *outIsFirstRun = !existed;
    }

    AppConfig cfg;
    cfg.smartFnEnabled = GetPrivateProfileIntW(kSmartFnSection, L"Enabled", 1, iniPath) != 0;
    cfg.triggerCtrl = GetPrivateProfileIntW(kSmartFnSection, L"TriggerCtrl", 1, iniPath) != 0;
    cfg.triggerAlt = GetPrivateProfileIntW(kSmartFnSection, L"TriggerAlt", 1, iniPath) != 0;
    cfg.triggerShift = GetPrivateProfileIntW(kSmartFnSection, L"TriggerShift", 1, iniPath) != 0;
    cfg.holdThresholdMs = ClampInt(
        static_cast<int>(GetPrivateProfileIntW(kSmartFnSection, L"HoldThresholdMs", 0, iniPath)), 0, 2000);

    int invert = static_cast<int>(GetPrivateProfileIntW(kSmartFnSection, L"InvertHardwareState", -1, iniPath));
    if (invert < -1 || invert > 1) invert = -1;
    cfg.invertHardwareState = invert;

    cfg.showNotifications = GetPrivateProfileIntW(kGeneralSection, L"ShowNotifications", 1, iniPath) != 0;
    cfg.capsNumLockNotifications = GetPrivateProfileIntW(kGeneralSection, L"CapsNumLockNotifications", 1, iniPath) != 0;
    cfg.notificationDurationMs = ClampInt(
        static_cast<int>(GetPrivateProfileIntW(kGeneralSection, L"NotificationDurationMs", 1500, iniPath)), 500, 5000);
    int pos = ClampInt(
        static_cast<int>(GetPrivateProfileIntW(kGeneralSection, L"NotificationPosition", 1, iniPath)), 0, 3);
    cfg.notificationPosition = static_cast<OsdPosition>(pos);
    cfg.allowAllPowerModesOnBattery = GetPrivateProfileIntW(kGeneralSection, L"AllowAllPowerModesOnBattery", 0, iniPath) != 0;
    cfg.syncWindowsPowerMode = GetPrivateProfileIntW(kGeneralSection, L"SyncWindowsPowerMode", 1, iniPath) != 0;
    int iconStyleRaw = static_cast<int>(GetPrivateProfileIntW(kGeneralSection, L"TrayIconStyle", -1, iniPath));
    if (iconStyleRaw >= 0 && iconStyleRaw <= 2) {
        cfg.trayIconStyle = static_cast<TrayIconStyle>(iconStyleRaw);
    } else {
        bool legacyShowMode = GetPrivateProfileIntW(kGeneralSection, L"ShowModeIcon", 0, iniPath) != 0;
        cfg.trayIconStyle = legacyShowMode ? TrayIconStyle::LetterBadge : TrayIconStyle::Monochrome;
    }
    cfg.batteryDefault = static_cast<int>(GetPrivateProfileIntW(kGeneralSection, L"BatteryDefault", -1, iniPath));
    cfg.acDefault = static_cast<int>(GetPrivateProfileIntW(kGeneralSection, L"ACDefault", -1, iniPath));
    int onboardingRaw = static_cast<int>(GetPrivateProfileIntW(kGeneralSection, L"OnboardingCompleted", -1, iniPath));
    if (outHasOnboardingKey) {
        *outHasOnboardingKey = (onboardingRaw != -1);
    }
    cfg.onboardingCompleted = (onboardingRaw == 1);

    if (!existed) {
        SaveConfig(cfg);
    }

    return cfg;
}

void SaveConfig(const AppConfig& cfg) {
    wchar_t iniPath[MAX_PATH] = {};
    GetIniPath(iniPath, MAX_PATH);

    auto writeInt = [&](const wchar_t* section, const wchar_t* key, int val) {
        wchar_t buf[32] = {};
        swprintf_s(buf, 32, L"%d", val);
        WritePrivateProfileStringW(section, key, buf, iniPath);
    };

    writeInt(kSmartFnSection, L"Enabled", cfg.smartFnEnabled ? 1 : 0);
    writeInt(kSmartFnSection, L"TriggerCtrl", cfg.triggerCtrl ? 1 : 0);
    writeInt(kSmartFnSection, L"TriggerAlt", cfg.triggerAlt ? 1 : 0);
    writeInt(kSmartFnSection, L"TriggerShift", cfg.triggerShift ? 1 : 0);
    writeInt(kSmartFnSection, L"HoldThresholdMs", ClampInt(cfg.holdThresholdMs, 0, 2000));
    writeInt(kSmartFnSection, L"InvertHardwareState", cfg.invertHardwareState);

    writeInt(kGeneralSection, L"ShowNotifications", cfg.showNotifications ? 1 : 0);
    writeInt(kGeneralSection, L"CapsNumLockNotifications", cfg.capsNumLockNotifications ? 1 : 0);
    writeInt(kGeneralSection, L"NotificationDurationMs", ClampInt(cfg.notificationDurationMs, 500, 5000));
    writeInt(kGeneralSection, L"NotificationPosition", static_cast<int>(cfg.notificationPosition));
    writeInt(kGeneralSection, L"AllowAllPowerModesOnBattery", cfg.allowAllPowerModesOnBattery ? 1 : 0);
    writeInt(kGeneralSection, L"SyncWindowsPowerMode", cfg.syncWindowsPowerMode ? 1 : 0);
    writeInt(kGeneralSection, L"TrayIconStyle", ClampInt(static_cast<int>(cfg.trayIconStyle), 0, 2));
    writeInt(kGeneralSection, L"BatteryDefault", cfg.batteryDefault);
    writeInt(kGeneralSection, L"ACDefault", cfg.acDefault);
    writeInt(kGeneralSection, L"OnboardingCompleted", cfg.onboardingCompleted ? 1 : 0);
}

bool IsRunAtStartupEnabled() {
    ComPtr<ITaskService> svc;
    ComPtr<ITaskFolder> root;
    if (!ConnectTaskFolder(svc, root)) return false;

    ComPtr<IRegisteredTask> task;
    ScopedBstr taskName(kTaskName);
    HRESULT hr = root->GetTask(taskName, task.Put());
    if (FAILED(hr) || !task) return false;

    VARIANT_BOOL enabled = VARIANT_FALSE;
    if (FAILED(task->get_Enabled(&enabled))) return false;
    return enabled == VARIANT_TRUE;
}

bool SetRunAtStartup(bool enable) {
    ComPtr<ITaskService> svc;
    ComPtr<ITaskFolder> root;
    if (!ConnectTaskFolder(svc, root)) return false;

    ScopedBstr taskName(kTaskName);
    if (!enable) {
        HRESULT hr = root->DeleteTask(taskName, 0);
        return SUCCEEDED(hr) || hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    }

    wchar_t exePath[MAX_PATH] = {};
    wchar_t exeDir[MAX_PATH] = {};
    GetExePath(exePath, MAX_PATH);
    GetExeDirectory(exeDir, MAX_PATH);
    if (exePath[0] == L'\0') return false;

    wchar_t userId[260] = {};
    GetCurrentUserDomainName(userId, 260);

    ComPtr<ITaskDefinition> def;
    if (FAILED(svc->NewTask(0, def.Put())) || !def) return false;

    ComPtr<IRegistrationInfo> regInfo;
    if (SUCCEEDED(def->get_RegistrationInfo(regInfo.Put())) && regInfo) {
        ScopedBstr author(L"TrayLLT");
        regInfo->put_Author(author);
    }

    ComPtr<IPrincipal> principal;
    if (SUCCEEDED(def->get_Principal(principal.Put())) && principal) {
        if (userId[0] != L'\0') {
            ScopedBstr bUser(userId);
            principal->put_UserId(bUser);
        }
        principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
        principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST);
    }

    ComPtr<ITaskSettings> settings;
    if (SUCCEEDED(def->get_Settings(settings.Put())) && settings) {
        settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
        settings->put_StopIfGoingOnBatteries(VARIANT_FALSE);
        settings->put_AllowDemandStart(VARIANT_TRUE);
        settings->put_StartWhenAvailable(VARIANT_TRUE);
        settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
        ScopedBstr noLimit(L"PT0S");
        settings->put_ExecutionTimeLimit(noLimit);
    }

    ComPtr<ITriggerCollection> triggers;
    if (FAILED(def->get_Triggers(triggers.Put())) || !triggers) return false;
    ComPtr<ITrigger> baseTrig;
    if (FAILED(triggers->Create(TASK_TRIGGER_LOGON, baseTrig.Put())) || !baseTrig) return false;
    ComPtr<ILogonTrigger> logonTrig;
    if (SUCCEEDED(baseTrig->QueryInterface(IID_ILogonTrigger, reinterpret_cast<void**>(logonTrig.Put()))) && logonTrig) {
        if (userId[0] != L'\0') {
            ScopedBstr bUser(userId);
            logonTrig->put_UserId(bUser);
        }
        logonTrig->put_Enabled(VARIANT_TRUE);
    }

    ComPtr<IActionCollection> actions;
    if (FAILED(def->get_Actions(actions.Put())) || !actions) return false;
    ComPtr<IAction> baseAct;
    if (FAILED(actions->Create(TASK_ACTION_EXEC, baseAct.Put())) || !baseAct) return false;
    ComPtr<IExecAction> execAct;
    if (FAILED(baseAct->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(execAct.Put()))) || !execAct) return false;

    ScopedBstr bExe(exePath);
    ScopedBstr bDir(exeDir);
    execAct->put_Path(bExe);
    if (exeDir[0] != L'\0') {
        execAct->put_WorkingDirectory(bDir);
    }

    VARIANT empty{};
    VariantInit(&empty);
    ComPtr<IRegisteredTask> regTask;
    HRESULT hr = root->RegisterTaskDefinition(
        taskName, def.ptr, TASK_CREATE_OR_UPDATE,
        empty, empty, TASK_LOGON_INTERACTIVE_TOKEN, empty, regTask.Put());
    return SUCCEEDED(hr);
}

RECT GetSafeMonitorWorkArea(HMONITOR hMon, float scale, const POINT* anchorPt) {
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) {
        RECT fallback{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &fallback, 0);
        return fallback;
    }

    RECT safe = mi.rcWork;
    const LONG monW = mi.rcMonitor.right - mi.rcMonitor.left;
    const LONG monH = mi.rcMonitor.bottom - mi.rcMonitor.top;

    HWND hTaskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (hTaskbar && IsWindowVisible(hTaskbar)) {
        RECT tb{};
        if (GetWindowRect(hTaskbar, &tb) &&
            MonitorFromRect(&tb, MONITOR_DEFAULTTONEAREST) == hMon) {
            LONG tbW = tb.right - tb.left;
            LONG tbH = tb.bottom - tb.top;
            if (tbW > monW / 2 && tbH < monH / 3) {
                if (tb.bottom >= mi.rcMonitor.bottom - 4) {
                    safe.bottom = (std::min)(safe.bottom, tb.top);
                } else if (tb.top <= mi.rcMonitor.top + 4) {
                    safe.top = (std::max)(safe.top, tb.bottom);
                }
            } else if (tbH > monH / 2 && tbW < monW / 3) {
                if (tb.right >= mi.rcMonitor.right - 4) {
                    safe.right = (std::min)(safe.right, tb.left);
                } else if (tb.left <= mi.rcMonitor.left + 4) {
                    safe.left = (std::max)(safe.left, tb.right);
                }
            }
        }
    }

    // Fallback if a custom/translucent taskbar wasn't subtracted from rcWork and anchor sits near bottom edge.
    if (anchorPt && safe.bottom >= mi.rcMonitor.bottom - 2) {
        LONG bottomZone = static_cast<LONG>(84.0f * scale);
        if (anchorPt->y >= mi.rcMonitor.bottom - bottomZone) {
            LONG reserve = static_cast<LONG>(56.0f * scale);
            safe.bottom = (std::min)(safe.bottom, mi.rcMonitor.bottom - reserve);
        }
    }

    return safe;
}
