#include "backends.h"
#include "common.h"
#include <windows.h>
#include <algorithm>
#include <memory>

namespace lcg {

static std::wstring ReadRegStr(HKEY root, const wchar_t* subkey, const wchar_t* name) {
    HKEY h = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &h) != ERROR_SUCCESS) return L"";
    wchar_t buf[256] = {};
    DWORD type = 0, cb = sizeof(buf);
    std::wstring out;
    if (RegQueryValueExW(h, name, nullptr, &type, (LPBYTE)buf, &cb) == ERROR_SUCCESS && type == REG_SZ) {
        out = buf;
    }
    RegCloseKey(h);
    return out;
}

HardwareIdentity HardwareIdentity::Read() {
    HardwareIdentity id;
    const wchar_t* key = L"HARDWARE\\DESCRIPTION\\System\\BIOS";
    id.manufacturer = ReadRegStr(HKEY_LOCAL_MACHINE, key, L"SystemManufacturer");
    id.model = ReadRegStr(HKEY_LOCAL_MACHINE, key, L"SystemProductName");
    id.biosVersion = ReadRegStr(HKEY_LOCAL_MACHINE, key, L"BIOSVersion");
    return id;
}

bool HardwareIdentity::ManufacturerContains(const wchar_t* token) const {
    if (!token || !*token) return false;
    std::wstring a = manufacturer, b = token;
    std::transform(a.begin(), a.end(), a.begin(), towupper);
    std::transform(b.begin(), b.end(), b.begin(), towupper);
    return a.find(b) != std::wstring::npos;
}

class HonorHuaweiBackend : public IChargeBackend {
    std::vector<ChargePreset> presets_{
        { "home", L"家用护电 (40%–70%)", 40, 70 },
        { "office", L"办公均衡 (70%–90%)", 70, 90 },
        { "travel", L"差旅满电 (95%–100%)", 95, 100 },
        { "off", L"不限制 (0%–100%)", 0, 100 }
    };
public:
    std::string BackendId() const override { return "HonorHuaweiBackend"; }
    std::wstring DisplayName() const override { return L"HONOR / HUAWEI"; }
    bool RequiresElevation() const override { return true; }
    bool CanControl() const override { return true; }
    const std::vector<ChargePreset>& Presets() const override { return presets_; }
    bool Probe(const HardwareIdentity& id, bool allowWmi) const override {
        if (!id.ManufacturerContains(L"HONOR") && !id.ManufacturerContains(L"HUAWEI")) return false;
        return allowWmi ? WmiHelper::ClassExists(L"ROOT\\WMI", L"OemWMIMethod") : true;
    }
    ThresholdReading ReadThreshold() const override { return WmiHelper::HonorReadThresholds(); }
    ThresholdReading SetThreshold(int start, int stop) const override { return WmiHelper::HonorSetThresholds(start, stop); }
};

class AsusBackend : public IChargeBackend {
    std::vector<ChargePreset> presets_{
        { "asus60", L"充电上限 60%", 0, 60 },
        { "asus80", L"充电上限 80%", 0, 80 },
        { "asus100", L"不限制 (100%)", 0, 100 }
    };
public:
    std::string BackendId() const override { return "AsusBackend"; }
    std::wstring DisplayName() const override { return L"ASUS"; }
    bool RequiresElevation() const override { return true; }
    bool CanControl() const override { return true; }
    const std::vector<ChargePreset>& Presets() const override { return presets_; }
    bool Probe(const HardwareIdentity& id, bool allowWmi) const override {
        if (!id.ManufacturerContains(L"ASUS")) return false;
        return allowWmi ? WmiHelper::ClassExists(L"ROOT\\WMI", L"AsusAtkWmi_WMNB") : true;
    }
    ThresholdReading ReadThreshold() const override { return WmiHelper::AsusReadThreshold(); }
    ThresholdReading SetThreshold(int, int stop) const override { return WmiHelper::AsusSetThreshold(stop); }
};

class LenovoThinkPadBackend : public IChargeBackend {
    std::vector<ChargePreset> presets_{
        { "home", L"家用护电 (40%–70%)", 40, 70 },
        { "tp7580", L"均衡养护 (75%–80%)", 75, 80 },
        { "off", L"不限制 (0%–100%)", 0, 100 }
    };
public:
    std::string BackendId() const override { return "LenovoThinkPadBackend"; }
    std::wstring DisplayName() const override { return L"Lenovo ThinkPad"; }
    bool RequiresElevation() const override { return true; }
    bool CanControl() const override { return true; }
    const std::vector<ChargePreset>& Presets() const override { return presets_; }
    bool Probe(const HardwareIdentity& id, bool allowWmi) const override {
        if (!id.ManufacturerContains(L"LENOVO")) return false;
        std::wstring m = id.model;
        std::transform(m.begin(), m.end(), m.begin(), towupper);
        bool isTp = m.find(L"THINKPAD") != std::wstring::npos;
        if (!allowWmi) return isTp;
        return isTp && WmiHelper::ClassExists(L"ROOT\\WMI", L"Lenovo_SetBiosSetting");
    }
    ThresholdReading ReadThreshold() const override { return WmiHelper::ThinkPadReadThreshold(); }
    ThresholdReading SetThreshold(int start, int stop) const override { return WmiHelper::ThinkPadSetThreshold(start, stop); }
};

class LenovoConsumerBackend : public IChargeBackend {
    std::vector<ChargePreset> presets_{
        { "conservation", L"养护模式 (约 55%–60%)", 0, 60 },
        { "off", L"关闭养护 (0%–100%)", 0, 100 }
    };
    static bool SendIoctl(DWORD val, DWORD& outVal) {
        HANDLE h = CreateFileW(L"\\\\.\\EnergyDrv", GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(h, 0x831020F8, &val, 4, &outVal, 4, &ret, nullptr);
        CloseHandle(h);
        return ok != FALSE;
    }
public:
    std::string BackendId() const override { return "LenovoConsumerBackend"; }
    std::wstring DisplayName() const override { return L"Lenovo Consumer"; }
    bool RequiresElevation() const override { return true; }
    bool CanControl() const override { return true; }
    const std::vector<ChargePreset>& Presets() const override { return presets_; }
    bool Probe(const HardwareIdentity& id, bool) const override {
        if (!id.ManufacturerContains(L"LENOVO")) return false;
        HANDLE h = CreateFileW(L"\\\\.\\EnergyDrv", 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return true; }
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    ThresholdReading ReadThreshold() const override {
        ThresholdReading r;
        DWORD raw = 0;
        if (!SendIoctl(0xFF, raw)) { r.error = "EnergyDrv read failed"; return r; }
        r.ok = true; r.start = 0; r.stop = (raw & 0x20) ? 60 : 100;
        return r;
    }
    ThresholdReading SetThreshold(int, int stop) const override {
        ThresholdReading r;
        DWORD dummy = 0;
        bool want = (stop > 0 && stop < 100);
        ThresholdReading cur = ReadThreshold();
        bool isCons = cur.ok && cur.stop < 100;
        if (want && !isCons) SendIoctl(0x3, dummy);
        else if (!want && isCons) SendIoctl(0x5, dummy);
        else if (!want) SendIoctl(0x8, dummy);
        ThresholdReading after = ReadThreshold();
        if (after.ok && (after.stop < 100) != want) {
            after.ok = false;
            after.error = "Readback mismatch";
        }
        return after;
    }
};

// Dell charge settings are not implemented, so the machine is identified but stays read-only.
class DellBackend : public IChargeBackend {
    std::vector<ChargePreset> presets_;
public:
    std::string BackendId() const override { return "DellBackend"; }
    std::wstring DisplayName() const override { return L"Dell (Read-Only)"; }
    bool RequiresElevation() const override { return false; }
    bool CanControl() const override { return false; }
    const std::vector<ChargePreset>& Presets() const override { return presets_; }
    bool Probe(const HardwareIdentity& id, bool) const override { return id.ManufacturerContains(L"DELL"); }
    ThresholdReading ReadThreshold() const override {
        ThresholdReading r; r.error = "Dell charge control is not supported yet"; return r;
    }
    ThresholdReading SetThreshold(int, int) const override { return ReadThreshold(); }
};

class ReadOnlyFallbackBackend : public IChargeBackend {
    std::vector<ChargePreset> presets_;
public:
    std::string BackendId() const override { return "ReadOnlyFallbackBackend"; }
    std::wstring DisplayName() const override { return L"Read-Only"; }
    bool RequiresElevation() const override { return false; }
    bool CanControl() const override { return false; }
    const std::vector<ChargePreset>& Presets() const override { return presets_; }
    bool Probe(const HardwareIdentity&, bool) const override { return true; }
    ThresholdReading ReadThreshold() const override {
        ThresholdReading r; r.error = "No charge limit backend"; return r;
    }
    ThresholdReading SetThreshold(int, int) const override { return ReadThreshold(); }
};

static HardwareIdentity g_id;
static std::unique_ptr<IChargeBackend> g_active;

void BackendRegistry::Detect(bool allowWmi) {
    g_id = HardwareIdentity::Read();
    std::vector<std::unique_ptr<IChargeBackend>> candidates;
    candidates.push_back(std::make_unique<HonorHuaweiBackend>());
    candidates.push_back(std::make_unique<AsusBackend>());
    candidates.push_back(std::make_unique<LenovoThinkPadBackend>());
    candidates.push_back(std::make_unique<LenovoConsumerBackend>());
    candidates.push_back(std::make_unique<DellBackend>());

    g_active.reset();
    for (auto& c : candidates) {
        if (c->Probe(g_id, allowWmi)) {
            g_active = std::move(c);
            break;
        }
    }
    if (!g_active) g_active = std::make_unique<ReadOnlyFallbackBackend>();
}

static void EnsureDetected() {
    if (!g_active) BackendRegistry::Detect(false);
}

const HardwareIdentity& BackendRegistry::Identity() { EnsureDetected(); return g_id; }
const IChargeBackend& BackendRegistry::Active() { EnsureDetected(); return *g_active; }

const ChargePreset* BackendRegistry::FindPreset(const std::string& id) {
    EnsureDetected();
    for (const auto& p : g_active->Presets()) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

const ChargePreset* BackendRegistry::FindByPair(int start, int stop) {
    EnsureDetected();
    for (const auto& p : g_active->Presets()) {
        if (p.start == start && p.stop == stop) return &p;
        if (start == 0 && stop == 0 && p.start == 0 && p.stop == 100) return &p;
    }
    return nullptr;
}

const ChargePreset* BackendRegistry::FullChargePreset() {
    EnsureDetected();
    const ChargePreset* best = nullptr;
    for (const auto& p : g_active->Presets()) {
        if (p.stop >= 100) best = &p;
    }
    return best;
}

} // namespace lcg
