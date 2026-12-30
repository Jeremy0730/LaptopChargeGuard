#include "fullscreen.h"
#include <shellapi.h>

namespace lcg {

// QUERY_USER_NOTIFICATION_STATE values (shellapi.h); declared locally for older headers.
enum { kQunsBusy = 2, kQunsD3dFullscreen = 3, kQunsPresentation = 4 };
constexpr DWORD kDwmwaCloaked = 14;

using FnQueryState = HRESULT(WINAPI*)(int*);
using FnDwmGetAttr = HRESULT(WINAPI*)(HWND, DWORD, PVOID, DWORD);

static FnQueryState g_queryState = nullptr;
static FnDwmGetAttr g_dwmGetAttr = nullptr;
static bool g_resolved = false;

static void ResolveApis() {
    if (g_resolved) return;
    g_resolved = true;
    if (HMODULE h = LoadLibraryW(L"shell32.dll")) {
        g_queryState = reinterpret_cast<FnQueryState>(reinterpret_cast<void*>(GetProcAddress(h, "SHQueryUserNotificationState")));
    }
    if (HMODULE h = LoadLibraryW(L"dwmapi.dll")) {
        g_dwmGetAttr = reinterpret_cast<FnDwmGetAttr>(reinterpret_cast<void*>(GetProcAddress(h, "DwmGetWindowAttribute")));
    }
}

static bool IsShellClass(const wchar_t* cls) {
    return _wcsicmp(cls, L"Progman") == 0 ||
           _wcsicmp(cls, L"WorkerW") == 0 ||
           _wcsicmp(cls, L"Shell_TrayWnd") == 0 ||
           _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0;
}

FullscreenProbe ProbeFullscreen(HWND popupHwnd, HWND trayHwnd) {
    FullscreenProbe p;
    ResolveApis();

    if (g_queryState) {
        int state = 0;
        if (SUCCEEDED(g_queryState(&state))) {
            p.notificationState = state;
            p.shellFullscreen = (state == kQunsBusy || state == kQunsD3dFullscreen || state == kQunsPresentation);
        }
    }

    HWND fg = GetForegroundWindow();
    if (fg && fg != popupHwnd && fg != trayHwnd &&
        fg != GetDesktopWindow() && fg != GetShellWindow() &&
        IsWindowVisible(fg) && !IsIconic(fg)) {
        GetClassNameW(fg, p.foregroundClass, 128);
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        bool ownProcess = (pid == GetCurrentProcessId());
        bool cloaked = false;
        if (g_dwmGetAttr) {
            DWORD c = 0;
            if (SUCCEEDED(g_dwmGetAttr(fg, kDwmwaCloaked, &c, sizeof(c))) && c != 0) cloaked = true;
        }
        if (!ownProcess && !cloaked && !IsShellClass(p.foregroundClass)) {
            RECT rc = {};
            HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi = {};
            mi.cbSize = sizeof(mi);
            if (GetWindowRect(fg, &rc) && GetMonitorInfoW(mon, &mi)) {
                const RECT& m = mi.rcMonitor;
                bool covers = rc.left <= m.left && rc.top <= m.top && rc.right >= m.right && rc.bottom >= m.bottom &&
                              (rc.right - rc.left) >= (m.right - m.left) && (rc.bottom - rc.top) >= (m.bottom - m.top);
                if (covers) {
                    LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
                    bool hasCaption = (style & WS_CAPTION) == WS_CAPTION;
                    // Maximized normal windows cover rcWork, not rcMonitor. With an auto-hide taskbar a
                    // maximized window can cover rcMonitor, so require no caption unless the shell agrees.
                    bool styleOk = !hasCaption || p.shellFullscreen;
                    bool sameMonitor = true;
                    if (popupHwnd && !p.shellFullscreen) {
                        sameMonitor = (MonitorFromWindow(popupHwnd, MONITOR_DEFAULTTONEAREST) == mon);
                    }
                    p.foregroundCoversMonitor = styleOk && sameMonitor;
                }
            }
        }
    }

    p.fullscreen = p.shellFullscreen || p.foregroundCoversMonitor;
    return p;
}

bool IsOtherAppFullscreen(HWND popupHwnd, HWND trayHwnd) {
    return ProbeFullscreen(popupHwnd, trayHwnd).fullscreen;
}

} // namespace lcg
