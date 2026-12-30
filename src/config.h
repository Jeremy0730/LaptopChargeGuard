#pragma once
#include <string>

namespace lcg {

struct AppConfig {
    std::string activePreset;
    bool chargeOnceActive = false;
    std::string previousPreset;
    bool wakeGuardEnabled = true;
    int pollIntervalSec = 15;
    std::string language = "auto"; // "auto", "zh", "en"

    static AppConfig Load();
    bool Save() const;
};

} // namespace lcg
