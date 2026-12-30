#include "l10n.h"
#include <windows.h>
#include "version.h"
#include <cstdio>

namespace lcg {

static std::string g_setting = "auto";

void L10n::Apply(const std::string& setting) {
    if (setting == "zh" || setting == "en") g_setting = setting;
    else g_setting = "auto";
}

bool L10n::IsChinese() {
    if (g_setting == "zh") return true;
    if (g_setting == "en") return false;
    LANGID lang = GetUserDefaultUILanguage();
    return (PRIMARYLANGID(lang) == LANG_CHINESE);
}

std::wstring L10n::T(const wchar_t* zh, const wchar_t* en) {
    return IsChinese() ? std::wstring(zh) : std::wstring(en);
}

std::wstring L10n::Bypass() { return T(L"旁路供电", L"Bypass"); }
std::wstring L10n::Charging() { return T(L"充电中", L"Charging"); }
std::wstring L10n::OnBattery() { return T(L"电池供电", L"On Battery"); }
std::wstring L10n::ChargeOnceBadge() { return T(L"临时充满", L"Charge Once"); }

std::wstring L10n::EstimateLeft(const std::wstring& span) {
    return IsChinese() ? (L"预计可用 " + span) : (L"Est. " + span + L" left");
}

std::wstring L10n::EstimateTo(int stop, const std::wstring& span) {
    wchar_t buf[96];
    if (IsChinese()) swprintf(buf, 96, L"预计充至 %d%% 需 %ls", stop, span.c_str());
    else swprintf(buf, 96, L"Est. %ls to %d%%", span.c_str(), stop);
    return buf;
}

std::wstring L10n::EstimateFull(const std::wstring& span) {
    return IsChinese() ? (L"预计充满需 " + span) : (L"Est. " + span + L" to full");
}

std::wstring L10n::BypassIdle() { return T(L"旁路供电 · 不消耗电池", L"Bypass power · Battery idle"); }
std::wstring L10n::FullAc() { return T(L"已满电 · 适配器供电", L"Full · AC power"); }

std::wstring L10n::Health() { return T(L"健康度", L"Health"); }
std::wstring L10n::Cycles() { return T(L"循环次数", L"Cycles"); }
std::wstring L10n::CyclesValue(int count) {
    wchar_t buf[32];
    if (IsChinese()) swprintf(buf, 32, L"%d 次", count);
    else swprintf(buf, 32, L"%d", count);
    return buf;
}
std::wstring L10n::Capacity() { return T(L"当前 / 设计 Wh", L"Full / Design Wh"); }
std::wstring L10n::Temperatures() { return T(L"实时温度", L"Temperatures"); }
std::wstring L10n::Battery() { return T(L"电池", L"Battery"); }
std::wstring L10n::Ssd() { return T(L"硬盘", L"SSD"); }
std::wstring L10n::Gpu() { return T(L"显卡", L"GPU"); }
std::wstring L10n::CpuUsage() { return T(L"CPU 占用", L"CPU Usage"); }
std::wstring L10n::Memory() { return T(L"内存占用", L"Memory"); }
std::wstring L10n::ChargeProtection() { return T(L"充电保护模式", L"Charge Protection"); }
std::wstring L10n::ChargeOnce() { return T(L"临时充满一次", L"Charge to 100% Once"); }
std::wstring L10n::CancelChargeOnce() { return T(L"取消临时充满", L"Cancel Charge Once"); }
std::wstring L10n::AuthButton() { return T(L"授权硬件控制（仅弹一次 UAC）", L"Authorize hardware control (one UAC prompt)"); }
std::wstring L10n::LangToggle() { return IsChinese() ? L"EN" : L"中"; }

std::wstring L10n::CheckUpdates() { return T(L"检查更新", L"Check for Updates"); }
std::wstring L10n::CheckingUpdates() { return T(L"正在检查更新...", L"Checking for updates..."); }
std::wstring L10n::UpToDate() { return T(L"当前已是最新版本 (v" LCG_VERSION_STR L")。", L"You are already on the latest version (v" LCG_VERSION_STR L")."); }
std::wstring L10n::UpdateNotPublished() { return T(L"尚未发布 GitHub Release，稍后再试。", L"No GitHub release is published yet."); }
std::wstring L10n::UpdateAvailableTitle() { return T(L"发现新版本", L"Update Available"); }
std::wstring L10n::UpdateCheckFailed() { return T(L"检查更新失败：", L"Update check failed: "); }
std::wstring L10n::UpdateDownloading() { return T(L"正在下载更新并校验 SHA-256...", L"Downloading update and verifying SHA-256..."); }
std::wstring L10n::UpdateHashMismatch() { return T(L"SHA-256 校验失败，已取消更新。", L"SHA-256 verification failed. Update cancelled."); }

std::wstring L10n::LanguageMenu() { return L"语言 / Language"; }
std::wstring L10n::FollowSystem() { return L"跟随系统 / Follow System"; }
std::wstring L10n::PinMenu() { return T(L"窗口置顶", L"Keep on Top"); }
std::wstring L10n::WakeGuard() { return T(L"睡眠唤醒自动守护", L"Restore limit after sleep"); }
std::wstring L10n::AutoStart() { return T(L"开机自启", L"Start with Windows"); }
std::wstring L10n::AuthMenuReady() { return T(L"重置硬件控制权限", L"Reset hardware authorization"); }
std::wstring L10n::AuthMenuNeeded() { return T(L"授权硬件控制 (仅弹一次 UAC)", L"Authorize hardware control (one UAC prompt)"); }
std::wstring L10n::BatteryIconNote() { return T(L"系统电池图标说明", L"System battery icon note"); }
std::wstring L10n::Refresh() { return T(L"立即刷新", L"Refresh Now"); }
std::wstring L10n::Exit() { return T(L"退出", L"Exit"); }

std::wstring L10n::SetFailed() { return T(L"设置失败：", L"Could not apply the limit: "); }
std::wstring L10n::ReadFailed() { return T(L"读取充电上限失败：", L"Could not read the limit: "); }
std::wstring L10n::OnceFailed() { return T(L"临时充满失败：", L"Charge once failed: "); }
std::wstring L10n::BatteryIconExplain() { return T(L"当前 Windows 11 把电池图标放在快速设置里，没有只隐藏电池图标且不影响任务栏的可靠开关。", L"Windows 11 puts the battery icon in Quick Settings. There is no reliable switch that hides only the battery icon."); }
std::wstring L10n::PresetUnknown() { return T(L"未读取到当前方案", L"Current plan not read"); }
std::wstring L10n::CustomThreshold(int start, int stop) {
    return T(L"自定义", L"Custom") + L" (" + std::to_wstring(start) + L"%–" + std::to_wstring(stop) + L"%)";
}
std::wstring L10n::AuthLost() { return T(L"硬件授权已失效，请重新授权", L"Authorization lost, please re-authorize"); }

std::wstring L10n::PresetLabel(const std::string& id, const std::wstring& fallback, const std::string& backendId) {
    if (id == "home") return T(L"家用护电 (40%–70%)", L"Home (40%–70%)");
    if (id == "office") return T(L"办公均衡 (70%–90%)", L"Office (70%–90%)");
    if (id == "travel") return T(L"差旅满电 (95%–100%)", L"Travel (95%–100%)");
    if (id == "off") {
        if (backendId == "LenovoConsumerBackend")
            return T(L"关闭养护 (0%–100%)", L"Conservation Off (0%–100%)");
        return T(L"不限制 (0%–100%)", L"Unlimited (0%–100%)");
    }
    if (id == "asus60") return T(L"充电上限 60%", L"Charge limit 60%");
    if (id == "asus80") return T(L"充电上限 80%", L"Charge limit 80%");
    if (id == "asus100") return T(L"不限制 (100%)", L"Unlimited (100%)");
    if (id == "tp7580") return T(L"均衡养护 (75%–80%)", L"Balanced (75%–80%)");
    if (id == "conservation") return T(L"养护模式 (约 55%–60%)", L"Conservation (~55%–60%)");
    return fallback;
}

} // namespace lcg
