<div align="center">

# LaptopChargeGuard

**内存占用约 2 MB 的原生 C++17 / Win32 托盘程序：硬件充电上限 + EC 旁路供电 + 实时监控。**

面向荣耀 / 华为 / 华硕 / 联想，限充但不装厂商电池管家。

[English](README.md) | [简体中文](README.zh-CN.md)

[![Release](https://img.shields.io/github/v/release/Jeremy0730/LaptopChargeGuard?style=flat-square&color=2563eb)](https://github.com/Jeremy0730/LaptopChargeGuard/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-16a34a?style=flat-square)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20x64-0ea5e9?style=flat-square)](#下载与安装)
[![Language](https://img.shields.io/badge/C%2B%2B17-Pure%20Win32%20GDI-6366f1?style=flat-square)](#从源码构建)
[![Memory](https://img.shields.io/badge/空闲内存-~2%20MB-10b981?style=flat-square)](#功能)

<br/>

<table>
  <tr>
    <td align="center"><img src="docs/preview-zh.png" alt="LaptopChargeGuard 中文界面" width="360"/></td>
    <td align="center"><img src="docs/preview-en.png" alt="LaptopChargeGuard 英文界面" width="360"/></td>
  </tr>
</table>

</div>

---

## 功能

- **空闲内存约 2 MB，空闲磁盘 0 写入** — 纯 C++17 + Win32 GDI。无 .NET / WPF / Electron / WebView2。空闲不查 WMI、不写磁盘。
- **硬件 EC 充电阈值与旁路** — 直接写主板 EC 上下限；到上限后交流电旁路供电，少做微充微放。
- **多品牌后端** — 自动匹配荣耀/华为、华硕、ThinkPad、小新/拯救者；其他机型只读监控。
- **实时硬件信息** — 电量、功率、电压、充放电电流、剩余/满充/设计容量、健康度、循环次数、预计续航/充满时间；CPU / 电池 / NVMe（可选 NVIDIA 独显）温度；CPU/内存占用。
- **置顶 + 全屏自动收起** — 弹窗可拖动；进游戏/全屏视频/演示时隐藏，退出后不抢焦点恢复。
- **中 / EN** — 跟随系统语言；弹窗 `EN` / `中` 或托盘菜单切换。
- **手动检查更新** — WinHTTP 查 GitHub Releases，BCrypt 校验 SHA-256 后运行安装包（绿色版打开下载页）。
- **独立安装包** — `LaptopChargeGuard-Setup.exe` 内嵌主程序 Win32 资源，无运行库依赖。

## 我的笔记本支持吗？

充电控制：**荣耀、华为、华硕、联想 ThinkPad、联想小新/拯救者**。其他 Windows 笔记本：只读电池/健康度/温度。戴尔充电控制：未实现。

见下表，或安装后运行 `LaptopChargeGuard.exe --diag`。

## 支持的硬件后端

| 品牌 / 平台 | 控制接口 | 支持功能 |
| --- | --- | --- |
| **荣耀 HONOR / 华为 HUAWEI** | `root\wmi` `OemWMIMethod`（`HWMI_0` / `HWMI_1`） | 家用护电 (40%–70%)、办公模式 (70%–90%)、差旅满充 (95%–100%)、临时充满一次、CPU 与电池温度读取 |
| **华硕 ASUS** | `AsusAtkWmi_WMNB` | 充电上限切换（60%、80%、100%） |
| **联想 ThinkPad** | `Lenovo_SetBiosSetting` | BIOS 充电起止阈值设置 |
| **联想消费本（小新 / 拯救者等）** | `\\.\EnergyDrv` | 养护模式开关 |
| **戴尔 Dell** | — | 只读监控（尚未实现充电控制） |
| **其他 Windows 笔记本** | 原生 Win32 电池与存储 IOCTL | 通用只读电池、健康度、NVMe 硬盘温度及 CPU/内存监控 |

## 下载与安装

1. 从 [Releases](https://github.com/Jeremy0730/LaptopChargeGuard/releases/latest) 下载 **`LaptopChargeGuard-Setup.exe`**（或绿色版 **`LaptopChargeGuard.exe`**）。
2. 运行安装程序：一次 UAC，安装到 `Program Files\LaptopChargeGuard`，可选开机自启与 `LaptopChargeGuardHelper` 计划任务（之后切模式不再弹 UAC）。配置在 `%LOCALAPPDATA%\LaptopChargeGuard`。绿色版在授权硬件控制时会复制到 `Program Files\LaptopChargeGuard`（提权任务不能跑可被替换的文件）。
3. 左键托盘电量图标打开面板，右键切换模式 / 语言 / 检查更新。

## 命令行参数

```powershell
LaptopChargeGuard.exe --diag           # 输出识别到的硬件、后端、当前阈值、电池与温度信息
LaptopChargeGuard.exe --check-update   # 手动检查 GitHub Releases 最新版本
LaptopChargeGuard.exe --selftest [dir] # 渲染 150% DPI 中英文预览图并执行自检
LaptopChargeGuard.exe --read           # 读取当前硬件充电起止阈值
LaptopChargeGuard.exe --set 40 70      # 设置充电起止阈值（需已授权计划任务）
```

## 从源码构建

需要在 Windows 上用微软 MSVC 编译，正式发布用的也是同一个脚本。

1. 安装 [Visual Studio 或 Visual Studio 生成工具](https://visualstudio.microsoft.com/zh-hans/downloads/)，勾选 **使用 C++ 的桌面开发** 工作负载（自带 Windows SDK）。
2. 从开始菜单打开 **x64 Native Tools Command Prompt for VS**。普通的 “Developer PowerShell” 可能默认使用 32 位工具，会链接失败。
3. 编译：

```bat
git clone https://github.com/Jeremy0730/LaptopChargeGuard.git
cd LaptopChargeGuard
powershell -ExecutionPolicy Bypass -File scripts\build-msvc.ps1
```

### 输出文件

- `bin/LaptopChargeGuard.exe`（约 528 KB）
- `bin/LaptopChargeGuard-Setup.exe`（约 749 KB）

### 运行编译结果

在 Windows 的 PowerShell 中，从仓库根目录执行：

```powershell
.\bin\LaptopChargeGuard.exe --diag   # 先看硬件识别结果，不改任何设置
.\bin\LaptopChargeGuard.exe          # 启动托盘程序
```

- 同一时间只能运行一个实例。请先从托盘菜单退出已在运行的版本，否则新编译的程序会直接退出，没有提示。
- 只看监控不需要管理员权限。修改充电上限需要在程序里授权（一次 UAC），程序会复制到 `Program Files\LaptopChargeGuard`。
- 要测试完整安装流程，运行 `bin\LaptopChargeGuard-Setup.exe`。

## 开源协议

[MIT License](LICENSE) © 2026 Jeremy Jianlong Chen
