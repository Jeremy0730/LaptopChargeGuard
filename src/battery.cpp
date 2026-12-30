#include "battery.h"
#include "l10n.h"
#include "common.h"
#include <windows.h>
#include <setupapi.h>
#include <winioctl.h>
#include <cmath>
#include <cstdio>

namespace lcg {

static const GUID kBatteryClassGuid = { 0x72631e54, 0x78a4, 0x11d0, { 0xbc, 0xf7, 0x00, 0xaa, 0x00, 0xb7, 0xb3, 0x2a } };
static const DWORD kIoctlBatteryQueryTag = 0x294040;
static const DWORD kIoctlBatteryQueryInfo = 0x294044;
static const DWORD kIoctlBatteryQueryStatus = 0x29404C;
static const DWORD kBattPowerOnline = 0x1;
static const DWORD kBattDischarging = 0x2;
static const DWORD kBattCharging = 0x4;

struct BattQueryInfo {
    ULONG BatteryTag;
    ULONG InformationLevel;
    LONG AtRate;
};

struct BattInfo {
    ULONG Capabilities;
    BYTE Technology;
    BYTE Reserved[3];
    BYTE Chemistry[4];
    ULONG DesignedCapacity;
    ULONG FullChargedCapacity;
    ULONG DefaultAlert1;
    ULONG DefaultAlert2;
    ULONG CriticalBias;
    ULONG CycleCount;
};

struct BattWaitStatus {
    ULONG BatteryTag;
    ULONG Timeout;
    ULONG PowerState;
    ULONG LowCapacity;
    ULONG HighCapacity;
};

struct BattStatus {
    ULONG PowerState;
    ULONG Capacity;
    ULONG Voltage;
    LONG Rate;
};

static ULONGLONG g_staticCachedTick = 0;
static bool g_hasDesign = false;
static int g_designMwh = 0;
static bool g_hasFull = false;
static int g_fullMwh = 0;
static bool g_hasCycles = false;
static int g_cycles = 0;

static void ApplyCachedStatic(BatterySnapshot& snap) {
    if (g_hasDesign) { snap.hasDesign = true; snap.designMwh = g_designMwh; }
    if (g_hasFull) { snap.hasFull = true; snap.fullMwh = g_fullMwh; }
    if (g_hasCycles) { snap.hasCycles = true; snap.cycles = g_cycles; }
}

static HANDLE OpenFirstBattery() {
    GUID guid = kBatteryClassGuid;
    HDEVINFO set = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return INVALID_HANDLE_VALUE;
    HANDLE hBatt = INVALID_HANDLE_VALUE;
    SP_DEVICE_INTERFACE_DATA data = {};
    data.cbSize = sizeof(data);
    if (SetupDiEnumDeviceInterfaces(set, nullptr, &guid, 0, &data)) {
        DWORD req = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &data, nullptr, 0, &req, nullptr);
        if (req > 0 && req < 4096) {
            std::vector<BYTE> buf(req);
            auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
            detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
            if (SetupDiGetDeviceInterfaceDetailW(set, &data, detail, req, nullptr, nullptr)) {
                hBatt = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
                if (hBatt == INVALID_HANDLE_VALUE) {
                    hBatt = CreateFileW(detail->DevicePath, GENERIC_READ,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
                }
            }
        }
    }
    SetupDiDestroyDeviceInfoList(set);
    return hBatt;
}

BatterySnapshot BatteryMonitor::ReadIdle() {
    BatterySnapshot snap;
    SYSTEM_POWER_STATUS sps = {};
    if (GetSystemPowerStatus(&sps)) {
        snap.powerOnline = (sps.ACLineStatus == 1);
        snap.charging = ((sps.BatteryFlag & 8) != 0);
        if (sps.BatteryLifePercent <= 100) {
            snap.hasPercent = true;
            snap.percent = (int)sps.BatteryLifePercent;
        }
        snap.discharging = !snap.powerOnline && !snap.charging;
        if (sps.BatteryLifeTime != (DWORD)-1 && sps.BatteryLifeTime > 0 && sps.BatteryLifeTime < 7 * 24 * 3600) {
            snap.hasLifeRemaining = true;
            snap.lifeRemainingSec = (int)sps.BatteryLifeTime;
        }
    }
    // On HONOR/HUAWEI and several other laptops, Windows reports BATTERY_CHARGING even when
    // EC hardware bypass has stopped charging (0.0 W). Check kernel IOCTL quickly when on AC.
    if (snap.powerOnline && snap.charging) {
        HANDLE h = OpenFirstBattery();
        if (h != INVALID_HANDLE_VALUE) {
            ULONG timeout = 0, tag = 0;
            DWORD returned = 0;
            if (DeviceIoControl(h, kIoctlBatteryQueryTag, &timeout, sizeof(timeout), &tag, sizeof(tag), &returned, nullptr) && tag != 0) {
                BattWaitStatus wait = {};
                wait.BatteryTag = tag;
                BattStatus st = {};
                if (DeviceIoControl(h, kIoctlBatteryQueryStatus, &wait, sizeof(wait), &st, sizeof(st), &returned, nullptr)) {
                    bool stOnline = (st.PowerState & kBattPowerOnline) != 0;
                    bool stDis = (st.PowerState & kBattDischarging) != 0;
                    if (stOnline && !stDis && st.Rate >= 0 && st.Rate < 300) {
                        snap.charging = false;
                    }
                }
            }
            CloseHandle(h);
        }
    }
    ApplyCachedStatic(snap);
    return snap;
}

BatterySnapshot BatteryMonitor::ReadLive() {
    BatterySnapshot snap = ReadIdle();
    HANDLE h = OpenFirstBattery();
    if (h == INVALID_HANDLE_VALUE) return snap;

    ULONG timeout = 0, tag = 0;
    DWORD returned = 0;
    if (DeviceIoControl(h, kIoctlBatteryQueryTag, &timeout, sizeof(timeout), &tag, sizeof(tag), &returned, nullptr) && tag != 0) {
        BattWaitStatus wait = {};
        wait.BatteryTag = tag;
        BattStatus st = {};
        if (DeviceIoControl(h, kIoctlBatteryQueryStatus, &wait, sizeof(wait), &st, sizeof(st), &returned, nullptr)) {
            snap.powerOnline = (st.PowerState & kBattPowerOnline) != 0;
            snap.charging = (st.PowerState & kBattCharging) != 0;
            snap.discharging = (st.PowerState & kBattDischarging) != 0;
            if (st.Voltage > 0 && st.Voltage < 100000) {
                snap.hasVoltage = true;
                snap.voltageMv = (int)st.Voltage;
            }
            if (st.Capacity > 0 && st.Capacity < 2000000) {
                snap.hasRemaining = true;
                snap.remainingMwh = (int)st.Capacity;
            }
            snap.hasChargeRate = true;
            snap.hasDischargeRate = true;
            if (st.Rate > 0 && st.Rate < 500000) {
                snap.chargeRateMw = (int)st.Rate;
                snap.dischargeRateMw = 0;
            } else if (st.Rate < 0 && st.Rate > -500000) {
                snap.dischargeRateMw = (int)(-st.Rate);
                snap.chargeRateMw = 0;
            } else {
                snap.chargeRateMw = 0;
                snap.dischargeRateMw = 0;
            }
            if (snap.powerOnline && snap.charging && !snap.discharging && snap.hasChargeRate && snap.chargeRateMw < 300) {
                snap.charging = false;
            }
        }

        ULONGLONG now = GetTickCount64();
        if (!g_hasFull || (now - g_staticCachedTick) > 300000ULL) {
            BattQueryInfo q = {};
            q.BatteryTag = tag;
            q.InformationLevel = 0;
            BattInfo info = {};
            if (DeviceIoControl(h, kIoctlBatteryQueryInfo, &q, sizeof(q), &info, sizeof(info), &returned, nullptr)) {
                if (info.DesignedCapacity > 0 && info.DesignedCapacity < 2000000) {
                    g_hasDesign = true;
                    g_designMwh = (int)info.DesignedCapacity;
                }
                if (info.FullChargedCapacity > 0 && info.FullChargedCapacity < 2000000) {
                    g_hasFull = true;
                    g_fullMwh = (int)info.FullChargedCapacity;
                }
                if (info.CycleCount < 100000) {
                    g_hasCycles = true;
                    g_cycles = (int)info.CycleCount;
                }
                g_staticCachedTick = now;
            }
        }
        ApplyCachedStatic(snap);
        if (!snap.hasPercent && snap.hasRemaining && snap.hasFull && snap.fullMwh > 0) {
            int p = (int)std::lround(snap.remainingMwh * 100.0 / snap.fullMwh);
            if (p < 0) p = 0;
            if (p > 100) p = 100;
            snap.hasPercent = true;
            snap.percent = p;
        }
    }
    CloseHandle(h);
    return snap;
}

static std::wstring FormatSpan(int seconds) {
    if (seconds <= 0) return L"";
    if (seconds > 99 * 3600) seconds = 99 * 3600;
    int hours = seconds / 3600;
    int mins = (seconds % 3600) / 60;
    wchar_t buf[32];
    if (hours <= 0) {
        swprintf(buf, 32, L"%dm", mins);
        return buf;
    }
    swprintf(buf, 32, L"%dh %02dm", hours, mins);
    return buf;
}

std::wstring BatteryMonitor::DescribeEstimate(const BatterySnapshot& b, bool thresholdOk, int ecStop, bool chargeOnce) {
    bool discharging = !b.powerOnline && b.hasDischargeRate && b.dischargeRateMw > 0;
    if (discharging) {
        int sec = -1;
        if (b.hasLifeRemaining && b.lifeRemainingSec > 0) {
            sec = b.lifeRemainingSec;
        } else if (b.hasRemaining && b.dischargeRateMw > 0) {
            sec = (int)std::lround((double)b.remainingMwh / (double)b.dischargeRateMw * 3600.0);
        }
        std::wstring span = FormatSpan(sec);
        return span.empty() ? L"" : L10n::EstimateLeft(span);
    }
    bool charging = b.charging && b.hasChargeRate && b.chargeRateMw > 0;
    if (charging) {
        if (!b.hasRemaining || !b.hasFull || b.fullMwh <= 0) return L"";
        int stop = 100;
        if (!chargeOnce && thresholdOk && ecStop > 0 && ecStop < 100) stop = ecStop;
        double target = b.fullMwh * (stop / 100.0);
        double remain = b.remainingMwh;
        if (remain >= target - 50.0) return L"";
        int sec = (int)std::lround((target - remain) / (double)b.chargeRateMw * 3600.0);
        std::wstring span = FormatSpan(sec);
        if (span.empty()) return L"";
        return stop < 100 ? L10n::EstimateTo(stop, span) : L10n::EstimateFull(span);
    }
    if (b.powerOnline && !b.charging && (!b.hasDischargeRate || b.dischargeRateMw == 0)) {
        if (b.hasPercent && b.percent >= 99) return L10n::FullAc();
        return L10n::BypassIdle();
    }
    return L"";
}

} // namespace lcg
