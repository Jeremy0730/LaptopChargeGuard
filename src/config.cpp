#include "config.h"
#include "common.h"
#include <sstream>

namespace lcg {

AppConfig AppConfig::Load() {
    AppConfig cfg;
    std::string json;
    if (!ReadTextFileUtf8(GetAppDataDir() + L"\\config.json", json) || json.empty())
        return cfg;
    cfg.activePreset = JsonGetString(json, "activePreset", "");
    cfg.previousPreset = JsonGetString(json, "previousPreset", "");
    cfg.chargeOnceActive = JsonGetBool(json, "chargeOnceActive", false);
    cfg.wakeGuardEnabled = JsonGetBool(json, "wakeGuardEnabled", true);
    cfg.pollIntervalSec = JsonGetInt(json, "pollIntervalSec", 15);
    if (cfg.pollIntervalSec < 3) cfg.pollIntervalSec = 3;
    if (cfg.pollIntervalSec > 120) cfg.pollIntervalSec = 120;
    cfg.language = JsonGetString(json, "language", "auto");
    if (cfg.language != "zh" && cfg.language != "en") cfg.language = "auto";
    return cfg;
}

bool AppConfig::Save() const {
    std::ostringstream oss;
    oss << "{"
        << "\"activePreset\":\"" << JsonEscape(activePreset) << "\","
        << "\"chargeOnceActive\":" << (chargeOnceActive ? "true" : "false") << ","
        << "\"previousPreset\":\"" << JsonEscape(previousPreset) << "\","
        << "\"wakeGuardEnabled\":" << (wakeGuardEnabled ? "true" : "false") << ","
        << "\"pollIntervalSec\":" << pollIntervalSec << ","
        << "\"language\":\"" << JsonEscape(language.empty() ? "auto" : language) << "\""
        << "}";
    return WriteTextFileAtomicUtf8(GetAppDataDir() + L"\\config.json", oss.str());
}

} // namespace lcg
