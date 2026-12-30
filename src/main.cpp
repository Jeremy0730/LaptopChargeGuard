#include "common.h"
#include "config.h"
#include "l10n.h"
#include "battery.h"
#include "sensors.h"
#include "backends.h"
#include "privilege.h"
#include "updater.h"
#include "tray_icon.h"
#include "popup_window.h"
#include "fullscreen.h"

#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <objbase.h>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace lcg;

namespace {

constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT WM_ASYNC_DONE = WM_APP + 2;
constexpr UINT WM_TEMPS_DONE = WM_APP + 3;
constexpr UINT WM_UPDATE_DONE = WM_APP + 4;
constexpr UINT WM_INSTALL_DONE = WM_APP + 5;

// Each reading starts the elevated helper once and may wake a sleeping NVIDIA GPU, so keep it infrequent.
constexpr ULONGLONG TEMP_INTERVAL_MS = 10000;

// Pause between automatic attempts to restore the limit after a one-time full charge.
constexpr ULONGLONG RESTORE_RETRY_MS = 60000;

// Clicking the tray icon first takes the focus from the popup, which hides it.
constexpr ULONGLONG TRAY_CLICK_MS = 400;

constexpr UINT_PTR TIMER_POLL = 1;
constexpr UINT_PTR TIMER_WAKE = 2;
constexpr UINT_PTR TIMER_FULLSCREEN = 3;

enum MenuId : UINT {
    IDM_OPEN = 2001,
    IDM_PIN = 2002,
    IDM_PRESET_BASE = 2100,
    IDM_CHARGE_ONCE = 2201,
    IDM_WAKE_GUARD = 2202,
    IDM_AUTOSTART = 2203,
    IDM_LANG_AUTO = 2210,
    IDM_LANG_ZH = 2211,
    IDM_LANG_EN = 2212,
    IDM_AUTHORIZE = 2220,
    IDM_BATTERY_NOTE = 2225,
    IDM_CHECK_UPDATE = 2230,
    IDM_REFRESH = 2231,
    IDM_EXIT = 2299
};

bool IsAutoStartEnabled() {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hk) != ERROR_SUCCESS)
        return false;
    DWORD type = 0, sz = 0;
    bool exists = (RegQueryValueExW(hk, L"LaptopChargeGuard", nullptr, &type, nullptr, &sz) == ERROR_SUCCESS);
    RegCloseKey(hk);
    return exists;
}

void SetAutoStartEnabled(bool enable) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hk) != ERROR_SUCCESS)
        return;
    if (enable) {
        std::wstring val = L"\"" + GetExePath() + L"\"";
        RegSetValueExW(hk, L"LaptopChargeGuard", 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hk, L"LaptopChargeGuard");
    }
    RegCloseKey(hk);
}

// Runs fn on a new thread. Returns false if the thread could not be started.
template <typename Fn>
bool RunAsync(Fn fn) {
    auto task = std::make_unique<Fn>(std::move(fn));
    HANDLE thread = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD {
        std::unique_ptr<Fn> owned(static_cast<Fn*>(p));
        (*owned)();
        return 0;
    }, task.get(), 0, nullptr);
    if (!thread) return false;
    task.release();  // now owned by the thread
    CloseHandle(thread);
    return true;
}

struct AsyncThresholdResult {
    bool isSet = false;
    std::string targetPresetId;
    bool isChargeOnce = false;
    HelperResult hr;
};

struct AsyncTempsResult {
    std::vector<TempReading> temps;
    bool privileged = false;  // read by the elevated helper; arrives after the local readings
};

struct AsyncUpdateResult {
    UpdateCheckResult check;
};

struct AsyncInstallResult {
    bool ok = false;
    std::wstring error;
};

class AppController {
public:
    HINSTANCE hInst = nullptr;
    HWND msgHwnd = nullptr;
    UINT taskbarCreatedMsg = 0;
    NOTIFYICONDATAW nid{};
    HICON curIcon = nullptr;
    int lastIconPct = -999;
    TrayTone lastIconTone = TrayTone::Normal;

    AppConfig cfg;
    PopupWindow popup;
    PopupModel model;
    bool isPinned = false;
    bool hiddenByFullscreen = false;
    bool fullscreenTimerOn = false;
    bool userOverrideFullscreen = false;
    bool taskRegisteredCached = false;
    std::vector<TempReading> localTemps;
    std::vector<TempReading> privilegedTemps;
    ULONGLONG lastTempTick = 0;
    ULONGLONG lastRestoreTick = 0;
    bool tempFetchInFlight = false;
    bool thresholdOpInFlight = false;
    bool updateInFlight = false;

    bool Init(HINSTANCE hi) {
        hInst = hi;
        cfg = AppConfig::Load();
        Updater::RemoveOldDownloads();
        L10n::Apply(cfg.language);
        BackendRegistry::Detect(false);

        const auto& bk = BackendRegistry::Active();
        const auto& id = BackendRegistry::Identity();
        model.backendId = bk.BackendId();
        model.presets = bk.Presets();
        model.canControl = bk.CanControl();
        model.activePresetId = cfg.activePreset;
        model.chargeOnceActive = cfg.chargeOnceActive;
        if (const auto* p = BackendRegistry::FindPreset(cfg.activePreset)) {
            model.activeStart = p->start;
            model.activeStop = p->stop;
            model.thresholdKnown = true;
        }
        model.deviceLabel = id.manufacturer + L" " + id.model;
        if (model.deviceLabel.size() > 36) model.deviceLabel.resize(36);

        taskRegisteredCached = !bk.RequiresElevation() ||
                               PrivilegeHelper::IsAdministrator() ||
                               PrivilegeHelper::IsTaskRegistered();
        model.needsAuth = model.canControl && !taskRegisteredCached;

        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WndProc;
        wc.hInstance = hInst;
        wc.lpszClassName = L"LaptopChargeGuardTrayHost";
        RegisterClassExW(&wc);

        msgHwnd = CreateWindowExW(0, wc.lpszClassName, L"LaptopChargeGuard",
            WS_OVERLAPPEDWINDOW, 0, 0, 0, 0, nullptr, nullptr, hInst, this);
        if (!msgHwnd) return false;

        taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

        AddTrayIcon();
        PollIdle();
        SetTimer(msgHwnd, TIMER_POLL, (UINT)(cfg.pollIntervalSec * 1000), nullptr);
        return true;
    }

    ~AppController() {
        Shell_NotifyIconW(NIM_DELETE, &nid);
        if (curIcon) DestroyIcon(curIcon);
    }

    void AddTrayIcon() {
        memset(&nid, 0, sizeof(nid));
        nid.cbSize = sizeof(nid);
        nid.hWnd = msgHwnd;
        nid.uID = 1;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = WM_TRAYICON;
        lastIconPct = -999;
        UpdateTrayIcon(model.battery);
        Shell_NotifyIconW(NIM_ADD, &nid);
    }

    void UpdateTrayIcon(const BatterySnapshot& b) {
        TrayTone tone = TrayTone::Normal;
        if (b.charging) tone = TrayTone::Charging;
        else if (!b.powerOnline && b.hasPercent && b.percent <= 20) tone = TrayTone::Low;
        else if (b.powerOnline && model.canControl && model.activeStop < 100) tone = TrayTone::Protected;

        int pct = b.hasPercent ? b.percent : -1;
        if (pct != lastIconPct || tone != lastIconTone) {
            HICON next = TrayIconRenderer::CreatePercentIcon(pct, tone);
            if (next) {
                HICON old = curIcon;
                curIcon = next;
                nid.hIcon = curIcon;
                lastIconPct = pct;
                lastIconTone = tone;
                wchar_t tip[128];
                swprintf(tip, 128, L"LaptopChargeGuard · %d%%", pct >= 0 ? pct : 0);
                wcsncpy(nid.szTip, tip, 127);
                nid.szTip[127] = 0;
                Shell_NotifyIconW(NIM_MODIFY, &nid);
                if (old) DestroyIcon(old);
            }
        }
    }

    void PollIdle() {
        model.battery = BatteryMonitor::ReadIdle();
        UpdateTrayIcon(model.battery);
        CheckChargeOnceDone();
    }

    void PollLive(bool forceTemps) {
        model.battery = BatteryMonitor::ReadLive();
        model.usage = Sensors::ReadUsage();
        UpdateTrayIcon(model.battery);

        CheckChargeOnceDone();
        popup.UpdateModel(model);

        ULONGLONG now = GetTickCount64();
        if (!tempFetchInFlight && (forceTemps || now - lastTempTick >= TEMP_INTERVAL_MS)) {
            lastTempTick = now;
            const HWND target = msgHwnd;
            const bool privileged = taskRegisteredCached;
            tempFetchInFlight = RunAsync([target, privileged] {
                auto* local = new AsyncTempsResult();
                local->temps = Sensors::ReadLocalTemps();
                PostMessageW(target, WM_TEMPS_DONE, 0, (LPARAM)local);
                auto* priv = new AsyncTempsResult();
                priv->privileged = true;
                if (privileged) priv->temps = PrivilegeHelper::ReadPrivilegedTemps();
                PostMessageW(target, WM_TEMPS_DONE, 0, (LPARAM)priv);
            });
        }
    }

    // Restores the normal limit once a one-time full charge is complete. The flag is cleared only
    // when the limit has been applied, so a failed attempt is repeated.
    void CheckChargeOnceDone() {
        if (!cfg.chargeOnceActive || thresholdOpInFlight || !model.battery.hasPercent || model.battery.percent < 99) return;
        ULONGLONG now = GetTickCount64();
        if (lastRestoreTick != 0 && now - lastRestoreTick < RESTORE_RETRY_MS) return;
        lastRestoreTick = now;
        EndChargeOnce();
    }

    void EndChargeOnce() {
        const std::string back = cfg.previousPreset.empty() ? cfg.activePreset : cfg.previousPreset;
        if (BackendRegistry::FindPreset(back)) {
            StartSetPreset(back, false);
            return;
        }
        // Nothing to go back to.
        cfg.chargeOnceActive = false;
        model.chargeOnceActive = false;
        cfg.Save();
        popup.UpdateModel(model);
    }

    void StartReadThreshold() {
        if (!model.canControl || !taskRegisteredCached || thresholdOpInFlight) return;
        const HWND target = msgHwnd;
        thresholdOpInFlight = RunAsync([target] {
            auto* res = new AsyncThresholdResult();
            res->hr = PrivilegeHelper::ReadThresholds();
            PostMessageW(target, WM_ASYNC_DONE, 0, (LPARAM)res);
        });
    }

    void StartSetPreset(const std::string& presetId, bool isChargeOnce) {
        const ChargePreset* p = BackendRegistry::FindPreset(presetId);
        if (!model.canControl || thresholdOpInFlight || !p) {
            popup.SyncComboSelection();
            return;
        }
        if (!taskRegisteredCached) {
            model.needsAuth = true;
            popup.UpdateModel(model);
            popup.SyncComboSelection();
            return;
        }

        thresholdOpInFlight = true;
        model.busy = true;
        model.statusNotice = L10n::T(L"正在应用...", L"Applying...");
        popup.UpdateModel(model);

        const HWND target = msgHwnd;
        const int start = p->start, stop = p->stop;
        const bool started = RunAsync([target, presetId, start, stop, isChargeOnce] {
            auto* res = new AsyncThresholdResult();
            res->isSet = true;
            res->targetPresetId = presetId;
            res->isChargeOnce = isChargeOnce;
            res->hr = PrivilegeHelper::SetThresholds(start, stop);
            PostMessageW(target, WM_ASYNC_DONE, 0, (LPARAM)res);
        });
        if (!started) {
            thresholdOpInFlight = false;
            model.busy = false;
            model.statusNotice.clear();
            popup.UpdateModel(model);
        }
    }

    void ToggleChargeOnce() {
        if (cfg.chargeOnceActive) {
            EndChargeOnce();
            return;
        }
        const ChargePreset* full = BackendRegistry::FullChargePreset();
        if (!full) return;
        cfg.previousPreset = model.activePresetId.empty() ? cfg.activePreset : model.activePresetId;
        StartSetPreset(full->id, true);
    }

    void StartAuthorize() {
        if (PrivilegeHelper::RequestInstallTask()) {
            taskRegisteredCached = true;
            model.needsAuth = false;
            model.statusNotice.clear();
            popup.UpdateModel(model);
            StartReadThreshold();
            if (popup.IsVisible()) PollLive(true);
        }
    }

    void StartCheckUpdate() {
        if (updateInFlight) return;
        updateInFlight = true;
        model.statusNotice = L10n::CheckingUpdates();
        if (popup.IsVisible()) popup.UpdateModel(model);
        const HWND target = msgHwnd;
        const bool started = RunAsync([target] {
            auto* res = new AsyncUpdateResult();
            res->check = Updater::CheckLatest();
            PostMessageW(target, WM_UPDATE_DONE, 0, (LPARAM)res);
        });
        if (!started) UpdateOperationEnded();
    }

    void UpdateOperationEnded() {
        updateInFlight = false;
        model.statusNotice.clear();
        if (popup.IsVisible()) popup.UpdateModel(model);
    }

    void StartInstallUpdate(const UpdateCheckResult& check) {
        if (updateInFlight) return;
        updateInFlight = true;
        model.statusNotice = L10n::UpdateDownloading();
        if (popup.IsVisible()) popup.UpdateModel(model);

        const HWND target = msgHwnd;
        const bool keepTask = model.canControl && taskRegisteredCached;
        const bool started = RunAsync([target, check, keepTask] {
            auto* res = new AsyncInstallResult();
            // ShellExecute, which starts the installer, may need COM.
            const bool uninit = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
            res->ok = Updater::DownloadAndRunSetup(check, keepTask, res->error);
            if (uninit) CoUninitialize();
            PostMessageW(target, WM_INSTALL_DONE, 0, (LPARAM)res);
        });
        if (!started) UpdateOperationEnded();
    }

    void SetLanguageAndRefresh(const std::string& lang) {
        cfg.language = lang;
        cfg.Save();
        L10n::Apply(lang);
        if (popup.Handle()) {
            popup.SyncComboItems();
            popup.UpdateModel(model);
        }
    }

    void SyncFullscreenTimer() {
        bool want = isPinned;
        if (want && !fullscreenTimerOn) {
            SetTimer(msgHwnd, TIMER_FULLSCREEN, 1000, nullptr);
            fullscreenTimerOn = true;
        } else if (!want && fullscreenTimerOn) {
            KillTimer(msgHwnd, TIMER_FULLSCREEN);
            fullscreenTimerOn = false;
        }
        if (!isPinned) { hiddenByFullscreen = false; userOverrideFullscreen = false; }
    }

    void SetPinned(bool pinned) {
        isPinned = pinned;
        model.isPinned = pinned;
        popup.ApplyPinnedTopmost(pinned);
        if (!pinned) hiddenByFullscreen = false;
        SyncFullscreenTimer();
        if (pinned) CheckFullscreen();
    }

    void CheckFullscreen() {
        if (!isPinned) return;
        bool fs = IsOtherAppFullscreen(popup.Handle(), msgHwnd);
        if (!fs) {
            userOverrideFullscreen = false;
            if (hiddenByFullscreen) {
                hiddenByFullscreen = false;
                popup.RestoreNoActivate();
                PollLive(true);
            }
            return;
        }
        if (!hiddenByFullscreen && !userOverrideFullscreen && popup.IsVisible()) {
            popup.Hide();
            hiddenByFullscreen = true;
        }
    }

    void TogglePopup() {
        if (hiddenByFullscreen) {
            hiddenByFullscreen = false;
            userOverrideFullscreen = true;
        }
        if (popup.IsVisible()) {
            popup.Hide();
            return;
        }
        PopupCallbacks cb;
        cb.ctx = this;
        cb.onSelectPreset = [](void* c, const std::string& id) {
            static_cast<AppController*>(c)->StartSetPreset(id, false);
        };
        cb.onChargeOnce = [](void* c) { static_cast<AppController*>(c)->ToggleChargeOnce(); };
        cb.onAuthorize = [](void* c) { static_cast<AppController*>(c)->StartAuthorize(); };
        cb.onTogglePin = [](void* c) {
            auto* s = static_cast<AppController*>(c);
            s->SetPinned(!s->isPinned);
        };
        cb.onToggleLang = [](void* c) {
            auto* s = static_cast<AppController*>(c);
            s->SetLanguageAndRefresh(L10n::IsChinese() ? "en" : "zh");
        };
        cb.onCheckUpdate = [](void* c) { static_cast<AppController*>(c)->StartCheckUpdate(); };
        cb.onVisibilityChanged = [](void* c, bool vis) {
            auto* s = static_cast<AppController*>(c);
            SetTimer(s->msgHwnd, TIMER_POLL, vis ? 2000 : (UINT)(s->cfg.pollIntervalSec * 1000), nullptr);
        };

        popup.EnsureCreated(hInst, msgHwnd, cb);
        popup.UpdateModel(model);
        popup.ShowNearTray();
        PollLive(true);
        StartReadThreshold();
    }

    void ShowTrayMenu() {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, IDM_OPEN, L10n::T(L"打开面板", L"Open Panel").c_str());
        AppendMenuW(menu, MF_STRING | (isPinned ? MF_CHECKED : 0), IDM_PIN, L10n::PinMenu().c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

        if (model.canControl) {
            for (size_t i = 0; i < model.presets.size() && i < 16; ++i) {
                const auto& p = model.presets[i];
                std::wstring lbl = L10n::PresetLabel(p.id, p.fallbackLabel, model.backendId);
                UINT fl = MF_STRING | (p.id == model.activePresetId ? MF_CHECKED : 0);
                AppendMenuW(menu, fl, IDM_PRESET_BASE + (UINT)i, lbl.c_str());
            }
            AppendMenuW(menu, MF_STRING | (cfg.chargeOnceActive ? MF_CHECKED : 0), IDM_CHARGE_ONCE,
                (cfg.chargeOnceActive ? L10n::CancelChargeOnce() : L10n::ChargeOnce()).c_str());
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }

        AppendMenuW(menu, MF_STRING | (cfg.wakeGuardEnabled ? MF_CHECKED : 0), IDM_WAKE_GUARD, L10n::WakeGuard().c_str());
        AppendMenuW(menu, MF_STRING | (IsAutoStartEnabled() ? MF_CHECKED : 0), IDM_AUTOSTART, L10n::AutoStart().c_str());

        HMENU langSub = CreatePopupMenu();
        AppendMenuW(langSub, MF_STRING | (cfg.language == "auto" ? MF_CHECKED : 0), IDM_LANG_AUTO, L10n::FollowSystem().c_str());
        AppendMenuW(langSub, MF_STRING | (cfg.language == "zh" ? MF_CHECKED : 0), IDM_LANG_ZH, L"中文");
        AppendMenuW(langSub, MF_STRING | (cfg.language == "en" ? MF_CHECKED : 0), IDM_LANG_EN, L"English");
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)langSub, L10n::LanguageMenu().c_str());

        if (model.canControl) {
            AppendMenuW(menu, MF_STRING, IDM_AUTHORIZE,
                (taskRegisteredCached ? L10n::AuthMenuReady() : L10n::AuthMenuNeeded()).c_str());
        }
        AppendMenuW(menu, MF_STRING, IDM_BATTERY_NOTE, L10n::BatteryIconNote().c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, IDM_CHECK_UPDATE, L10n::CheckUpdates().c_str());
        AppendMenuW(menu, MF_STRING, IDM_REFRESH, L10n::Refresh().c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, IDM_EXIT, L10n::Exit().c_str());

        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(msgHwnd);
        TrackPopupMenu(menu, TPM_RIGHTALIGN | TPM_BOTTOMALIGN | TPM_LEFTBUTTON, pt.x, pt.y, 0, msgHwnd, nullptr);
        PostMessageW(msgHwnd, WM_NULL, 0, 0);
        DestroyMenu(menu);
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        AppController* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<AppController*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
            self->msgHwnd = hwnd;
        } else {
            self = reinterpret_cast<AppController*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

        if (self->taskbarCreatedMsg && msg == self->taskbarCreatedMsg) {
            self->AddTrayIcon();
            return 0;
        }

        switch (msg) {
            case WM_TRAYICON:
                if (lp == WM_LBUTTONUP) {
                    // If this click has just hidden the popup, do not open it again.
                    if (!self->popup.LostFocusWithin(TRAY_CLICK_MS)) self->TogglePopup();
                }
                else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) self->ShowTrayMenu();
                return 0;

            case WM_TIMER:
                if (wp == TIMER_POLL) {
                    if (self->popup.IsVisible()) self->PollLive(false);
                    else self->PollIdle();
                } else if (wp == TIMER_FULLSCREEN) {
                    self->CheckFullscreen();
                } else if (wp == TIMER_WAKE) {
                    KillTimer(hwnd, TIMER_WAKE);
                    if (self->cfg.wakeGuardEnabled && self->model.canControl && self->taskRegisteredCached) {
                        const ChargePreset* full = self->cfg.chargeOnceActive ? BackendRegistry::FullChargePreset() : nullptr;
                        if (full) self->StartSetPreset(full->id, true);
                        else if (!self->cfg.activePreset.empty()) self->StartSetPreset(self->cfg.activePreset, false);
                    }
                }
                return 0;

            case WM_POWERBROADCAST:
                if ((wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) && self->cfg.wakeGuardEnabled) {
                    SetTimer(hwnd, TIMER_WAKE, 3500, nullptr);
                }
                return TRUE;

            case WM_ASYNC_DONE: {
                auto* r = reinterpret_cast<AsyncThresholdResult*>(lp);
                self->thresholdOpInFlight = false;
                self->model.busy = false;
                if (r->hr.needsAuth) {
                    self->taskRegisteredCached = false;
                    self->model.needsAuth = true;
                    self->model.statusNotice = L10n::AuthLost();
                } else if (r->hr.ok) {
                    self->model.activeStart = r->hr.start;
                    self->model.activeStop = r->hr.stop;
                    self->model.thresholdKnown = true;
                    const ChargePreset* matched = BackendRegistry::FindByPair(r->hr.start, r->hr.stop);
                    self->model.activePresetId = matched ? matched->id : r->targetPresetId;
                    if (r->isSet) {
                        if (r->isChargeOnce) {
                            self->cfg.chargeOnceActive = true;
                            self->model.chargeOnceActive = true;
                        } else {
                            self->cfg.chargeOnceActive = false;
                            self->model.chargeOnceActive = false;
                            self->cfg.activePreset = self->model.activePresetId;
                        }
                        self->cfg.Save();
                    }
                    self->model.statusNotice.clear();
                } else {
                    const std::wstring what = !r->isSet ? L10n::ReadFailed()
                                            : r->isChargeOnce ? L10n::OnceFailed() : L10n::SetFailed();
                    self->model.statusNotice = what + Utf8ToWide(r->hr.error);
                }
                self->UpdateTrayIcon(self->model.battery);
                if (self->popup.IsVisible()) self->popup.UpdateModel(self->model);
                delete r;
                return 0;
            }

            case WM_TEMPS_DONE: {
                auto* r = reinterpret_cast<AsyncTempsResult*>(lp);
                if (r->privileged) {
                    self->tempFetchInFlight = false;
                    self->privilegedTemps = std::move(r->temps);
                } else {
                    self->localTemps = std::move(r->temps);
                }
                self->model.temps = Sensors::MergeTemps(self->privilegedTemps, self->localTemps);
                if (self->popup.IsVisible()) self->popup.UpdateModel(self->model);
                delete r;
                return 0;
            }

            case WM_UPDATE_DONE: {
                auto* r = reinterpret_cast<AsyncUpdateResult*>(lp);
                self->model.statusNotice.clear();
                if (self->popup.IsVisible()) self->popup.UpdateModel(self->model);

                const auto& ck = r->check;
                bool install = false;
                if (ck.status == UpdateStatus::Available) {
                    const bool canInstall = Updater::CanInstallUpdate();
                    std::wstring prompt = L10n::T(L"发现新版本 ", L"New version available: ") +
                        Utf8ToWide(ck.latestVersion) +
                        L10n::T(L"（当前 v", L" (current v") + APP_VERSION +
                        (canInstall
                            ? L10n::T(L"），是否立即下载并安装？", L"). Download and install now?")
                            : L10n::T(L"），是否打开下载页面？", L"). Open the download page?"));
                    if (MessageBoxW(self->popup.IsVisible() ? self->popup.Handle() : nullptr,
                            prompt.c_str(), L10n::UpdateAvailableTitle().c_str(),
                            MB_YESNO | MB_ICONINFORMATION) == IDYES) {
                        if (canInstall) install = true;
                        else Updater::OpenReleasePage();
                    }
                } else {
                    MessageBoxW(self->popup.IsVisible() ? self->popup.Handle() : nullptr,
                        ck.message.c_str(), APP_NAME,
                        MB_OK | (ck.status == UpdateStatus::Error ? MB_ICONWARNING : MB_ICONINFORMATION));
                }
                // Cleared only now, so that no second check starts while a message box is open.
                self->updateInFlight = false;
                if (install) self->StartInstallUpdate(ck);
                delete r;
                return 0;
            }

            case WM_INSTALL_DONE: {
                auto* r = reinterpret_cast<AsyncInstallResult*>(lp);
                self->UpdateOperationEnded();
                if (!r->ok) MessageBoxW(nullptr, r->error.c_str(), APP_NAME, MB_OK | MB_ICONWARNING);
                delete r;
                return 0;
            }

            case WM_COMMAND: {
                UINT id = LOWORD(wp);
                if (id == IDM_OPEN) self->TogglePopup();
                else if (id == IDM_PIN) {
                    self->SetPinned(!self->isPinned);
                } else if (id >= IDM_PRESET_BASE && id < IDM_PRESET_BASE + 16) {
                    size_t idx = id - IDM_PRESET_BASE;
                    if (idx < self->model.presets.size()) self->StartSetPreset(self->model.presets[idx].id, false);
                } else if (id == IDM_CHARGE_ONCE) self->ToggleChargeOnce();
                else if (id == IDM_WAKE_GUARD) {
                    self->cfg.wakeGuardEnabled = !self->cfg.wakeGuardEnabled;
                    self->cfg.Save();
                } else if (id == IDM_AUTOSTART) {
                    SetAutoStartEnabled(!IsAutoStartEnabled());
                } else if (id == IDM_LANG_AUTO) self->SetLanguageAndRefresh("auto");
                else if (id == IDM_LANG_ZH) self->SetLanguageAndRefresh("zh");
                else if (id == IDM_LANG_EN) self->SetLanguageAndRefresh("en");
                else if (id == IDM_AUTHORIZE) self->StartAuthorize();
                else if (id == IDM_BATTERY_NOTE) {
                    MessageBoxW(nullptr, L10n::BatteryIconExplain().c_str(), APP_NAME, MB_OK | MB_ICONINFORMATION);
                } else if (id == IDM_CHECK_UPDATE) self->StartCheckUpdate();
                else if (id == IDM_REFRESH) {
                    if (self->popup.IsVisible()) self->PollLive(true);
                    else self->PollIdle();
                    self->StartReadThreshold();
                } else if (id == IDM_EXIT) PostQuitMessage(0);
                return 0;
            }

            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};

void AttachConsoleForCli() {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!hOut || hOut == INVALID_HANDLE_VALUE || GetFileType(hOut) == FILE_TYPE_UNKNOWN) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            freopen("CONOUT$", "w", stdout);
            freopen("CONOUT$", "w", stderr);
        }
    }
}
void CliPrint(const std::string& s) {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut && hOut != INVALID_HANDLE_VALUE && GetFileType(hOut) != FILE_TYPE_UNKNOWN) {
        DWORD w = 0;
        WriteFile(hOut, s.data(), (DWORD)s.size(), &w, nullptr);
    } else {
        fputs(s.c_str(), stdout);
        fflush(stdout);
    }
}

int RunDiag() {
    AttachConsoleForCli();
    BackendRegistry::Detect(true);
    const auto& hw = BackendRegistry::Identity();
    const auto& bk = BackendRegistry::Active();
    BatterySnapshot b = BatteryMonitor::ReadLive();
    UsageSnapshot u = Sensors::ReadUsage();
    bool taskReg = PrivilegeHelper::IsTaskRegistered();
    HelperResult hr = taskReg ? PrivilegeHelper::ReadThresholds() : HelperResult{};
    auto localTemps = Sensors::ReadLocalTemps();
    auto privTemps = taskReg ? PrivilegeHelper::ReadPrivilegedTemps() : std::vector<TempReading>{};
    auto merged = Sensors::MergeTemps(privTemps, localTemps);

    char buf[1024];
    std::string out;
    snprintf(buf, sizeof(buf), "LaptopChargeGuard v%s (Native C++17 / Win32)\n", APP_VERSION_A); out += buf;
    snprintf(buf, sizeof(buf), "Hardware: %s | %s | BIOS %s\n",
        WideToUtf8(hw.manufacturer).c_str(), WideToUtf8(hw.model).c_str(), WideToUtf8(hw.biosVersion).c_str()); out += buf;
    snprintf(buf, sizeof(buf), "Backend: %s (%s, canControl=%s, requiresElevation=%s)\n",
        bk.BackendId().c_str(), WideToUtf8(bk.DisplayName()).c_str(),
        bk.CanControl() ? "true" : "false", bk.RequiresElevation() ? "true" : "false"); out += buf;
    snprintf(buf, sizeof(buf), "HelperTask: %s (isAdmin=%s)\n", taskReg ? "Registered" : "NotRegistered",
        PrivilegeHelper::IsAdministrator() ? "true" : "false"); out += buf;
    if (hr.ok) {
        const ChargePreset* p = BackendRegistry::FindByPair(hr.start, hr.stop);
        snprintf(buf, sizeof(buf), "Thresholds: start=%d%% stop=%d%% preset=%s\n", hr.start, hr.stop, p ? p->id.c_str() : "custom");
    } else {
        snprintf(buf, sizeof(buf), "Thresholds: unavailable (%s)\n", hr.error.c_str());
    }
    out += buf;
    snprintf(buf, sizeof(buf), "Battery: %d%% ac=%d chg=%d %.1fW %.2fV %.2fA rem=%.1fWh full=%.1fWh design=%.1fWh health=%.1f%% cycles=%d\n",
        b.percent, b.powerOnline ? 1 : 0, b.charging ? 1 : 0, b.powerWatts(),
        b.hasVoltage ? b.voltageMv / 1000.0 : 0.0, b.currentAmps(),
        b.remainingMwh / 1000.0, b.fullMwh / 1000.0, b.designMwh / 1000.0, b.healthPercent(), b.cycles); out += buf;
    snprintf(buf, sizeof(buf), "Usage: CPU=%.1f%% RAM=%.1f%% (%.1f/%.1f GB)\n", u.cpuPercent, u.memoryPercent, u.usedGb, u.totalGb); out += buf;
    snprintf(buf, sizeof(buf), "Temps (%zu):", merged.size()); out += buf;
    for (const auto& t : merged) { snprintf(buf, sizeof(buf), " %s=%.1fC(%s)", t.id.c_str(), t.celsius, t.source.c_str()); out += buf; }
    out += "\n";
    CliPrint(out);
    return 0;
}

int RunSelfTest(const std::wstring& outDirArg) {
    AttachConsoleForCli();
    BackendRegistry::Detect(false);
    PopupModel m;
    m.battery = BatteryMonitor::ReadLive();
    if (!m.battery.hasPercent) {
        m.battery.hasPercent = true; m.battery.percent = 68; m.battery.powerOnline = true;
        m.battery.hasVoltage = true; m.battery.voltageMv = 15840;
        m.battery.hasRemaining = true; m.battery.remainingMwh = 40800;
        m.battery.hasFull = true; m.battery.fullMwh = 58200;
        m.battery.hasDesign = true; m.battery.designMwh = 60000;
        m.battery.hasCycles = true; m.battery.cycles = 38;
    }
    m.usage = Sensors::ReadUsage();
    auto localT = Sensors::ReadLocalTemps();
    bool taskReg = PrivilegeHelper::IsTaskRegistered();
    auto privT = taskReg ? PrivilegeHelper::ReadPrivilegedTemps() : std::vector<TempReading>{};
    m.temps = Sensors::MergeTemps(privT, localT);
    if (m.temps.empty()) {
        m.temps = { {"cpu", 47.0, "sample"}, {"battery", 31.0, "sample"}, {"ssd", 38.0, "sample"} };
    }
    m.backendId = BackendRegistry::Active().BackendId();
    m.presets = BackendRegistry::Active().Presets();
    m.canControl = BackendRegistry::Active().CanControl();
    m.activePresetId = "home";
    m.activeStart = 40; m.activeStop = 70;
    m.thresholdKnown = true;
    m.deviceLabel = BackendRegistry::Identity().manufacturer + L" " + BackendRegistry::Identity().model;

    std::wstring outDir = outDirArg.empty() ? GetAppDataDir() : outDirArg;
    CreateDirectoryW(outDir.c_str(), nullptr);

    L10n::Apply("zh");
    std::wstring zhPng = outDir + L"\\preview-zh-144dpi.png";
    bool okZh = PopupWindow::RenderPreviewPng(m, 144, zhPng);

    L10n::Apply("en");
    std::wstring enPng = outDir + L"\\preview-en-144dpi.png";
    bool okEn = PopupWindow::RenderPreviewPng(m, 144, enPng);

    bool semOk = (Updater::CompareSemver("1.0.1", "1.0.2") < 0) &&
                 (Updater::CompareSemver("v1.0.1", "1.0.1") == 0) &&
                 (Updater::CompareSemver("1.1.0", "1.0.9") > 0);

    FullscreenProbe fp = ProbeFullscreen(nullptr, nullptr);

    char buf[1024];
    snprintf(buf, sizeof(buf), "SelfTest: zh_png=%s (%s) en_png=%s (%s) semver=%s fullscreen=%d quns=%d shell=%d fgCover=%d fgClass=%s\n",
        okZh ? "OK" : "FAIL", WideToUtf8(zhPng).c_str(),
        okEn ? "OK" : "FAIL", WideToUtf8(enPng).c_str(),
        semOk ? "OK" : "FAIL",
        fp.fullscreen ? 1 : 0, fp.notificationState, fp.shellFullscreen ? 1 : 0, fp.foregroundCoversMonitor ? 1 : 0,
        WideToUtf8(fp.foregroundClass).c_str());
    CliPrint(buf);
    return (okZh && okEn && semOk) ? 0 : 1;
}

int RunCheckUpdateCli() {
    AttachConsoleForCli();
    L10n::Apply("zh");
    auto r = Updater::CheckLatest();
    char buf[512];
    snprintf(buf, sizeof(buf), "UpdateCheck: status=%d http=%d latest=%s msg=%s\n",
        (int)r.status, r.httpStatus, r.latestVersion.c_str(), WideToUtf8(r.message).c_str());
    CliPrint(buf);
    return (r.status == UpdateStatus::UpToDate || r.status == UpdateStatus::Available || r.status == UpdateStatus::NotPublished) ? 0 : 1;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2) {
        std::wstring arg1 = argv[1];
        if (arg1 == L"--install-task") { bool ok = PrivilegeHelper::InstallTask(); LocalFree(argv); return ok ? 0 : 1; }
        if (arg1 == L"--uninstall-task") { bool ok = PrivilegeHelper::UninstallTask(); LocalFree(argv); return ok ? 0 : 1; }
        if (arg1 == L"--helper-run") { int code = PrivilegeHelper::RunHelper(argc >= 3 ? argv[2] : L""); LocalFree(argv); return code; }
        if (arg1 == L"--diag") { int code = RunDiag(); LocalFree(argv); return code; }
        if (arg1 == L"--selftest") { std::wstring d = (argc >= 3) ? argv[2] : L""; int code = RunSelfTest(d); LocalFree(argv); return code; }
        if (arg1 == L"--check-update") { int code = RunCheckUpdateCli(); LocalFree(argv); return code; }
        if (arg1 == L"--read") {
            AttachConsoleForCli();
            BackendRegistry::Detect(true);
            auto hr = PrivilegeHelper::ReadThresholds();
            printf("ok=%d start=%d stop=%d err=%s\n", hr.ok ? 1 : 0, hr.start, hr.stop, hr.error.c_str());
            LocalFree(argv);
            return hr.ok ? 0 : 1;
        }
        if (arg1 == L"--set" && argc >= 4) {
            AttachConsoleForCli();
            BackendRegistry::Detect(true);
            int st = _wtoi(argv[2]), sp = _wtoi(argv[3]);
            auto hr = PrivilegeHelper::SetThresholds(st, sp);
            printf("ok=%d start=%d stop=%d err=%s\n", hr.ok ? 1 : 0, hr.start, hr.stop, hr.error.c_str());
            LocalFree(argv);
            return hr.ok ? 0 : 1;
        }
    }
    if (argv) LocalFree(argv);

    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"Local\\LaptopChargeGuard_SingleInstance_v2");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (hMutex) CloseHandle(hMutex);
        return 0;
    }

    AppController app;
    if (!app.Init(hInst)) {
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (hMutex) CloseHandle(hMutex);
    return 0;
}
