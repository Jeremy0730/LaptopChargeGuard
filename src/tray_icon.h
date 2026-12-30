#pragma once
#include <windows.h>

namespace lcg {

enum class TrayTone {
    Normal = 0,
    Charging = 1,
    Low = 2,
    Protected = 3
};

class TrayIconRenderer {
public:
    static HICON CreatePercentIcon(int percent, TrayTone tone);
};

} // namespace lcg
