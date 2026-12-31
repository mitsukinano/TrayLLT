#include "software_disabler.h"

#include <tlhelp32.h>
#include <taskschd.h>
#include <winver.h>
#include <cstring>
#include <cwchar>

namespace {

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

struct HeapBuffer {
    void* ptr = nullptr;
    explicit HeapBuffer(SIZE_T bytes) {
        if (bytes > 0) {
            ptr = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes);
        }
    }
    ~HeapBuffer() {
        if (ptr) HeapFree(GetProcessHeap(), 0, ptr);
    }
    HeapBuffer(const HeapBuffer&) = delete;
    HeapBuffer& operator=(const HeapBuffer&) = delete;
};

struct TargetDef {
    SoftwareTarget target;
    const wchar_t* displayName;
    const wchar_t* const* tasks;
    size_t taskCount;
    const wchar_t* const* services;
    size_t serviceCount;
    const wchar_t* const* processes;
    size_t processCount;
    const wchar_t* const* driverPrefixes;
    size_t driverPrefixCount;
    const wchar_t* const* driverPackageRoots;
    size_t driverPackageRootCount;
    const wchar_t* const* startupNames;
    size_t startupNameCount;
    const wchar_t* const* startupRoots;
    size_t startupRootCount;
    bool isFnKeys;
};

constexpr const wchar_t* kVantageTasks[] = {
    L"\\Lenovo\\BatteryGauge",
    L"\\Lenovo\\ImController",
    L"\\Lenovo\\ImController\\Plugins",
    L"\\Lenovo\\ImController\\TimeBasedEvents",
    L"\\Lenovo\\UDC",
    L"\\Lenovo\\Vantage",
    L"\\Lenovo\\Vantage\\Schedule",
};
constexpr const wchar_t* kVantageServices[] = {
    L"ImControllerService",
    L"LenovoVantageService",
};
constexpr const wchar_t* kVantageProcesses[] = {
    L"BGHelper",
    L"Lenovo.Modern.ImController",
    L"Lenovo.Vantage",
    L"LenovoVantage",
    L"QSHelper",
    L"ScheduleEventAction",
};
constexpr const wchar_t* kVantageStartupNames[] = {
    L"LenovoVantageToolbar",
    L"LenovoVantage",
};
constexpr const wchar_t* kVantageStartupRoots[] = {
    L"%ProgramData%\\Lenovo\\Vantage",
};

constexpr const wchar_t* kFnKeysServices[] = {
    L"LenovoFnAndFunctionKeys",
};
constexpr const wchar_t* kFnKeysProcesses[] = {
    L"LenovoUtilityUI",
    L"LenovoUtilityService",
    L"LenovoSmartKey",
};

constexpr const wchar_t* kLegionZoneServices[] = {
    L"LZService",
    L"StreamingService",
};
constexpr const wchar_t* kLegionZoneProcesses[] = {
    L"BorderlessSpace",
    L"ContextMenuInstaller",
    L"DoudouAI",
    L"LegionZone",
    L"LZAgent",
    L"LZInstall",
    L"LZMain",
    L"lzolhelp64",
    L"LZService",
    L"LZStrategy",
    L"LZTray",
    L"LZUpdate",
    L"NvOcScanner",
    L"StreamingDiagnosis",
    L"StreamingHost",
    L"StreamingService",
};
constexpr const wchar_t* kLegionZoneDriverPrefixes[] = {
    L"AMDRyzenMasterDriver",
};
constexpr const wchar_t* kLegionZoneRoots[] = {
    L"%ProgramFiles(x86)%\\Lenovo\\LegionZone",
    L"%ProgramFiles%\\Lenovo\\LegionZone",
};

constexpr const wchar_t* kLegionSpaceServices[] = {
    L"DAService",
};
constexpr const wchar_t* kLegionSpaceProcesses[] = {
    L"Bino3D",
    L"LegionGameWidget",
    L"LegionSpace",
    L"LegionSpaceComponent",
    L"LegionSpaceToast",
    L"LSDaemon",
};

constexpr TargetDef kTargetDefs[] = {
    {
        SoftwareTarget::Vantage,
        L"Lenovo Vantage",
        kVantageTasks, sizeof(kVantageTasks) / sizeof(kVantageTasks[0]),
        kVantageServices, sizeof(kVantageServices) / sizeof(kVantageServices[0]),
        kVantageProcesses, sizeof(kVantageProcesses) / sizeof(kVantageProcesses[0]),
        nullptr, 0,
        nullptr, 0,
        kVantageStartupNames, sizeof(kVantageStartupNames) / sizeof(kVantageStartupNames[0]),
        kVantageStartupRoots, sizeof(kVantageStartupRoots) / sizeof(kVantageStartupRoots[0]),
        false
    },
    {
        SoftwareTarget::FnKeys,
        L"Lenovo Fn & Function Keys",
        nullptr, 0,
        kFnKeysServices, sizeof(kFnKeysServices) / sizeof(kFnKeysServices[0]),
        kFnKeysProcesses, sizeof(kFnKeysProcesses) / sizeof(kFnKeysProcesses[0]),
        nullptr, 0,
        nullptr, 0,
        nullptr, 0,
        nullptr, 0,
        true
    },
    {
        SoftwareTarget::LegionZone,
        L"Legion Zone",
        nullptr, 0,
        kLegionZoneServices, sizeof(kLegionZoneServices) / sizeof(kLegionZoneServices[0]),
        kLegionZoneProcesses, sizeof(kLegionZoneProcesses) / sizeof(kLegionZoneProcesses[0]),
        kLegionZoneDriverPrefixes, sizeof(kLegionZoneDriverPrefixes) / sizeof(kLegionZoneDriverPrefixes[0]),
        kLegionZoneRoots, 1, // First entry: %ProgramFiles(x86)%\Lenovo\LegionZone
        nullptr, 0,
        kLegionZoneRoots, sizeof(kLegionZoneRoots) / sizeof(kLegionZoneRoots[0]),
        false
    },
    {
        SoftwareTarget::LegionSpace,
        L"Legion Space",
        nullptr, 0,
        kLegionSpaceServices, sizeof(kLegionSpaceServices) / sizeof(kLegionSpaceServices[0]),
        kLegionSpaceProcesses, sizeof(kLegionSpaceProcesses) / sizeof(kLegionSpaceProcesses[0]),
        nullptr, 0,
        nullptr, 0,
        nullptr, 0,
        nullptr, 0,
        false
    },
};

const TargetDef* FindDef(SoftwareTarget target) {
    for (const auto& def : kTargetDefs) {
        if (def.target == target) return &def;
    }
    return nullptr;
}

bool ContainsInsensitive(const wchar_t* hay, const wchar_t* needle) {
    if (!hay || !needle || !needle[0]) return false;
    size_t nLen = wcslen(needle);
    size_t hLen = wcslen(hay);
    if (hLen < nLen) return false;
    for (size_t i = 0; i <= hLen - nLen; ++i) {
        if (_wcsnicmp(hay + i, needle, nLen) == 0) return true;
    }
    return false;
}

bool StartsWithInsensitive(const wchar_t* s, const wchar_t* prefix) {
    if (!s || !prefix) return false;
    size_t pLen = wcslen(prefix);
    return _wcsnicmp(s, prefix, pLen) == 0;
}

bool DirectoryExistsExpanded(const wchar_t* envPath) {
    if (!envPath || !envPath[0]) return false;
    wchar_t expanded[MAX_PATH] = {};
    DWORD n = ExpandEnvironmentStringsW(envPath, expanded, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;
    DWORD attr = GetFileAttributesW(expanded);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

void NormalizeExecutablePath(const wchar_t* rawCmd, wchar_t* outPath, size_t outCap) {
    if (!outPath || outCap == 0) return;
    outPath[0] = L'\0';
    if (!rawCmd || !rawCmd[0]) return;

    const wchar_t* p = rawCmd;
    while (*p == L' ' || *p == L'\t') ++p;

    wchar_t extracted[MAX_PATH * 2] = {};
    if (*p == L'"') {
        ++p;
        const wchar_t* end = wcschr(p, L'"');
        size_t len = end ? static_cast<size_t>(end - p) : wcslen(p);
        if (len >= MAX_PATH * 2) len = MAX_PATH * 2 - 1;
        wcsncpy_s(extracted, MAX_PATH * 2, p, len);
    } else {
        size_t len = wcslen(p);
        for (size_t i = 0; i + 4 <= len; ++i) {
            if (_wcsnicmp(p + i, L".exe", 4) == 0) {
                len = i + 4;
                break;
            }
        }
        if (len >= MAX_PATH * 2) len = MAX_PATH * 2 - 1;
        wcsncpy_s(extracted, MAX_PATH * 2, p, len);
    }

    wchar_t expanded[MAX_PATH * 2] = {};
    DWORD n = ExpandEnvironmentStringsW(extracted, expanded, MAX_PATH * 2);
    if (n == 0 || n >= MAX_PATH * 2) {
        wcscpy_s(expanded, MAX_PATH * 2, extracted);
    }

    const wchar_t* src = expanded;
    if (wcsncmp(src, L"\\??\\", 4) == 0) {
        src += 4;
    }

    wchar_t sysRootResolved[MAX_PATH * 2] = {};
    if (StartsWithInsensitive(src, L"\\SystemRoot\\")) {
        wchar_t winDir[MAX_PATH] = {};
        if (GetWindowsDirectoryW(winDir, MAX_PATH) > 0) {
            swprintf_s(sysRootResolved, MAX_PATH * 2, L"%ls\\%ls", winDir, src + 12);
            src = sysRootResolved;
        }
    }

    size_t dstIdx = 0;
    for (size_t i = 0; src[i] != L'\0' && dstIdx + 1 < outCap; ++i) {
        if (i > 0 && src[i] == L'\\' && dstIdx > 0 && outPath[dstIdx - 1] == L'\\') {
            continue;
        }
        outPath[dstIdx++] = src[i];
    }
    outPath[dstIdx] = L'\0';
}

bool IsProcessNameMatch(const wchar_t* exeName, const TargetDef& def) {
    wchar_t stem[MAX_PATH] = {};
    wcscpy_s(stem, MAX_PATH, exeName);
    size_t len = wcslen(stem);
    if (len > 4 && _wcsicmp(stem + len - 4, L".exe") == 0) {
        stem[len - 4] = L'\0';
    }

    for (size_t i = 0; i < def.processCount; ++i) {
        if (StartsWithInsensitive(stem, def.processes[i])) {
            return true;
        }
    }
    return false;
}

bool IsLenovoHotkeysUtilityPid(DWORD pid) {
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;

    wchar_t path[MAX_PATH * 2] = {};
    DWORD pathLen = MAX_PATH * 2;
    bool match = false;
    if (QueryFullProcessImageNameW(hProc, 0, path, &pathLen) && pathLen > 0) {
        DWORD dummy = 0;
        DWORD verSize = GetFileVersionInfoSizeW(path, &dummy);
        if (verSize > 0 && verSize <= 1024u * 1024u) {
            HeapBuffer verBuf(verSize);
            if (verBuf.ptr && GetFileVersionInfoW(path, 0, verSize, verBuf.ptr)) {
                struct LangCodePage { WORD lang; WORD cp; };
                LangCodePage* trans = nullptr;
                UINT transBytes = 0;
                if (VerQueryValueW(verBuf.ptr, L"\\VarFileInfo\\Translation",
                                   reinterpret_cast<void**>(&trans), &transBytes) &&
                    trans && transBytes >= sizeof(LangCodePage)) {
                    UINT count = transBytes / sizeof(LangCodePage);
                    for (UINT i = 0; i < count; ++i) {
                        wchar_t query[96] = {};
                        swprintf_s(query, 96, L"\\StringFileInfo\\%04x%04x\\FileDescription",
                                   trans[i].lang, trans[i].cp);
                        wchar_t* desc = nullptr;
                        UINT descLen = 0;
                        if (VerQueryValueW(verBuf.ptr, query,
                                           reinterpret_cast<void**>(&desc), &descLen) &&
                            desc && descLen > 0 && _wcsicmp(desc, L"Lenovo Hotkeys") == 0) {
                            match = true;
                            break;
                        }
                    }
                }
                if (!match) {
                    wchar_t* desc = nullptr;
                    UINT descLen = 0;
                    if (VerQueryValueW(verBuf.ptr, L"\\StringFileInfo\\040904B0\\FileDescription",
                                       reinterpret_cast<void**>(&desc), &descLen) &&
                        desc && descLen > 0 && _wcsicmp(desc, L"Lenovo Hotkeys") == 0) {
                        match = true;
                    }
                }
            }
        }
    }
    CloseHandle(hProc);
    return match;
}

bool HasAnyMatchingProcess(const TargetDef& def) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;

    if (Process32FirstW(snap, &pe)) {
        do {
            if (IsProcessNameMatch(pe.szExeFile, def)) {
                found = true;
                break;
            }
            if (def.isFnKeys && _wcsicmp(pe.szExeFile, L"utility.exe") == 0) {
                if (IsLenovoHotkeysUtilityPid(pe.th32ProcessID)) {
                    found = true;
                    break;
                }
            }
        } while (Process32NextW(snap, &pe));
    }

    CloseHandle(snap);
    return found;
}

void KillMatchingProcesses(const TargetDef& def) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);

    if (Process32FirstW(snap, &pe)) {
        do {
            bool shouldKill = IsProcessNameMatch(pe.szExeFile, def);
            if (!shouldKill && def.isFnKeys && _wcsicmp(pe.szExeFile, L"utility.exe") == 0) {
                shouldKill = IsLenovoHotkeysUtilityPid(pe.th32ProcessID);
            }
            if (!shouldKill) continue;

            HANDLE hProc = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
            if (hProc) {
                if (TerminateProcess(hProc, 0)) {
                    WaitForSingleObject(hProc, 3000);
                }
                CloseHandle(hProc);
            }
        } while (Process32NextW(snap, &pe));
    }

    CloseHandle(snap);
}

bool HasFnKeysUwpApp() {
    constexpr wchar_t kAppDataSubKey[] =
        L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\SystemAppData";
    HKEY hRoot = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kAppDataSubKey, 0, KEY_READ, &hRoot) != ERROR_SUCCESS) {
        return false;
    }

    wchar_t subName[256] = {};
    bool found = false;
    for (DWORD idx = 0; ; ++idx) {
        DWORD len = 256;
        LONG res = RegEnumKeyExW(hRoot, idx, subName, &len, nullptr, nullptr, nullptr, nullptr);
        if (res != ERROR_SUCCESS) break;
        if (ContainsInsensitive(subName, L"LenovoUtility")) {
            found = true;
            break;
        }
    }
    RegCloseKey(hRoot);
    return found;
}

void SetUwpStartupEnabled(const wchar_t* pattern, const wchar_t* subKeyName, bool enabled) {
    constexpr wchar_t kAppDataSubKey[] =
        L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\SystemAppData";
    HKEY hRoot = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kAppDataSubKey, 0, KEY_READ, &hRoot) != ERROR_SUCCESS) {
        return;
    }

    wchar_t subName[256] = {};
    for (DWORD idx = 0; ; ++idx) {
        DWORD len = 256;
        LONG res = RegEnumKeyExW(hRoot, idx, subName, &len, nullptr, nullptr, nullptr, nullptr);
        if (res != ERROR_SUCCESS) break;
        if (ContainsInsensitive(subName, pattern)) {
            wchar_t childPath[512] = {};
            swprintf_s(childPath, 512, L"%ls\\%ls\\%ls", kAppDataSubKey, subName, subKeyName);
            HKEY hChild = nullptr;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, childPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hChild, nullptr) == ERROR_SUCCESS) {
                DWORD stateVal = enabled ? 0x2u : 0x1u;
                RegSetValueExW(hChild, L"State", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&stateVal), sizeof(stateVal));
                RegCloseKey(hChild);
            }
        }
    }
    RegCloseKey(hRoot);
}

void SetStartupEntriesForHive(HKEY hive, const TargetDef& def, bool enabled) {
    if (def.startupNameCount == 0 && def.startupRootCount == 0) return;

    constexpr wchar_t kRunKey[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";
    constexpr wchar_t kApprovedKey[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

    wchar_t expandedRoots[4][MAX_PATH] = {};
    size_t rootCount = 0;
    for (size_t i = 0; i < def.startupRootCount && rootCount < 4; ++i) {
        wchar_t buf[MAX_PATH] = {};
        DWORD n = ExpandEnvironmentStringsW(def.startupRoots[i], buf, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            size_t l = wcslen(buf);
            if (l > 0 && buf[l - 1] != L'\\' && l + 1 < MAX_PATH) {
                buf[l] = L'\\';
                buf[l + 1] = L'\0';
            }
            wcscpy_s(expandedRoots[rootCount++], MAX_PATH, buf);
        }
    }

    wchar_t matchedNames[16][256] = {};
    size_t matchedCount = 0;
    auto addUnique = [&](const wchar_t* name) {
        for (size_t i = 0; i < matchedCount; ++i) {
            if (_wcsicmp(matchedNames[i], name) == 0) return;
        }
        if (matchedCount < 16) {
            wcscpy_s(matchedNames[matchedCount++], 256, name);
        }
    };

    HKEY hRun = nullptr;
    if (RegOpenKeyExW(hive, kRunKey, 0, KEY_READ | KEY_WOW64_64KEY, &hRun) == ERROR_SUCCESS) {
        wchar_t valName[256] = {};
        wchar_t valData[MAX_PATH * 2] = {};
        for (DWORD idx = 0; ; ++idx) {
            DWORD nameLen = 256;
            DWORD dataBytes = sizeof(valData);
            DWORD type = 0;
            LONG res = RegEnumValueW(hRun, idx, valName, &nameLen, nullptr, &type,
                                     reinterpret_cast<LPBYTE>(valData), &dataBytes);
            if (res == ERROR_NO_MORE_ITEMS) break;
            if (res != ERROR_SUCCESS) continue;

            for (size_t i = 0; i < def.startupNameCount; ++i) {
                if (_wcsicmp(valName, def.startupNames[i]) == 0) {
                    addUnique(valName);
                    break;
                }
            }

            if ((type == REG_SZ || type == REG_EXPAND_SZ) && rootCount > 0) {
                valData[MAX_PATH * 2 - 1] = L'\0';
                wchar_t norm[MAX_PATH * 2] = {};
                NormalizeExecutablePath(valData, norm, MAX_PATH * 2);
                for (size_t r = 0; r < rootCount; ++r) {
                    if (StartsWithInsensitive(norm, expandedRoots[r])) {
                        addUnique(valName);
                        break;
                    }
                }
            }
        }
        RegCloseKey(hRun);
    }

    if (matchedCount == 0) return;

    HKEY hApproved = nullptr;
    if (RegCreateKeyExW(hive, kApprovedKey, 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY,
                        nullptr, &hApproved, nullptr) == ERROR_SUCCESS) {
        BYTE val[12] = {};
        if (enabled) {
            val[0] = 0x02;
        } else {
            val[0] = 0x03;
            FILETIME ft{};
            GetSystemTimeAsFileTime(&ft);
            std::memcpy(val + 4, &ft.dwLowDateTime, 4);
            std::memcpy(val + 8, &ft.dwHighDateTime, 4);
        }
        for (size_t i = 0; i < matchedCount; ++i) {
            RegSetValueExW(hApproved, matchedNames[i], 0, REG_BINARY, val, sizeof(val));
        }
        RegCloseKey(hApproved);
    }
}

void SetScheduledTasksEnabled(const TargetDef& def, bool enabled) {
    if (def.taskCount == 0) return;

    ComPtr<ITaskService> svc;
    if (FAILED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
                                IID_ITaskService, reinterpret_cast<void**>(svc.Put()))) || !svc) {
        return;
    }

    VARIANT empty{};
    VariantInit(&empty);
    if (FAILED(svc->Connect(empty, empty, empty, empty))) return;

    for (size_t i = 0; i < def.taskCount; ++i) {
        ComPtr<ITaskFolder> folder;
        ScopedBstr bPath(def.tasks[i]);
        if (FAILED(svc->GetFolder(bPath, folder.Put())) || !folder) continue;

        ComPtr<IRegisteredTaskCollection> tasks;
        if (FAILED(folder->GetTasks(1 /*TASK_ENUM_HIDDEN*/, tasks.Put())) || !tasks) continue;

        LONG count = 0;
        if (FAILED(tasks->get_Count(&count))) continue;

        for (LONG t = 1; t <= count; ++t) {
            VARIANT vIdx{};
            VariantInit(&vIdx);
            vIdx.vt = VT_I4;
            vIdx.lVal = t;

            ComPtr<IRegisteredTask> task;
            if (SUCCEEDED(tasks->get_Item(vIdx, task.Put())) && task) {
                task->put_Enabled(enabled ? VARIANT_TRUE : VARIANT_FALSE);
            }
        }
    }
}

bool QueryServiceStartType(SC_HANDLE scm, const wchar_t* name, DWORD& outStartType, DWORD& outServiceType) {
    SC_HANDLE svc = OpenServiceW(scm, name, SERVICE_QUERY_CONFIG);
    if (!svc) return false;

    DWORD needed = 0;
    QueryServiceConfigW(svc, nullptr, 0, &needed);
    bool ok = false;
    if (needed > 0 && needed <= 65536) {
        HeapBuffer buf(needed);
        if (buf.ptr && QueryServiceConfigW(svc, reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.ptr), needed, &needed)) {
            const auto* cfg = reinterpret_cast<const QUERY_SERVICE_CONFIGW*>(buf.ptr);
            outStartType = cfg->dwStartType;
            outServiceType = cfg->dwServiceType;
            ok = true;
        }
    }
    CloseServiceHandle(svc);
    return ok;
}

bool MatchesTargetService(const wchar_t* serviceName, const TargetDef& def, bool includeDrivers) {
    for (size_t i = 0; i < def.serviceCount; ++i) {
        if (_wcsicmp(serviceName, def.services[i]) == 0) return true;
    }
    if (includeDrivers) {
        for (size_t i = 0; i < def.driverPrefixCount; ++i) {
            if (StartsWithInsensitive(serviceName, def.driverPrefixes[i])) return true;
        }
    }
    return false;
}

bool AreDriversActive(const TargetDef& def) {
    if (def.driverPrefixCount == 0) return false;
    if (def.driverPackageRootCount == 0) return true;
    for (size_t i = 0; i < def.driverPackageRootCount; ++i) {
        if (DirectoryExistsExpanded(def.driverPackageRoots[i])) return true;
    }
    return false;
}

SoftwareStatus EvaluateDefStatus(const TargetDef& def,
                                 SC_HANDLE scm,
                                 const ENUM_SERVICE_STATUS_PROCESSW* allSvcs,
                                 DWORD svcCount) {
    const bool includeDrivers = AreDriversActive(def);
    bool installed = false;
    bool anyRunning = false;
    bool allRunningDisabledConfig = true;

    for (DWORD i = 0; i < svcCount; ++i) {
        if (!MatchesTargetService(allSvcs[i].lpServiceName, def, includeDrivers)) {
            continue;
        }
        installed = true;
        if (allSvcs[i].ServiceStatusProcess.dwCurrentState != SERVICE_STOPPED) {
            anyRunning = true;
            DWORD startType = SERVICE_AUTO_START;
            DWORD svcType = 0;
            if (!QueryServiceStartType(scm, allSvcs[i].lpServiceName, startType, svcType) ||
                startType != SERVICE_DISABLED) {
                allRunningDisabledConfig = false;
            }
        }
    }

    if (anyRunning) {
        return allRunningDisabledConfig ? SoftwareStatus::RebootRequired : SoftwareStatus::Enabled;
    }

    if (HasAnyMatchingProcess(def)) {
        return SoftwareStatus::Enabled;
    }

    if (installed || (def.isFnKeys && HasFnKeysUwpApp())) {
        return SoftwareStatus::Disabled;
    }

    return SoftwareStatus::NotFound;
}

bool SetSingleServiceEnabled(SC_HANDLE scm, const wchar_t* name, bool enable, bool& outRebootRequired) {
    DWORD access = SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG | SERVICE_QUERY_STATUS |
                   (enable ? SERVICE_START : SERVICE_STOP);
    SC_HANDLE svc = OpenServiceW(scm, name, access);
    if (!svc) {
        // Retry without STOP/START if driver rejects stop permission
        svc = OpenServiceW(scm, name, SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG | SERVICE_QUERY_STATUS);
        if (!svc) return false;
    }

    DWORD startType = SERVICE_AUTO_START;
    DWORD svcType = 0;
    QueryServiceStartType(scm, name, startType, svcType);

    DWORD targetStart = enable
        ? ((svcType & (SERVICE_KERNEL_DRIVER | SERVICE_FILE_SYSTEM_DRIVER)) ? SERVICE_DEMAND_START : SERVICE_AUTO_START)
        : SERVICE_DISABLED;

    bool changed = ChangeServiceConfigW(
        svc, SERVICE_NO_CHANGE, targetStart, SERVICE_NO_CHANGE,
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) != FALSE;

    SERVICE_STATUS_PROCESS ssp{};
    DWORD bytes = 0;
    if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &bytes)) {
        if (enable) {
            if (ssp.dwCurrentState != SERVICE_RUNNING && ssp.dwCurrentState != SERVICE_START_PENDING) {
                StartServiceW(svc, 0, nullptr);
            }
        } else {
            if (ssp.dwCurrentState != SERVICE_STOPPED) {
                SERVICE_STATUS ctrlStatus{};
                if (ControlService(svc, SERVICE_CONTROL_STOP, &ctrlStatus)) {
                    const ULONGLONG deadline = GetTickCount64() + 10000ULL;
                    while (GetTickCount64() < deadline) {
                        Sleep(150);
                        if (!QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO,
                                                  reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &bytes)) {
                            break;
                        }
                        if (ssp.dwCurrentState == SERVICE_STOPPED) {
                            break;
                        }
                    }
                    if (ssp.dwCurrentState != SERVICE_STOPPED) {
                        outRebootRequired = true;
                    }
                } else {
                    DWORD err = GetLastError();
                    if (err != ERROR_SERVICE_NOT_ACTIVE) {
                        outRebootRequired = true;
                    }
                }
            }
        }
    }

    CloseServiceHandle(svc);
    return changed;
}

bool EnumAllServices(SC_HANDLE scm, HeapBuffer& outBuf, DWORD& outCount) {
    outCount = 0;
    DWORD needed = 0;
    DWORD resume = 0;
    EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32 | SERVICE_DRIVER,
                          SERVICE_STATE_ALL, nullptr, 0, &needed, &outCount, &resume, nullptr);
    if (needed == 0 || needed > 4u * 1024u * 1024u) return false;

    HeapBuffer buf(needed);
    if (!buf.ptr) return false;
    resume = 0;
    if (!EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32 | SERVICE_DRIVER,
                               SERVICE_STATE_ALL, reinterpret_cast<LPBYTE>(buf.ptr),
                               needed, &needed, &outCount, &resume, nullptr)) {
        return false;
    }

    outBuf.ptr = buf.ptr;
    buf.ptr = nullptr;
    return true;
}

} // namespace

bool SoftwareDisablerReport::HasAnyActiveConflict() const {
    for (const auto& item : items) {
        if (item.status == SoftwareStatus::Enabled) return true;
    }
    return false;
}

bool SoftwareDisablerReport::HasAnyDetected() const {
    for (const auto& item : items) {
        if (item.status != SoftwareStatus::NotFound) return true;
    }
    return false;
}

bool SoftwareDisablerReport::NeedsReboot() const {
    for (const auto& item : items) {
        if (item.status == SoftwareStatus::RebootRequired) return true;
    }
    return false;
}

SoftwareStatus SoftwareDisablerReport::StatusOf(SoftwareTarget target) const {
    size_t idx = static_cast<size_t>(target);
    if (idx >= static_cast<size_t>(SoftwareTarget::Count)) return SoftwareStatus::NotFound;
    return items[idx].status;
}

const wchar_t* SoftwareTargetDisplayName(SoftwareTarget target) {
    const TargetDef* def = FindDef(target);
    return def ? def->displayName : L"";
}

SoftwareDisablerReport ProbeLenovoSoftware() {
    SoftwareDisablerReport report{};
    for (size_t i = 0; i < static_cast<size_t>(SoftwareTarget::Count); ++i) {
        SoftwareTarget t = static_cast<SoftwareTarget>(i);
        report.items[i].target = t;
        report.items[i].displayName = SoftwareTargetDisplayName(t);
        report.items[i].status = SoftwareStatus::NotFound;
    }

    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE);
    if (!scm) return report;

    HeapBuffer svcBuf(0);
    DWORD svcCount = 0;
    const ENUM_SERVICE_STATUS_PROCESSW* svcs = nullptr;
    if (EnumAllServices(scm, svcBuf, svcCount)) {
        svcs = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(svcBuf.ptr);
    }

    for (size_t i = 0; i < static_cast<size_t>(SoftwareTarget::Count); ++i) {
        const TargetDef* def = FindDef(static_cast<SoftwareTarget>(i));
        if (def && svcs) {
            report.items[i].status = EvaluateDefStatus(*def, scm, svcs, svcCount);
        }
    }

    CloseServiceHandle(scm);
    return report;
}

SoftwareActionResult SetLenovoSoftwareEnabled(SoftwareTarget target, bool enable) {
    SoftwareActionResult res{};
    const TargetDef* def = FindDef(target);
    if (!def) {
        wcscpy_s(res.message, 256, L"Unknown target.");
        return res;
    }

    SetScheduledTasksEnabled(*def, enable);

    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE);
    if (!scm) {
        wcscpy_s(res.message, 256, L"Failed to open Service Control Manager.");
        return res;
    }

    bool rebootNeeded = false;
    {
        HeapBuffer svcBuf(0);
        DWORD svcCount = 0;
        if (EnumAllServices(scm, svcBuf, svcCount)) {
            const auto* svcs = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(svcBuf.ptr);
            const bool includeDrivers = AreDriversActive(*def);

            // First update regular services, then kill lingering processes, then drivers (matching LLT order).
            for (DWORD i = 0; i < svcCount; ++i) {
                if (MatchesTargetService(svcs[i].lpServiceName, *def, false)) {
                    SetSingleServiceEnabled(scm, svcs[i].lpServiceName, enable, rebootNeeded);
                }
            }

            if (!enable) {
                KillMatchingProcesses(*def);
            }

            if (includeDrivers) {
                for (DWORD i = 0; i < svcCount; ++i) {
                    const wchar_t* sName = svcs[i].lpServiceName;
                    bool isDriver = false;
                    for (size_t d = 0; d < def->driverPrefixCount; ++d) {
                        if (StartsWithInsensitive(sName, def->driverPrefixes[d])) {
                            isDriver = true;
                            break;
                        }
                    }
                    if (isDriver) {
                        SetSingleServiceEnabled(scm, sName, enable, rebootNeeded);
                    }
                }
            }
        }
    }

    SetStartupEntriesForHive(HKEY_CURRENT_USER, *def, enable);
    SetStartupEntriesForHive(HKEY_LOCAL_MACHINE, *def, enable);
    if (def->isFnKeys) {
        SetUwpStartupEnabled(L"LenovoUtility", L"LenovoUtilityID", enable);
    }

    HeapBuffer postBuf(0);
    DWORD postCount = 0;
    SoftwareStatus postStatus = SoftwareStatus::NotFound;
    if (EnumAllServices(scm, postBuf, postCount)) {
        postStatus = EvaluateDefStatus(
            *def, scm, reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(postBuf.ptr), postCount);
    }
    CloseServiceHandle(scm);

    if (!enable && rebootNeeded && postStatus != SoftwareStatus::NotFound) {
        postStatus = SoftwareStatus::RebootRequired;
    }

    res.ok = true;
    res.rebootRequired = (!enable && (rebootNeeded || postStatus == SoftwareStatus::RebootRequired));
    res.newStatus = postStatus;
    swprintf_s(res.message, 256, L"%ls %ls.",
               def->displayName,
               enable ? L"re-enabled" : (res.rebootRequired ? L"disabled (restart required)" : L"disabled"));
    return res;
}
