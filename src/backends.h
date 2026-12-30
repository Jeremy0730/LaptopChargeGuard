#pragma once
#include "wmi_helper.h"
#include <string>
#include <vector>

namespace lcg {

struct HardwareIdentity {
    std::wstring manufacturer;
    std::wstring model;
    std::wstring biosVersion;

    static HardwareIdentity Read();
    bool ManufacturerContains(const wchar_t* token) const;
};

struct ChargePreset {
    std::string id;
    std::wstring fallbackLabel;
    int start;
    int stop;
};

class IChargeBackend {
public:
    virtual ~IChargeBackend() {}
    virtual std::string BackendId() const = 0;
    virtual std::wstring DisplayName() const = 0;
    virtual bool RequiresElevation() const = 0;
    virtual bool CanControl() const = 0;
    virtual const std::vector<ChargePreset>& Presets() const = 0;
    virtual bool Probe(const HardwareIdentity& id, bool allowWmi) const = 0;
    virtual ThresholdReading ReadThreshold() const = 0;
    virtual ThresholdReading SetThreshold(int start, int stop) const = 0;
};

class BackendRegistry {
public:
    static void Detect(bool allowWmi = false);
    static const HardwareIdentity& Identity();
    static const IChargeBackend& Active();
    static const ChargePreset* FindPreset(const std::string& id);
    static const ChargePreset* FindByPair(int start, int stop);
    static const ChargePreset* FullChargePreset();
};

} // namespace lcg
