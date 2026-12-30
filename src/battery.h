#pragma once
#include <string>

namespace lcg {

struct BatterySnapshot {
    bool hasPercent = false;
    int percent = -1;
    bool powerOnline = false;
    bool charging = false;
    bool discharging = false;

    bool hasChargeRate = false;
    int chargeRateMw = 0;
    bool hasDischargeRate = false;
    int dischargeRateMw = 0;
    bool hasVoltage = false;
    int voltageMv = 0;

    bool hasDesign = false;
    int designMwh = 0;
    bool hasFull = false;
    int fullMwh = 0;
    bool hasRemaining = false;
    int remainingMwh = 0;
    bool hasCycles = false;
    int cycles = 0;

    bool hasLifeRemaining = false;
    int lifeRemainingSec = -1;

    bool hasHealth() const { return hasDesign && hasFull && designMwh > 0; }
    double healthPercent() const {
        if (!hasHealth()) return 0.0;
        double p = fullMwh * 100.0 / designMwh;
        return p > 100.0 ? 100.0 : p;
    }

    bool hasPowerWatts() const { return hasChargeRate || hasDischargeRate; }
    double powerWatts() const {
        if (charging && hasChargeRate) return chargeRateMw / 1000.0;
        if (discharging && hasDischargeRate) return dischargeRateMw / 1000.0;
        if (hasChargeRate && chargeRateMw > 0) return chargeRateMw / 1000.0;
        if (hasDischargeRate && dischargeRateMw > 0) return dischargeRateMw / 1000.0;
        return 0.0;
    }

    double currentAmps() const {
        if (!hasVoltage || voltageMv <= 0) return 0.0;
        if (hasChargeRate && chargeRateMw > 0 && (charging || (powerOnline && !discharging)))
            return (double)chargeRateMw / (double)voltageMv;
        if (hasDischargeRate && dischargeRateMw > 0 && (discharging || !powerOnline))
            return -(double)dischargeRateMw / (double)voltageMv;
        return 0.0;
    }
};

class BatteryMonitor {
public:
    static BatterySnapshot ReadIdle();
    static BatterySnapshot ReadLive();
    static std::wstring DescribeEstimate(const BatterySnapshot& b, bool thresholdOk, int ecStop, bool chargeOnce);
};

} // namespace lcg
