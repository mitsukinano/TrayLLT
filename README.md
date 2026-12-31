<div align="center">

<img src="https://cdn.jsdelivr.net/gh/devicons/devicon/icons/windows11/windows11-original.svg" width="56" alt="Windows" />
&nbsp;&nbsp;&nbsp;
<img src="https://cdn.jsdelivr.net/gh/devicons/devicon/icons/cplusplus/cplusplus-original.svg" width="56" alt="C++" />
&nbsp;&nbsp;&nbsp;
<img src="https://raw.githubusercontent.com/ziglang/logo/master/zig-mark.svg" width="56" alt="Zig" />

# TrayLLT

**Native C++ system-tray companion for daily Lenovo Legion Toolkit toggles, modes, Smart Fn Lock, and OSD notifications**

[![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%7C%2011%20(x64)-0078D6?style=for-the-badge&logo=windows11&logoColor=white)](#requirements)
[![Language](https://img.shields.io/badge/C%2B%2B-20-00599C?style=for-the-badge&logo=cplusplus&logoColor=white)](#build-from-source)
[![Compiler](https://img.shields.io/badge/Built%20with-Zig%200.17-F7A41D?style=for-the-badge&logo=zig&logoColor=white)](https://ziglang.org/)
[![License](https://img.shields.io/badge/License-GPL--3.0-blue?style=for-the-badge)](LICENSE)

<br/>

<img src="assets/preview.jpg" width="380" alt="TrayLLT Quick Panel and Tray Icon" />

</div>

---

> [!NOTE]
> Personal utility built with [Google Antigravity](https://antigravity.google/).
> Verified on **Lenovo LOQ 15IRX9 (`83DV`, Windows 11)**. Other Lenovo models follow LLT's WMI/IOCTL compatibility mapping (untested; Fn Lock mapping can be overridden via `InvertHardwareState` in `TrayLLT.ini`). Provided as-is under GPL-3.0.

> [!IMPORTANT]
> **Lighter replacement for Lenovo Legion Toolkit focused on core daily controls.** TrayLLT keeps only core hardware toggles, power/GPU modes, Smart Fn Lock, OSD notifications, and initial laptop setup instead of replicating every feature from [Lenovo Legion Toolkit](https://github.com/LenovoLegionToolkit-Team/LenovoLegionToolkit).
> Initial laptop setup (system/driver verification and reversibly disabling conflicting `Lenovo Vantage`, `Lenovo Fn & Function Keys`, `Legion Zone`, and `Legion Space` services, scheduled tasks, and startup entries) is now built into TrayLLT via the Setup Assistant, so full LLT is no longer required for setup. However, TrayLLT does not cover all LLT features yet: keyboard RGB lighting, custom TDP/fan curves (God Mode), display controls, GPU overclocking, and automation actions are not available. A future update may expand coverage further.
> If only Smart Fn Lock is needed (without tray controls or elevation), see the standalone [SmartFnLock](https://github.com/mitsukinano/SmartFnLock) repository.

---

## Architecture

A single native Windows process exposes a tray quick panel, an app settings context menu, floating OSD notifications, a guided setup assistant, an `About` dialog, and a low-latency `SmartFnLock` worker thread talking directly to `\\.\EnergyDrv`, `root\WMI`, Core Audio, UEFI firmware variables, and Windows SCM / Task Scheduler APIs.

```mermaid
flowchart LR
    Tray["System Tray Icon"] -->|Left Click| Flyout["Tray Flyout (Direct2D)"]
    Tray -->|Right Click| Menu["App Settings Menu"]
    Menu --> Setup["Setup Assistant + About"]
    Setup --> Disabler["SCM / Task Scheduler / Registry Disabler"]
    Flyout --> Features["Feature Manager"]
    Listeners["DriverKey + WMI Listeners"] --> Features
    Listeners --> OSD["Floating OSD Popup"]
    Features --> OSD
    Features --> Energy["\\\\.\\EnergyDrv (IOCTLs)"]
    Features --> WMI["root\\WMI (GameZone / OtherMethod / Utility)"]
    Features --> Audio["Core Audio (Microphone)"]
    Features --> UEFI["UEFI Variable (Flip To Start)"]
    Hook["WH_KEYBOARD_LL Hook"] --> SmartFn["SmartFnLock Worker Thread"]
    SmartFn --> Energy
```

---

## Features

- **[Tray Power Modes](#tray-power-modes):** Switch power modes directly from the tray menu, configure separate battery and plugged-in defaults, choose a tray icon mode style (`Monochrome (Off)`, `Accent`, or `Letter Badge`), and support ThinkBook ITS (`LenovoProcessManagement` / `LITSSVC`) fallback when GameZone WMI is unavailable.
- **Quick Toggles (Left-Click Tray Flyout):**
  - **Microphone:** Mute/unmute active capture endpoints via Core Audio (syncs mic LED where supported)
  - **Touchpad Lock:** Precision Touchpad (`Ctrl+Win+F24`) or GameZone WMI (`SetTPStatus`)
  - **Fn Lock:** Direct `\\.\EnergyDrv` IOCTL (`0x831020E8`) with automatic LOQ/Legion mapping
  - **Windows Key Lock:** GameZone WMI (`SetWinKeyStatus`)
  - **Overnight Battery Charging:** `\\.\EnergyDrv` IOCTL (`0x83102150`)
  - **Flip To Start:** `CapabilityData` WMI (`0x00030000`) or UEFI `FBSWIF` fallback
- **Mode Selectors (Left-Click Tray Flyout):**
  - **Power Mode:** `Quiet`, `Balance`, `Performance` (and `Extreme` where supported), synced with Windows Power Mode overlay
  - **Battery Mode:** `Conservation`, `Normal`, `Rapid Charge` (`0x831020F8`)
  - **Always on USB:** `Off`, `When Sleeping`, `Always`
  - **Instant Boot:** `Off`, `AC Adapter`, `USB-PD`, `AC + USB-PD`
  - **GPU Working Mode:** `Hybrid`, `Hybrid-iGPU`, `Hybrid-Auto`, `dGPU` (and `UMA` where BIOS supports it)
- **Smart Fn Lock (Integrated from [SmartFnLock](https://github.com/mitsukinano/SmartFnLock)):**
  - Temporarily turns Fn Lock `OFF` while `Ctrl`, `Alt`, or `Shift` is held, then restores `ON` on release
  - Zero-allocation `WH_KEYBOARD_LL` callback, `THREAD_PRIORITY_ABOVE_NORMAL` worker thread, cached state, `0 ms` default hold threshold
- **Floating OSD Notifications:**
  - Borderless, non-activating monochrome OSD popup (with mode accent and thermal level dots for Power Mode) triggered by flyout changes, hardware Fn hotkeys (`Fn+Q`, `Fn+Esc`, `Fn+F4`, `Fn+F10`, camera toggle, Win Key Lock), `Caps Lock`, and `Num Lock`
- **Setup Assistant & Conflicting Software Disabler:**
  - Guided 5-step onboarding (`TrayLLT.exe --setup`, auto-open on first run/active conflicts, or tray menu -> `Setup Assistant...`) to inspect `EnergyDrv`/WMI status and reversibly disable conflicting `Lenovo Vantage`, `Lenovo Fn & Function Keys`, `Legion Zone`, and `Legion Space` services, scheduled tasks, and startup entries
- **System Integration:**
  - Elevated manifest (`requireAdministrator`) with Task Scheduler startup entry (`HIGHEST` privilege, no UAC prompt at logon)
  - App-settings context menu (`Switch Mode`, `Power Options`, `Smart Fn Lock`, `Notifications`, `Tray Icon`, `Setup Assistant...`, `Run at Windows Startup`, `Advanced >` probe & config, `About TrayLLT`, `Exit`)
  - Portable `TrayLLT.ini` configuration next to the executable
  - `About TrayLLT` dialog from the tray menu showing version, developer GitHub profile (`@mitsukinano`), repository link, and license
  - Hardware capability probe and driver benchmark via `TrayLLT.exe --probe` or `Advanced -> Hardware Probe & Benchmark...`

---

## Requirements

- Windows 10 / 11 (x64)
- Compatible Lenovo laptop (LOQ / Legion / IdeaPad / Yoga / ThinkBook) with Lenovo ACPIVPC / Energy driver (`\\.\EnergyDrv`) installed
- Administrator privileges (required for `root\WMI` methods, UEFI `FBSWIF`, and elevated-window `SmartFnLock` hooks)

> [!TIP]
> Run `TrayLLT.exe --probe` from an elevated terminal to inspect supported features and driver latency on the machine.

> [!NOTE]
> Prebuilt binaries from GitHub Releases are unsigned and request Administrator elevation while using global keyboard hooks and kernel driver IOCTLs, which may trigger Windows SmartScreen or AV heuristics. Verify the release SHA-256 checksum or compile locally from source using `build.bat`.

---

## Configuration (`TrayLLT.ini`)

Created automatically next to `TrayLLT.exe` on first run:

```ini
[SmartFnLock]
Enabled=1
TriggerCtrl=1
TriggerAlt=1
TriggerShift=1
HoldThresholdMs=0
InvertHardwareState=-1

[General]
ShowNotifications=1
CapsNumLockNotifications=1
NotificationDurationMs=1500
NotificationPosition=1
AllowAllPowerModesOnBattery=0
SyncWindowsPowerMode=1
TrayIconStyle=0
BatteryDefault=-1
ACDefault=-1
OnboardingCompleted=1
```

- `InvertHardwareState`: `-1` = auto-detect from BIOS registry, `0` = force normal (`0xE` On / `0xF` Off), `1` = force inverted.
- `NotificationPosition`: `0` = Bottom Right, `1` = Bottom Center, `2` = Top Right, `3` = Top Center.
- `TrayIconStyle`: `0` = Monochrome (Off), `1` = Accent (`L.` + dot tinted to active Power Mode with subtle glow), `2` = Letter Badge (`5x7` `Q`/`B`/`P`/`E`/`C`/`?`). Legacy `ShowModeIcon=1` maps to `2` on load.
- `BatteryDefault` / `ACDefault`: `-1` = Unchanged, `0` = Quiet, `1` = Balance, `2` = Performance, `223` = Extreme.

---

## Tray Power Modes

Right-click the tray icon on supported systems to open **Switch Mode**, configure **Power Options**, or pick a **Tray Icon** style:

- **Tray Icon Styles:**
  - **Monochrome (Off):** Standard Windows theme-adaptive `L.` glyph without power mode tinting.
  - **Accent:** Borderless `L.` glyph colored by the active power mode with a subtle glow.
  - **Letter Badge:** Solid `5x7` mode badge (`Q` = Quiet, `B` = Balance, `P` = Performance, `E` = Extreme, `C` = Custom, `?` = unknown/unconfirmed).
- **Battery Default & Plugged-in Default:** Both start at **Unchanged** (`-1`). A selected default applies at startup, when AC/battery power source changes, or when changing the active source default. Manual overrides persist across repeated power notifications. Battery restrictions still apply unless **Allow Performance on Battery** is enabled.
- **ThinkBook ITS Fallback:** If Lenovo GameZone WMI cannot supply a power mode, TrayLLT probes `LenovoProcessManagement` `PowerSlider` (version `8192` or newer) or `LITSSVC` (`ControlService` requests). **Power Options -> Power Mode Diagnostics...** inspects active interfaces and registry readings without modifying modes. In ITS mode TrayLLT skips raw `EnergyDrv` key registration so Lenovo Hotkeys can continue handling `Fn+Q`, while WMI notifications remain active. Register mappings follow [ThinkBook Toolkit](https://github.com/lhzlhz419/ThinkBookToolkit).

---

## Build from Source

Requires [Zig](https://ziglang.org/) (`zig c++`):

```bat
winget install -e --id zig.zig
build.bat
```

---

## Credits & Acknowledgements

<table>
  <tr>
    <td align="center" width="110">
      <a href="https://github.com/LenovoLegionToolkit-Team/LenovoLegionToolkit">
        <img src="https://raw.githubusercontent.com/LenovoLegionToolkit-Team/LenovoLegionToolkit/master/assets/logo.png" width="56" alt="Lenovo Legion Toolkit" />
      </a>
    </td>
    <td>
      <strong><a href="https://github.com/LenovoLegionToolkit-Team/LenovoLegionToolkit">Lenovo Legion Toolkit (LLT)</a></strong><br/>
      Originally created by <a href="https://github.com/BartoszCichecki/LenovoLegionToolkit">Bartosz Cichecki</a> and maintained by <strong>LenovoLegionToolkit-Team</strong>.<br/>
      Reference for <code>\\.\EnergyDrv</code> IOCTLs, <code>root\WMI</code> classes, UEFI <code>FBSWIF</code>, hardware compatibility mapping, and event listeners.
    </td>
  </tr>
  <tr>
    <td align="center" width="110">
      <a href="https://github.com/mitsukinano/SmartFnLock">
        <img src="https://cdn.jsdelivr.net/gh/devicons/devicon/icons/cplusplus/cplusplus-original.svg" width="48" alt="SmartFnLock" />
      </a>
    </td>
    <td>
      <strong><a href="https://github.com/mitsukinano/SmartFnLock">SmartFnLock</a></strong><br/>
      Standalone Smart Fn Lock utility whose <code>\\.\EnergyDrv</code> client and modifier-override engine are integrated into TrayLLT.
    </td>
  </tr>
  <tr>
    <td align="center" width="110">
      <a href="https://lucide.dev/">
        <img src="https://lucide.dev/logo.light.svg" width="48" alt="Lucide Icons" />
      </a>
    </td>
    <td>
      <strong><a href="https://lucide.dev/">Lucide Icons</a></strong><br/>
      Vector icons (ISC/MIT) compiled into Direct2D geometries for the quick panel and floating OSD.
    </td>
  </tr>
  <tr>
    <td align="center" width="110">
      <a href="https://antigravity.google/">
        <img src="https://antigravity.google/assets/image/antigravity-logo.png" width="52" alt="Google Antigravity" />
      </a>
    </td>
    <td>
      <strong><a href="https://antigravity.google/">Google Antigravity</a></strong><br/>
      AI coding agent used to write and verify this native C++ implementation.
    </td>
  </tr>
  <tr>
    <td align="center" width="110">
      <a href="https://ziglang.org/">
        <img src="https://raw.githubusercontent.com/ziglang/logo/master/zig-mark.svg" width="52" alt="Zig" />
      </a>
    </td>
    <td>
      <strong><a href="https://ziglang.org/">Zig Toolchain</a></strong><br/>
      Used (<code>zig c++</code>) to compile the standalone Windows executable without Visual Studio.
    </td>
  </tr>
</table>

---

## Disclaimer & License

Not officially affiliated with or endorsed by Lenovo. *Lenovo*, *Legion*, and *LOQ* are trademarks of Lenovo.

Licensed under the **GNU General Public License v3.0** ([LICENSE](LICENSE)). Provided **AS IS** without warranty.
