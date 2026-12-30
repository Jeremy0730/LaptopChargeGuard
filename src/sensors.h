#pragma once
#include <string>
#include <vector>

namespace lcg {

struct TempReading {
    std::string id;     // "cpu", "battery", "ssd", "gpu"
    double celsius = 0.0;
    std::string source;
};

struct UsageSnapshot {
    bool hasCpu = false;
    double cpuPercent = 0.0;
    bool hasMemory = false;
    double memoryPercent = 0.0;
    double usedGb = 0.0;
    double totalGb = 0.0;
};

class Sensors {
public:
    static bool IsPlausibleTemp(double c);
    static UsageSnapshot ReadUsage();
    static std::vector<TempReading> ReadLocalTemps(); // NVMe SSD + optional NVIDIA dGPU
    static std::vector<TempReading> MergeTemps(const std::vector<TempReading>& a, const std::vector<TempReading>& b);
    static std::string SerializeTemps(const std::vector<TempReading>& list);
    static std::vector<TempReading> DeserializeTemps(const std::string& text);
};

} // namespace lcg
