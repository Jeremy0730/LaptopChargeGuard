#pragma once
#include <windows.h>

namespace lcg {

struct FullscreenProbe {
    bool fullscreen = false;
    int notificationState = -1;   // QUERY_USER_NOTIFICATION_STATE, -1 if query failed
    bool shellFullscreen = false; // QUNS_BUSY / QUNS_RUNNING_D3D_FULL_SCREEN / QUNS_PRESENTATION_MODE
    bool foregroundCoversMonitor = false;
    wchar_t foregroundClass[128] = {};
};

// True when another app/game/video is running fullscreen (exclusive D3D, F11 browser,
// fullscreen player, borderless-windowed). popupHwnd/trayHwnd are our own windows and ignored.
FullscreenProbe ProbeFullscreen(HWND popupHwnd, HWND trayHwnd);
bool IsOtherAppFullscreen(HWND popupHwnd, HWND trayHwnd);

} // namespace lcg
