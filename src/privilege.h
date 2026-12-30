#pragma once
#include "sensors.h"
#include <string>
#include <vector>

namespace lcg {

struct HelperResult {
    bool ok = false;
    int start = 0;
    int stop = 100;
    std::string error;
    bool needsAuth = false;
};

class PrivilegeHelper {
public:
    static bool IsAdministrator();
    static bool IsTaskRegistered();
    static bool InstallTask();
    static bool UninstallTask();
    static bool RequestInstallTask();
    static int RunHelper(const std::wstring& pipeName);

    static HelperResult ReadThresholds();
    static HelperResult SetThresholds(int start, int stop);
    static std::vector<TempReading> ReadPrivilegedTemps();
};

} // namespace lcg
