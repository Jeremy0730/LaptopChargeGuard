#pragma once
#include "battery.h"
#include "sensors.h"
#include "backends.h"
#include <windows.h>
#include <string>
#include <vector>

namespace lcg {

struct PopupModel {
    BatterySnapshot battery;
    UsageSnapshot usage;
    std::vector<TempReading> temps;
    std::vector<ChargePreset> presets;
    std::string backendId;
    std::string activePresetId;
    int activeStart = 0;
    int activeStop = 100;
    bool thresholdKnown = false;
    bool chargeOnceActive = false;
    bool canControl = false;
    bool needsAuth = false;
    bool isPinned = false;
    bool busy = false;
    std::wstring statusNotice;
    std::wstring deviceLabel;
};

struct PopupCallbacks {
    void* ctx = nullptr;
    void (*onSelectPreset)(void* ctx, const std::string& presetId) = nullptr;
    void (*onChargeOnce)(void* ctx) = nullptr;
    void (*onAuthorize)(void* ctx) = nullptr;
    void (*onTogglePin)(void* ctx) = nullptr;
    void (*onToggleLang)(void* ctx) = nullptr;
    void (*onCheckUpdate)(void* ctx) = nullptr;
    void (*onVisibilityChanged)(void* ctx, bool visible) = nullptr;
};

class PopupWindow {
public:
    PopupWindow();
    ~PopupWindow();

    bool EnsureCreated(HINSTANCE hInst, HWND ownerHwnd, const PopupCallbacks& cb);
    void ShowNearTray();
    void Hide();
    // Restore a pinned popup hidden by fullscreen, without stealing focus.
    void RestoreNoActivate();
    bool IsVisible() const;
    // True if the popup was hidden by a loss of focus in the last ms milliseconds.
    bool LostFocusWithin(ULONGLONG ms) const;
    void UpdateModel(const PopupModel& model);
    void SyncComboItems();
    void SyncComboPlaceholder();
    // Shows the preset that is really active, undoing a choice that was not applied.
    void SyncComboSelection();
    void ApplyPinnedTopmost(bool pinned);
    HWND Handle() const { return hwnd_; }

    static bool RenderPreviewPng(const PopupModel& model, int dpi, const std::wstring& pngPath);

private:
    enum HitZone {
        HIT_NONE = 0,
        HIT_HEADER,
        HIT_LANG_BTN,
        HIT_PIN_BTN,
        HIT_CHARGE_ONCE_BTN,
        HIT_AUTH_BTN,
        HIT_UPDATE_BTN
    };

    struct Layout {
        int dpi = 96;
        int width = 400;
        int height = 430;
        RECT headerRect{};
        RECT langBtn{};
        RECT pinBtn{};
        RECT heroCard{};
        RECT healthCard{};
        RECT tempsCard{};
        RECT usageCard{};
        RECT controlCard{};
        RECT comboRect{};
        RECT chargeOnceBtn{};
        RECT authBtn{};
        RECT footerRect{};
        RECT updateBtn{};
    };

    static Layout ComputeLayout(const PopupModel& m, int dpi);
    static void PaintToDc(HDC hdc, const PopupModel& m, const Layout& L, HitZone hover, bool drawFakeCombo);
    HitZone HitTest(int x, int y) const;
    void RepositionControls();
    void Repaint();

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    HWND hwnd_ = nullptr;
    HWND combo_ = nullptr;
    HFONT comboFont_ = nullptr;
    PopupModel model_;
    PopupCallbacks cb_;
    Layout layout_;
    HitZone hover_ = HIT_NONE;
    bool visible_ = false;
    bool updatingCombo_ = false;
    ULONGLONG focusHideTick_ = 0;
};

} // namespace lcg
