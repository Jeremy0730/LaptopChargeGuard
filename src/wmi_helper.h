#pragma once
#include "sensors.h"
#include <string>
#include <vector>
#include <cstdint>

namespace lcg {

struct ThresholdReading {
    bool ok = false;
    int start = 0;
    int stop = 100;
    std::string error;
    std::string instanceName;
};

class WmiHelper {
public:
    static bool ClassExists(const wchar_t* wmiNamespace, const wchar_t* className);

    // HONOR / HUAWEI OemWMIMethod
    static bool HonorTryQuery(uint64_t command, std::vector<uint8_t>& outBytes, std::string& outError, std::string* outInstance = nullptr);
    static ThresholdReading HonorReadThresholds();
    static ThresholdReading HonorSetThresholds(int start, int stop);
    static std::vector<TempReading> ReadPrivilegedTemps();

    // ASUS AsusAtkWmi_WMNB
    static ThresholdReading AsusReadThreshold();
    static ThresholdReading AsusSetThreshold(int stop);

    // Lenovo ThinkPad BIOS WMI
    static ThresholdReading ThinkPadReadThreshold();
    static ThresholdReading ThinkPadSetThreshold(int start, int stop);
};

} // namespace lcg
