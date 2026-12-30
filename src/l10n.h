#pragma once
#include <string>

namespace lcg {

class L10n {
public:
    static void Apply(const std::string& setting);
    static bool IsChinese();
    static std::wstring T(const wchar_t* zh, const wchar_t* en);

    static std::wstring Bypass();
    static std::wstring Charging();
    static std::wstring OnBattery();
    static std::wstring ChargeOnceBadge();

    static std::wstring EstimateLeft(const std::wstring& span);
    static std::wstring EstimateTo(int stop, const std::wstring& span);
    static std::wstring EstimateFull(const std::wstring& span);
    static std::wstring BypassIdle();
    static std::wstring FullAc();

    static std::wstring Health();
    static std::wstring Cycles();
    static std::wstring CyclesValue(int count);
    static std::wstring Capacity();
    static std::wstring Temperatures();
    static std::wstring Battery();
    static std::wstring Ssd();
    static std::wstring Gpu();
    static std::wstring CpuUsage();
    static std::wstring Memory();
    static std::wstring ChargeProtection();
    static std::wstring ChargeOnce();
    static std::wstring CancelChargeOnce();
    static std::wstring AuthButton();
    static std::wstring LangToggle();

    static std::wstring CheckUpdates();
    static std::wstring CheckingUpdates();
    static std::wstring UpToDate();
    static std::wstring UpdateNotPublished();
    static std::wstring UpdateAvailableTitle();
    static std::wstring UpdateCheckFailed();
    static std::wstring UpdateDownloading();
    static std::wstring UpdateHashMismatch();

    static std::wstring LanguageMenu();
    static std::wstring FollowSystem();
    static std::wstring PinMenu();
    static std::wstring WakeGuard();
    static std::wstring AutoStart();
    static std::wstring AuthMenuReady();
    static std::wstring AuthMenuNeeded();
    static std::wstring BatteryIconNote();
    static std::wstring Refresh();
    static std::wstring Exit();

    static std::wstring SetFailed();
    static std::wstring ReadFailed();
    static std::wstring OnceFailed();
    static std::wstring BatteryIconExplain();
    static std::wstring PresetUnknown();
    static std::wstring CustomThreshold(int start, int stop);
    static std::wstring AuthLost();
    static std::wstring PresetLabel(const std::string& id, const std::wstring& fallback, const std::string& backendId = "");
};

} // namespace lcg
