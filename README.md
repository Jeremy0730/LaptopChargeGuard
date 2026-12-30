<div align="center">

# LaptopChargeGuard

**Native C++17 / Win32 tray utility using ~2 MB of RAM: hardware charge limit + EC bypass power + live monitoring.**

For HONOR / HUAWEI / ASUS / Lenovo — charge capping without the vendor battery/manager suite.

[English](README.md) | [简体中文](README.zh-CN.md)

[![Release](https://img.shields.io/github/v/release/Jeremy0730/LaptopChargeGuard?style=flat-square&color=2563eb)](https://github.com/Jeremy0730/LaptopChargeGuard/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-16a34a?style=flat-square)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20x64-0ea5e9?style=flat-square)](#download--install)
[![Language](https://img.shields.io/badge/C%2B%2B17-Pure%20Win32%20GDI-6366f1?style=flat-square)](#build-from-source)
[![Memory](https://img.shields.io/badge/Idle%20RAM-~2%20MB-10b981?style=flat-square)](#features)

<br/>

<table>
  <tr>
    <td align="center"><img src="docs/preview-en.png" alt="LaptopChargeGuard English UI" width="360"/></td>
    <td align="center"><img src="docs/preview-zh.png" alt="LaptopChargeGuard Chinese UI" width="360"/></td>
  </tr>
</table>

</div>

---

## Features

- **~2 MB idle RAM, 0 B/s idle disk I/O** — pure C++17 + Win32 GDI. No .NET, WPF, Electron, or WebView2. Idle: no WMI queries, no disk writes.
- **Hardware EC charge limiting & bypass** — sets the embedded controller’s charge thresholds; AC bypasses the battery past the upper limit.
- **Multi-brand backends** — auto-selects HONOR/HUAWEI, ASUS, ThinkPad, or IdeaPad/Legion control; other models get read-only telemetry.
- **Live hardware telemetry** — %, W, V, charge/discharge current, remaining/full/design Wh, health %, cycle count, ETA; CPU / battery / NVMe (optional NVIDIA dGPU) temps; CPU/RAM usage.
- **Pin on top + fullscreen auto-hide** — drag the popup anywhere; hides under fullscreen games/video/presentations and restores without stealing focus.
- **EN / 中文** — follows system language; switch via `EN` / `中` in the popup or tray menu.
- **Manual updater** — WinHTTP → GitHub Releases, SHA-256 via BCrypt, then runs the verified installer (portable opens the download page).
- **Standalone installer** — `LaptopChargeGuard-Setup.exe` embeds the main EXE as a Win32 resource; no runtime deps.

## Is my laptop supported?

Charge control: **HONOR, HUAWEI, ASUS, Lenovo ThinkPad, Lenovo IdeaPad / Legion**. Other Windows laptops: read-only battery/health/temp. Dell charge control: not implemented.

Table below, or `LaptopChargeGuard.exe --diag` after install.

## Supported Hardware Backends

| Brand / Platform | Backend Interface | Capabilities |
| --- | --- | --- |
| **HONOR / HUAWEI** | `root\wmi` `OemWMIMethod` (`HWMI_0` / `HWMI_1`) | Home (40–70%), Office (70–90%), Travel (95–100%), Charge to 100% Once, CPU & Battery thermal sensors |
| **ASUS** | `AsusAtkWmi_WMNB` | Charge limit presets (60%, 80%, 100%) |
| **Lenovo ThinkPad** | `Lenovo_SetBiosSetting` | Start/stop BIOS charge thresholds |
| **Lenovo IdeaPad / Legion** | `\\.\EnergyDrv` | Conservation Mode toggle |
| **Dell** | — | Read-only telemetry (charge control is not implemented yet) |
| **All Other Windows Laptops** | Native Win32 Battery & Storage IOCTLs | Universal read-only battery, health, NVMe SSD temp & CPU/RAM telemetry |

## Download & Install

1. Download **`LaptopChargeGuard-Setup.exe`** (or portable **`LaptopChargeGuard.exe`**) from the [Latest Release](https://github.com/Jeremy0730/LaptopChargeGuard/releases/latest).
2. Run the installer — one UAC prompt, installs to `Program Files\LaptopChargeGuard`, optional startup + elevated helper task (`LaptopChargeGuardHelper`) for prompt-free EC control. Settings in `%LOCALAPPDATA%\LaptopChargeGuard`. Portable copies itself into `Program Files\LaptopChargeGuard` when hardware control is authorized (the elevated task must not run a replaceable binary).
3. Left-click the tray % icon for the popup; right-click for mode, language, updates.

## CLI Options

```powershell
LaptopChargeGuard.exe --diag           # Print detected hardware, backend, EC thresholds, battery & temps
LaptopChargeGuard.exe --check-update   # Query GitHub Releases for a newer version
LaptopChargeGuard.exe --selftest [dir] # Render 150% DPI zh/en UI previews and run self-checks
LaptopChargeGuard.exe --read           # Read current hardware start/stop thresholds
LaptopChargeGuard.exe --set 40 70      # Apply start/stop charge thresholds (requires authorized helper)
```

## Build from Source

Building needs Windows and Microsoft Visual C++ (MSVC). The release workflow uses the same script.

1. Install [Visual Studio or Build Tools for Visual Studio](https://visualstudio.microsoft.com/downloads/) with the **Desktop development with C++** workload (includes the Windows SDK).
2. Open **x64 Native Tools Command Prompt for VS** from the Start menu. The plain "Developer PowerShell" may default to 32-bit tools, which will not link.
3. Build:

```bat
git clone https://github.com/Jeremy0730/LaptopChargeGuard.git
cd LaptopChargeGuard
powershell -ExecutionPolicy Bypass -File scripts\build-msvc.ps1
```

### Output

- `bin/LaptopChargeGuard.exe` (~1.1 MB)
- `bin/LaptopChargeGuard-Setup.exe` (~1.4 MB)

### Run your build

On Windows, from the repository root in PowerShell:

```powershell
.\bin\LaptopChargeGuard.exe --diag   # Check hardware detection first; changes nothing
.\bin\LaptopChargeGuard.exe          # Start the tray app
```

- Only one instance runs at a time. Exit any running copy from its tray menu first, or the new build closes silently.
- Monitoring needs no administrator rights. Changing charge limits does: authorize it in the app (one UAC prompt), which copies the program to `Program Files\LaptopChargeGuard`.
- To test the full installation, run `bin\LaptopChargeGuard-Setup.exe`.

## License

[MIT License](LICENSE) © 2026 Jeremy Jianlong Chen
