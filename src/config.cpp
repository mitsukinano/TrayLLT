#include "config.h"

#include <taskschd.h>
#include <algorithm>
#include <cwchar>

namespace {

constexpr wchar_t kSmartFnSection[] = L"SmartFnLock";
constexpr wchar_t kGeneralSection[] = L"General";
constexpr wchar_t kKeyboardSection[] = L"Keyboard";
constexpr wchar_t kTaskName[] = L"TrayLT_Autorun";
constexpr wchar_t kLegacyTaskName[] = L"TrayLLT_Autorun";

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

int NormalizeFps(int fps) {
    if (fps <= 20) return 15;
    if (fps <= 45) return 30;
    return 60;
}

uint32_t ParseHexColor(const wchar_t* s, uint32_t fallback) {
    if (!s || s[0] == L'\0') return fallback;
    if (s[0] == L'#') ++s;
    wchar_t* end = nullptr;
    unsigned long val = wcstoul(s, &end, 16);
    if (end == s) return fallback;
    return static_cast<uint32_t>(val & 0xFFFFFFu);
}

void ReadPresetSection(const wchar_t* iniPath, const wchar_t* section, KeyboardPresetData& out) {
    out.brightness = ClampInt(static_cast<int>(GetPrivateProfileIntW(section, L"Brightness", out.brightness, iniPath)), 0, 1);
    int eff = ClampInt(static_cast<int>(GetPrivateProfileIntW(section, L"Effect", static_cast<int>(out.effect), iniPath)),
                       0, static_cast<int>(KbEffect::Temperature));
    out.effect = static_cast<KbEffect>(eff);
    out.speed = ClampInt(static_cast<int>(GetPrivateProfileIntW(section, L"Speed", out.speed, iniPath)), 1, 4);
    out.direction = ClampInt(static_cast<int>(GetPrivateProfileIntW(section, L"Direction", out.direction, iniPath)), 0, 1);
    out.targetFps = NormalizeFps(static_cast<int>(GetPrivateProfileIntW(section, L"TargetFps", out.targetFps, iniPath)));
    out.pauseOnBattery = GetPrivateProfileIntW(section, L"PauseOnBattery", out.pauseOnBattery ? 1 : 0, iniPath) != 0;

    for (int z = 0; z < 4; ++z) {
        wchar_t key[16] = {};
        swprintf_s(key, 16, L"Zone%d", z + 1);
        wchar_t defHex[16] = {};
        swprintf_s(defHex, 16, L"%06X", out.zones[z] & 0xFFFFFFu);
        wchar_t buf[32] = {};
        GetPrivateProfileStringW(section, key, defHex, buf, 32, iniPath);
        out.zones[z] = ParseHexColor(buf, out.zones[z]);
    }
}

bool WritePresetSection(const wchar_t* iniPath, const wchar_t* section, const KeyboardPresetData& in) {
    auto writeInt = [&](const wchar_t* key, int val) -> bool {
        wchar_t buf[32] = {};
        swprintf_s(buf, 32, L"%d", val);
        return WritePrivateProfileStringW(section, key, buf, iniPath) != FALSE;
    };

    bool ok = true;
    ok &= writeInt(L"Brightness", ClampInt(in.brightness, 0, 1));
    ok &= writeInt(L"Effect", ClampInt(static_cast<int>(in.effect), 0, static_cast<int>(KbEffect::Temperature)));
    ok &= writeInt(L"Speed", ClampInt(in.speed, 1, 4));
    ok &= writeInt(L"Direction", ClampInt(in.direction, 0, 1));
    ok &= writeInt(L"TargetFps", NormalizeFps(in.targetFps));
    ok &= writeInt(L"PauseOnBattery", in.pauseOnBattery ? 1 : 0);

    for (int z = 0; z < 4; ++z) {
        wchar_t key[16] = {};
        swprintf_s(key, 16, L"Zone%d", z + 1);
        wchar_t val[16] = {};
        swprintf_s(val, 16, L"%06X", in.zones[z] & 0xFFFFFFu);
        ok &= (WritePrivateProfileStringW(section, key, val, iniPath) != FALSE);
    }
    return ok;
}

void SeedDefaultKeyboardPresets(KeyboardPresetData presets[4]) {
    // Preset 1: Static cool blue-purple gradient
    presets[0] = KeyboardPresetData{};
    presets[0].brightness = 1;
    presets[0].effect = KbEffect::Static;
    presets[0].zones[0] = 0x38BDF8;
    presets[0].zones[1] = 0x818CF8;
    presets[0].zones[2] = 0xC084FC;
    presets[0].zones[3] = 0xF472B6;

    // Preset 2: Static soft white
    presets[1] = KeyboardPresetData{};
    presets[1].brightness = 1;
    presets[1].effect = KbEffect::Static;
    presets[1].zones[0] = 0xFFFFFF;
    presets[1].zones[1] = 0xFFFFFF;
    presets[1].zones[2] = 0xFFFFFF;
    presets[1].zones[3] = 0xFFFFFF;

    // Preset 3: Smooth rainbow
    presets[2] = KeyboardPresetData{};
    presets[2].brightness = 1;
    presets[2].effect = KbEffect::Smooth;
    presets[2].speed = 2;

    // Preset 4: Wave
    presets[3] = KeyboardPresetData{};
    presets[3].brightness = 1;
    presets[3].effect = KbEffect::Wave;
    presets[3].speed = 2;
    presets[3].direction = 0;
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
        swprintf_s(outPath, cap, L"%ls\\TrayLT.ini", dir);
    } else {
        swprintf_s(outPath, cap, L"TrayLT.ini");
    }
}

void GetLegacyIniPath(wchar_t* outPath, DWORD cap) {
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
    wchar_t legacyPath[MAX_PATH] = {};
    GetIniPath(iniPath, MAX_PATH);
    GetLegacyIniPath(legacyPath, MAX_PATH);

    bool existed = (GetFileAttributesW(iniPath) != INVALID_FILE_ATTRIBUTES);
    if (!existed && GetFileAttributesW(legacyPath) != INVALID_FILE_ATTRIBUTES) {
        if (CopyFileW(legacyPath, iniPath, TRUE)) {
            if (GetFileAttributesW(iniPath) != INVALID_FILE_ATTRIBUTES) {
                DeleteFileW(legacyPath);
                existed = true;
            }
        } else if (MoveFileW(legacyPath, iniPath)) {
            existed = true;
        }
    }

    if (outIsFirstRun) {
        *outIsFirstRun = !existed;
    }

    AppConfig cfg;
    SeedDefaultKeyboardPresets(cfg.kbPresets);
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

    cfg.activeKbPreset = ClampInt(
        static_cast<int>(GetPrivateProfileIntW(kKeyboardSection, L"ActivePreset", 0, iniPath)), 0, 4);
    cfg.experimentalKbEffects = GetPrivateProfileIntW(kKeyboardSection, L"ExperimentalEffects", 0, iniPath) != 0;
    cfg.hideKbTile = GetPrivateProfileIntW(kKeyboardSection, L"HideTile", 0, iniPath) != 0;
    cfg.forceEnableKb = GetPrivateProfileIntW(kKeyboardSection, L"ForceEnable", 0, iniPath) != 0;
    cfg.spectrumBasicMode = GetPrivateProfileIntW(kKeyboardSection, L"SpectrumBasic", 0, iniPath) != 0;
    {
        wchar_t savedBuf[256] = {};
        GetPrivateProfileStringW(kKeyboardSection, L"SavedColors", L"", savedBuf, 256, iniPath);
        if (savedBuf[0] != L'\0') {
            int count = 0;
            const wchar_t* cur = savedBuf;
            while (*cur != L'\0' && count < 9) {
                while (*cur == L' ' || *cur == L',') ++cur;
                if (*cur == L'\0') break;
                const wchar_t* start = cur;
                while (*cur != L'\0' && *cur != L',') ++cur;
                wchar_t tok[16] = {};
                size_t len = static_cast<size_t>(cur - start);
                if (len > 15) len = 15;
                wcsncpy_s(tok, 16, start, len);
                uint32_t parsed = ParseHexColor(tok, 0xFFFFFFFFu);
                if (parsed <= 0xFFFFFFu) {
                    cfg.savedKbColors[count++] = parsed;
                }
            }
            if (count > 0) {
                cfg.savedKbColorCount = count;
            }
        }
    }
    for (int i = 0; i < 4; ++i) {
        wchar_t sec[32] = {};
        swprintf_s(sec, 32, L"KeyboardPreset%d", i + 1);
        ReadPresetSection(iniPath, sec, cfg.kbPresets[i]);
    }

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

    writeInt(kKeyboardSection, L"ActivePreset", ClampInt(cfg.activeKbPreset, 0, 4));
    writeInt(kKeyboardSection, L"ExperimentalEffects", cfg.experimentalKbEffects ? 1 : 0);
    writeInt(kKeyboardSection, L"HideTile", cfg.hideKbTile ? 1 : 0);
    writeInt(kKeyboardSection, L"ForceEnable", cfg.forceEnableKb ? 1 : 0);
    writeInt(kKeyboardSection, L"SpectrumBasic", cfg.spectrumBasicMode ? 1 : 0);
    {
        wchar_t savedBuf[256] = {};
        int count = ClampInt(cfg.savedKbColorCount, 0, 9);
        for (int i = 0; i < count; ++i) {
            wchar_t hex[12] = {};
            swprintf_s(hex, 12, i == 0 ? L"%06X" : L",%06X", cfg.savedKbColors[i] & 0xFFFFFFu);
            wcscat_s(savedBuf, 256, hex);
        }
        WritePrivateProfileStringW(kKeyboardSection, L"SavedColors", savedBuf, iniPath);
    }
    for (int i = 0; i < 4; ++i) {
        wchar_t sec[32] = {};
        swprintf_s(sec, 32, L"KeyboardPreset%d", i + 1);
        WritePresetSection(iniPath, sec, cfg.kbPresets[i]);
    }
}

bool LoadKeyboardPresetFile(const wchar_t* path, KeyboardPresetData& out) {
    if (!path || path[0] == L'\0') return false;
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return false;
    ReadPresetSection(path, L"KeyboardPreset", out);
    return true;
}

bool SaveKeyboardPresetFile(const wchar_t* path, const KeyboardPresetData& in) {
    if (!path || path[0] == L'\0') return false;
    return WritePresetSection(path, L"KeyboardPreset", in);
}

void MigrateLegacyAutorunIfNeeded() {
    ComPtr<ITaskService> svc;
    ComPtr<ITaskFolder> root;
    if (!ConnectTaskFolder(svc, root)) return;

    ComPtr<IRegisteredTask> legacyTask;
    ScopedBstr legacyName(kLegacyTaskName);
    if (FAILED(root->GetTask(legacyName, legacyTask.Put())) || !legacyTask) {
        return;
    }

    VARIANT_BOOL legacyEnabled = VARIANT_FALSE;
    legacyTask->get_Enabled(&legacyEnabled);

    ComPtr<IRegisteredTask> newTask;
    ScopedBstr newName(kTaskName);
    bool newExists = SUCCEEDED(root->GetTask(newName, newTask.Put())) && newTask;

    if (!newExists && legacyEnabled == VARIANT_TRUE) {
        if (SetRunAtStartup(true)) {
            root->DeleteTask(legacyName, 0);
        }
    } else {
        root->DeleteTask(legacyName, 0);
    }
}

bool IsRunAtStartupEnabled() {
    ComPtr<ITaskService> svc;
    ComPtr<ITaskFolder> root;
    if (!ConnectTaskFolder(svc, root)) return false;

    ComPtr<IRegisteredTask> task;
    ScopedBstr taskName(kTaskName);
    HRESULT hr = root->GetTask(taskName, task.Put());
    if (FAILED(hr) || !task) {
        ComPtr<IRegisteredTask> legacyTask;
        ScopedBstr legacyName(kLegacyTaskName);
        if (SUCCEEDED(root->GetTask(legacyName, legacyTask.Put())) && legacyTask) {
            VARIANT_BOOL enabled = VARIANT_FALSE;
            if (SUCCEEDED(legacyTask->get_Enabled(&enabled)) && enabled == VARIANT_TRUE) {
                return true;
            }
        }
        return false;
    }

    VARIANT_BOOL enabled = VARIANT_FALSE;
    if (FAILED(task->get_Enabled(&enabled))) return false;
    return enabled == VARIANT_TRUE;
}

bool SetRunAtStartup(bool enable) {
    ComPtr<ITaskService> svc;
    ComPtr<ITaskFolder> root;
    if (!ConnectTaskFolder(svc, root)) return false;

    ScopedBstr taskName(kTaskName);
    ScopedBstr legacyName(kLegacyTaskName);
    if (!enable) {
        HRESULT hr = root->DeleteTask(taskName, 0);
        root->DeleteTask(legacyName, 0);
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
        ScopedBstr author(L"TrayLT");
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
    if (SUCCEEDED(hr)) {
        root->DeleteTask(legacyName, 0);
    }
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
