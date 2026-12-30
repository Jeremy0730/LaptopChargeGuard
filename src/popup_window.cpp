#include "popup_window.h"
#include "l10n.h"
#include "common.h"

#include <windowsx.h>
#include <commctrl.h>
#include <algorithm>
#include <cstdio>
#include <cmath>

namespace lcg {

static inline int S(int dip, int dpi) { return MulDiv(dip, dpi, 96); }

// Shown in the dropdown when no preset matches the current state.
static std::wstring ComboPlaceholder(const PopupModel& m) {
    if (!m.canControl) return L10n::T(L"只读监控", L"Read-Only");
    return m.thresholdKnown ? L10n::CustomThreshold(m.activeStart, m.activeStop) : L10n::PresetUnknown();
}

static HFONT MakeFont(int pt, int dpi, int weight = FW_NORMAL) {
    int h = -MulDiv(pt, dpi, 72);
    return CreateFontW(h, 0, 0, 0, weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

static void FillRoundRect(HDC hdc, const RECT& r, int radius, COLORREF fill, COLORREF border, int borderW = 1) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pn = (borderW > 0) ? CreatePen(PS_SOLID, borderW, border) : (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ op = SelectObject(hdc, pn);
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    if (borderW > 0) DeleteObject(pn);
}

static void DrawLabel(HDC hdc, HFONT f, COLORREF c, const std::wstring& txt, RECT r, UINT fmt) {
    HGDIOBJ of = SelectObject(hdc, f);
    SetTextColor(hdc, c);
    SetBkMode(hdc, TRANSPARENT);
    DrawTextW(hdc, txt.c_str(), -1, &r, fmt | DT_NOPREFIX);
    SelectObject(hdc, of);
}

PopupWindow::PopupWindow() = default;
PopupWindow::~PopupWindow() {
    if (comboFont_) DeleteObject(comboFont_);
    if (hwnd_) DestroyWindow(hwnd_);
}

PopupWindow::Layout PopupWindow::ComputeLayout(const PopupModel& m, int dpi) {
    Layout L;
    L.dpi = dpi;
    int pad = S(14, dpi);
    int gap = S(10, dpi);
    L.width = S(400, dpi);
    int innerW = L.width - pad * 2;
    int y = pad;

    int hdrH = S(28, dpi);
    L.headerRect = { pad, y, pad + innerW, y + hdrH };
    int pinW = S(30, dpi);
    int langW = S(36, dpi);
    int btnH = S(24, dpi);
    int btnY = y + (hdrH - btnH) / 2;
    L.pinBtn = { pad + innerW - pinW, btnY, pad + innerW, btnY + btnH };
    L.langBtn = { L.pinBtn.left - S(6, dpi) - langW, btnY, L.pinBtn.left - S(6, dpi), btnY + btnH };
    y += hdrH + gap;

    int heroH = S(108, dpi);
    L.heroCard = { pad, y, pad + innerW, y + heroH };
    y += heroH + gap;

    int healthH = S(50, dpi);
    L.healthCard = { pad, y, pad + innerW, y + healthH };
    y += healthH + gap;

    int tempsH = S(66, dpi);
    L.tempsCard = { pad, y, pad + innerW, y + tempsH };
    y += tempsH + gap;

    int usageH = S(54, dpi);
    L.usageCard = { pad, y, pad + innerW, y + usageH };
    y += usageH + gap;

    int ctrlH = S(80, dpi);
    L.controlCard = { pad, y, pad + innerW, y + ctrlH };
    int ctrlPad = S(12, dpi);
    int ctrlRowY = y + S(38, dpi);
    int ctrlRowH = S(28, dpi);
    int onceW = S(136, dpi);
    int comboW = innerW - ctrlPad * 2 - onceW - S(8, dpi);
    L.comboRect = { pad + ctrlPad, ctrlRowY, pad + ctrlPad + comboW, ctrlRowY + ctrlRowH };
    L.chargeOnceBtn = { L.comboRect.right + S(8, dpi), ctrlRowY, pad + innerW - ctrlPad, ctrlRowY + ctrlRowH };
    y += ctrlH + gap;

    if (m.needsAuth) {
        int authH = S(34, dpi);
        L.authBtn = { pad, y, pad + innerW, y + authH };
        y += authH + gap;
    } else {
        L.authBtn = { 0, 0, 0, 0 };
    }

    int footH = S(26, dpi);
    L.footerRect = { pad, y, pad + innerW, y + footH };
    int updW = S(118, dpi);
    L.updateBtn = { pad + innerW - updW, y, pad + innerW, y + footH };
    y += footH + pad;

    L.height = y;
    return L;
}

void PopupWindow::PaintToDc(HDC hdc, const PopupModel& m, const Layout& L, HitZone hover, bool drawFakeCombo) {
    int dpi = L.dpi;
    const COLORREF cBg = RGB(246, 248, 252);
    const COLORREF cCard = RGB(255, 255, 255);
    const COLORREF cBorder = RGB(226, 232, 240);
    const COLORREF cText = RGB(15, 23, 42);
    const COLORREF cMuted = RGB(100, 116, 139);
    const COLORREF cAccent = RGB(37, 99, 235);
    const COLORREF cAccentSoft = RGB(239, 246, 255);
    const COLORREF cGreen = RGB(22, 163, 74);
    const COLORREF cGreenSoft = RGB(240, 253, 244);
    const COLORREF cAmber = RGB(217, 119, 6);
    const COLORREF cAmberSoft = RGB(255, 251, 235);
    const COLORREF cRed = RGB(220, 38, 38);

    RECT full = { 0, 0, L.width, L.height };
    HBRUSH bgBr = CreateSolidBrush(cBg);
    FillRect(hdc, &full, bgBr);
    DeleteObject(bgBr);

    HPEN outPen = CreatePen(PS_SOLID, 1, RGB(203, 213, 225));
    HGDIOBJ op = SelectObject(hdc, outPen);
    HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, 0, 0, L.width, L.height);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(outPen);

    HFONT fTitle = MakeFont(12, dpi, FW_SEMIBOLD);
    HFONT fBig = MakeFont(26, dpi, FW_BOLD);
    HFONT fSec = MakeFont(9, dpi, FW_SEMIBOLD);
    HFONT fVal = MakeFont(10, dpi, FW_SEMIBOLD);
    HFONT fBody = MakeFont(9, dpi, FW_NORMAL);
    HFONT fSmall = MakeFont(8, dpi, FW_NORMAL);
    HFONT fSmallB = MakeFont(8, dpi, FW_SEMIBOLD);

    int rad = S(10, dpi);
    int smRad = S(7, dpi);

    // 1. Header
    RECT titleRc = { L.headerRect.left, L.headerRect.top, L.langBtn.left - S(6, dpi), L.headerRect.bottom };
    DrawLabel(hdc, fTitle, cText, APP_NAME, titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    COLORREF langBg = (hover == HIT_LANG_BTN) ? cAccentSoft : cCard;
    FillRoundRect(hdc, L.langBtn, smRad, langBg, cBorder);
    DrawLabel(hdc, fSmallB, cText, L10n::LangToggle(), L.langBtn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    COLORREF pinBg = m.isPinned ? cAccent : ((hover == HIT_PIN_BTN) ? cAccentSoft : cCard);
    COLORREF pinFg = m.isPinned ? RGB(255, 255, 255) : cText;
    COLORREF pinBd = m.isPinned ? cAccent : cBorder;
    FillRoundRect(hdc, L.pinBtn, smRad, pinBg, pinBd);
    DrawLabel(hdc, fSmallB, pinFg, m.isPinned ? L"PIN" : L"Pin", L.pinBtn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // 2. Hero Battery Card
    FillRoundRect(hdc, L.heroCard, rad, cCard, cBorder);
    int hp = S(12, dpi);
    int pct = m.battery.hasPercent ? m.battery.percent : -1;
    wchar_t pctBuf[16];
    if (pct >= 0) swprintf(pctBuf, 16, L"%d%%", pct); else wcscpy(pctBuf, L"--%");
    RECT pctRc = { L.heroCard.left + hp, L.heroCard.top + S(8, dpi), L.heroCard.left + S(112, dpi), L.heroCard.top + S(54, dpi) };
    DrawLabel(hdc, fBig, cText, pctBuf, pctRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    std::wstring stText;
    COLORREF stBg = cAccentSoft, stFg = cAccent, barColor = cAccent;
    if (!m.battery.powerOnline) {
        stText = L10n::OnBattery();
        stBg = (pct >= 0 && pct <= 20) ? RGB(254, 242, 242) : RGB(241, 245, 249);
        stFg = (pct >= 0 && pct <= 20) ? cRed : cMuted;
        barColor = (pct >= 0 && pct <= 20) ? cRed : cAccent;
    } else if (m.chargeOnceActive) {
        stText = L10n::ChargeOnceBadge();
        stBg = cGreenSoft; stFg = cGreen; barColor = cGreen;
    } else if (m.battery.charging) {
        stText = L10n::Charging();
        stBg = cGreenSoft; stFg = cGreen; barColor = cGreen;
    } else {
        stText = L10n::Bypass();
        stBg = cAccentSoft; stFg = cAccent; barColor = cAccent;
    }
    RECT pillRc = { L.heroCard.left + S(108, dpi), L.heroCard.top + S(18, dpi), L.heroCard.left + S(196, dpi), L.heroCard.top + S(40, dpi) };
    FillRoundRect(hdc, pillRc, S(11, dpi), stBg, stBg, 0);
    DrawLabel(hdc, fSmallB, stFg, stText, pillRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Right side of hero: Power + Current, Voltage
    double pw = m.battery.powerWatts();
    double amps = m.battery.currentAmps();
    wchar_t pwrLine[64] = L"-- W";
    if (m.battery.hasPowerWatts()) {
        const wchar_t* sign = (m.battery.charging && pw >= 0.3) ? L"+" : ((m.battery.discharging && pw >= 0.3) ? L"-" : L"");
        if (std::fabs(amps) > 0.01) {
            swprintf(pwrLine, 64, L"%s%.1f W · %+.2f A", sign, pw, amps);
        } else {
            swprintf(pwrLine, 64, L"%s%.1f W", sign, pw);
        }
    }
    RECT rLine1 = { L.heroCard.left + S(198, dpi), L.heroCard.top + S(11, dpi), L.heroCard.right - hp, L.heroCard.top + S(31, dpi) };
    DrawLabel(hdc, fVal, cText, pwrLine, rLine1, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    std::wstring voltLine = L"-- V";
    if (m.battery.hasVoltage && m.battery.voltageMv > 0) {
        wchar_t vbuf[32];
        swprintf(vbuf, 32, L"%.2f V", m.battery.voltageMv / 1000.0);
        voltLine = std::wstring(vbuf) + L" · " + (m.battery.powerOnline ? L10n::T(L"交流电源", L"AC Power") : L10n::OnBattery());
    }
    RECT rLine2 = { L.heroCard.left + S(198, dpi), L.heroCard.top + S(33, dpi), L.heroCard.right - hp, L.heroCard.top + S(50, dpi) };
    DrawLabel(hdc, fSmall, cMuted, voltLine, rLine2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    // Progress bar
    RECT barTrack = { L.heroCard.left + hp, L.heroCard.top + S(63, dpi), L.heroCard.right - hp, L.heroCard.top + S(71, dpi) };
    FillRoundRect(hdc, barTrack, S(4, dpi), RGB(226, 232, 240), RGB(226, 232, 240), 0);
    int clamped = std::max(0, std::min(100, pct));
    int fillW = ((barTrack.right - barTrack.left) * clamped) / 100;
    if (fillW > 0) {
        RECT barFill = { barTrack.left, barTrack.top, barTrack.left + std::max(S(6, dpi), fillW), barTrack.bottom };
        FillRoundRect(hdc, barFill, S(4, dpi), barColor, barColor, 0);
    }

    wchar_t whBuf[64] = L"-- Wh";
    if (m.battery.hasRemaining && m.battery.hasFull && m.battery.fullMwh > 0) {
        swprintf(whBuf, 64, L"%.1f / %.1f Wh", m.battery.remainingMwh / 1000.0, m.battery.fullMwh / 1000.0);
    }
    RECT subL = { L.heroCard.left + hp, L.heroCard.top + S(78, dpi), L.heroCard.left + S(156, dpi), L.heroCard.bottom - S(8, dpi) };
    DrawLabel(hdc, fSmall, cMuted, whBuf, subL, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    std::wstring est = BatteryMonitor::DescribeEstimate(m.battery, m.thresholdKnown, m.activeStop, m.chargeOnceActive);
    RECT subR = { L.heroCard.left + S(156, dpi), L.heroCard.top + S(78, dpi), L.heroCard.right - hp, L.heroCard.bottom - S(8, dpi) };
    DrawLabel(hdc, fSmallB, cMuted, est, subR, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // 3. Health & Capacity Strip (3 equal cards)
    int gap8 = S(8, dpi);
    int cw3 = (L.healthCard.right - L.healthCard.left - gap8 * 2) / 3;
    std::wstring hTitles[3] = { L10n::Health(), L10n::Capacity(), L10n::Cycles() };
    std::wstring hVals[3];
    wchar_t tmp[48];
    if (m.battery.hasHealth()) { swprintf(tmp, 48, L"%.1f%%", m.battery.healthPercent()); hVals[0] = tmp; }
    else hVals[0] = L"--";
    if (m.battery.hasFull && m.battery.hasDesign) {
        swprintf(tmp, 48, L"%.1f/%.1fWh", m.battery.fullMwh / 1000.0, m.battery.designMwh / 1000.0);
        hVals[1] = tmp;
    } else hVals[1] = L"--";
    hVals[2] = m.battery.hasCycles ? L10n::CyclesValue(m.battery.cycles) : L"--";

    for (int i = 0; i < 3; ++i) {
        int x0 = L.healthCard.left + i * (cw3 + gap8);
        int x1 = (i == 2) ? L.healthCard.right : (x0 + cw3);
        RECT rc = { x0, L.healthCard.top, x1, L.healthCard.bottom };
        FillRoundRect(hdc, rc, smRad, cCard, cBorder);
        RECT tRc = { rc.left + S(6, dpi), rc.top + S(6, dpi), rc.right - S(6, dpi), rc.top + S(21, dpi) };
        RECT vRc = { rc.left + S(6, dpi), rc.top + S(23, dpi), rc.right - S(6, dpi), rc.bottom - S(5, dpi) };
        DrawLabel(hdc, fSmall, cMuted, hTitles[i], tRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DrawLabel(hdc, fVal, cText, hVals[i], vRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // 4. Live Temperatures Card
    FillRoundRect(hdc, L.tempsCard, rad, cCard, cBorder);
    RECT tempHdr = { L.tempsCard.left + hp, L.tempsCard.top + S(6, dpi), L.tempsCard.right - hp, L.tempsCard.top + S(22, dpi) };
    DrawLabel(hdc, fSmallB, cMuted, L10n::Temperatures(), tempHdr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    int nTemps = (int)m.temps.size();
    if (nTemps == 0) {
        RECT noRc = { L.tempsCard.left + hp, L.tempsCard.top + S(28, dpi), L.tempsCard.right - hp, L.tempsCard.bottom - S(8, dpi) };
        DrawLabel(hdc, fBody, cMuted, L10n::T(L"暂无温度传感器数据", L"No temperature sensors"), noRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    } else {
        int chipAreaW = (L.tempsCard.right - L.tempsCard.left) - hp * 2;
        int chipGap = S(8, dpi);
        int chipW = (chipAreaW - chipGap * (nTemps - 1)) / nTemps;
        for (int i = 0; i < nTemps; ++i) {
            int x0 = L.tempsCard.left + hp + i * (chipW + chipGap);
            int x1 = (i == nTemps - 1) ? (L.tempsCard.right - hp) : (x0 + chipW);
            RECT chip = { x0, L.tempsCard.top + S(26, dpi), x1, L.tempsCard.bottom - S(8, dpi) };
            FillRoundRect(hdc, chip, S(6, dpi), cBg, cBorder);

            std::wstring nm = (m.temps[i].id == "cpu") ? L"CPU"
                            : (m.temps[i].id == "battery") ? L10n::Battery()
                            : (m.temps[i].id == "ssd") ? L10n::Ssd()
                            : L10n::Gpu();
            wchar_t tv[24];
            swprintf(tv, 24, L"%.0f°C", m.temps[i].celsius);
            COLORREF tc = (m.temps[i].celsius >= 75.0) ? cRed : (m.temps[i].celsius >= 55.0 ? cAmber : cGreen);
            RECT lRc = { chip.left + S(7, dpi), chip.top, chip.left + chipW / 2 + S(4, dpi), chip.bottom };
            RECT rRc = { chip.left + chipW / 2 - S(4, dpi), chip.top, chip.right - S(7, dpi), chip.bottom };
            DrawLabel(hdc, fSmall, cMuted, nm, lRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            DrawLabel(hdc, fSec, tc, tv, rRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }

    // 5. System Usage Strip (2 equal cards: CPU & RAM)
    int cw2 = (L.usageCard.right - L.usageCard.left - gap8) / 2;
    for (int i = 0; i < 2; ++i) {
        int x0 = L.usageCard.left + i * (cw2 + gap8);
        int x1 = (i == 1) ? L.usageCard.right : (x0 + cw2);
        RECT rc = { x0, L.usageCard.top, x1, L.usageCard.bottom };
        FillRoundRect(hdc, rc, smRad, cCard, cBorder);

        double pctVal = (i == 0) ? m.usage.cpuPercent : m.usage.memoryPercent;
        std::wstring title = (i == 0) ? L10n::CpuUsage() : L10n::Memory();
        wchar_t valBuf[48];
        if (i == 0) swprintf(valBuf, 48, L"%.0f%%", pctVal);
        else swprintf(valBuf, 48, L"%.0f%% (%.1f/%.0fG)", pctVal, m.usage.usedGb, m.usage.totalGb);

        RECT tRc = { rc.left + S(10, dpi), rc.top + S(7, dpi), rc.left + S(78, dpi), rc.top + S(24, dpi) };
        RECT vRc = { rc.left + S(70, dpi), rc.top + S(7, dpi), rc.right - S(10, dpi), rc.top + S(24, dpi) };
        DrawLabel(hdc, fSmall, cMuted, title, tRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawLabel(hdc, fSmallB, cText, valBuf, vRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        RECT trk = { rc.left + S(10, dpi), rc.top + S(33, dpi), rc.right - S(10, dpi), rc.top + S(39, dpi) };
        FillRoundRect(hdc, trk, S(3, dpi), RGB(226, 232, 240), RGB(226, 232, 240), 0);
        int fw = (int)((trk.right - trk.left) * std::max(0.0, std::min(100.0, pctVal)) / 100.0);
        if (fw > 0) {
            COLORREF uc = (pctVal >= 85.0) ? cRed : (pctVal >= 65.0 ? cAmber : cAccent);
            RECT fl = { trk.left, trk.top, trk.left + std::max(S(4, dpi), fw), trk.bottom };
            FillRoundRect(hdc, fl, S(3, dpi), uc, uc, 0);
        }
    }

    // 6. Charge Protection Control Card
    FillRoundRect(hdc, L.controlCard, rad, cCard, cBorder);
    RECT cTitle = { L.controlCard.left + hp, L.controlCard.top + S(9, dpi), L.controlCard.left + S(210, dpi), L.controlCard.top + S(28, dpi) };
    DrawLabel(hdc, fSec, cText, L10n::ChargeProtection(), cTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    std::wstring thrTxt;
    if (m.canControl && !m.thresholdKnown) {
        thrTxt = L"--";
    } else if (m.canControl) {
        swprintf(tmp, 48, L"%d%% – %d%%", m.activeStart, m.activeStop);
        thrTxt = tmp;
    } else {
        thrTxt = L10n::T(L"只读监控", L"Read-Only");
    }
    RECT cRight = { L.controlCard.left + S(210, dpi), L.controlCard.top + S(9, dpi), L.controlCard.right - hp, L.controlCard.top + S(28, dpi) };
    DrawLabel(hdc, fSmallB, m.canControl ? cAccent : cMuted, thrTxt, cRight, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    if (drawFakeCombo) {
        FillRoundRect(hdc, L.comboRect, S(5, dpi), cBg, cBorder);
        std::wstring selLabel = ComboPlaceholder(m);
        for (const auto& p : m.presets) {
            if (p.id == m.activePresetId) { selLabel = L10n::PresetLabel(p.id, p.fallbackLabel, m.backendId); break; }
        }
        RECT txtR = { L.comboRect.left + S(8, dpi), L.comboRect.top, L.comboRect.right - S(22, dpi), L.comboRect.bottom };
        DrawLabel(hdc, fBody, cText, selLabel, txtR, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT arrR = { L.comboRect.right - S(20, dpi), L.comboRect.top, L.comboRect.right - S(4, dpi), L.comboRect.bottom };
        DrawLabel(hdc, fSmall, cMuted, L"▾", arrR, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    COLORREF onceBg = m.canControl ? ((hover == HIT_CHARGE_ONCE_BTN) ? RGB(29, 78, 216) : cAccent) : RGB(226, 232, 240);
    COLORREF onceFg = m.canControl ? RGB(255, 255, 255) : cMuted;
    FillRoundRect(hdc, L.chargeOnceBtn, S(6, dpi), onceBg, onceBg, 0);
    DrawLabel(hdc, fSmallB, onceFg, m.chargeOnceActive ? L10n::CancelChargeOnce() : L10n::ChargeOnce(), L.chargeOnceBtn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // 7. Optional Authorize Banner
    if (m.needsAuth) {
        COLORREF aBg = (hover == HIT_AUTH_BTN) ? RGB(254, 243, 199) : cAmberSoft;
        FillRoundRect(hdc, L.authBtn, smRad, aBg, cAmber);
        DrawLabel(hdc, fSmallB, cAmber, L10n::AuthButton(), L.authBtn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // 8. Bottom Row: Version & Device on left, Check Updates button on right (NO EC/authorized footer)
    std::wstring footL = !m.statusNotice.empty() ? m.statusNotice : (std::wstring(L"v") + APP_VERSION + L" · " + m.deviceLabel);
    RECT fLeft = { L.footerRect.left, L.footerRect.top, L.updateBtn.left - S(8, dpi), L.footerRect.bottom };
    DrawLabel(hdc, fSmall, cMuted, footL, fLeft, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    COLORREF updBg = (hover == HIT_UPDATE_BTN) ? cAccentSoft : cCard;
    FillRoundRect(hdc, L.updateBtn, smRad, updBg, cBorder);
    DrawLabel(hdc, fSmallB, cAccent, L10n::CheckUpdates(), L.updateBtn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    DeleteObject(fTitle); DeleteObject(fBig); DeleteObject(fSec);
    DeleteObject(fVal); DeleteObject(fBody); DeleteObject(fSmall); DeleteObject(fSmallB);
}

bool PopupWindow::RenderPreviewPng(const PopupModel& model, int dpi, const std::wstring& pngPath) {
    Layout L = ComputeLayout(model, dpi);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = L.width;
    bmi.bmiHeader.biHeight = -L.height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC screenDc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP hBmp = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hBmp || !bits) { ReleaseDC(nullptr, screenDc); return false; }

    HDC memDc = CreateCompatibleDC(screenDc);
    HGDIOBJ oldBmp = SelectObject(memDc, hBmp);
    PaintToDc(memDc, model, L, HIT_NONE, true);
    SelectObject(memDc, oldBmp);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);

    bool ok = SaveBgraToPng(pngPath, static_cast<const uint8_t*>(bits), L.width, L.height);
    DeleteObject(hBmp);
    return ok;
}

bool PopupWindow::EnsureCreated(HINSTANCE hInst, HWND ownerHwnd, const PopupCallbacks& cb) {
    cb_ = cb;
    if (hwnd_) return true;

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"LaptopChargeGuardPopupClass";
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        wc.lpszClassName, L"LaptopChargeGuard",
        WS_POPUP,
        0, 0, 400, 430,
        ownerHwnd, nullptr, hInst, this);
    if (!hwnd_) return false;

    if (HMODULE hDwm = LoadLibraryW(L"dwmapi.dll")) {
        using FnDwm = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
        auto fn = reinterpret_cast<FnDwm>(reinterpret_cast<void*>(GetProcAddress(hDwm, "DwmSetWindowAttribute")));
        if (fn) { DWORD pref = 2; fn(hwnd_, 33, &pref, sizeof(pref)); }
    }

    combo_ = CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        0, 0, 200, 200, hwnd_, (HMENU)1001, hInst, nullptr);

    RepositionControls();
    SyncComboItems();
    return true;
}

// The authorize banner makes the window taller; move it up if it would run off the work area.
static void KeepBottomOnScreen(HWND hwnd, int margin) {
    RECT r{};
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (!GetWindowRect(hwnd, &r) ||
        !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return;
    int limit = mi.rcWork.bottom - margin;
    if (r.bottom <= limit) return;
    int y = std::max((int)mi.rcWork.top, limit - (int)(r.bottom - r.top));
    SetWindowPos(hwnd, nullptr, r.left, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void PopupWindow::RepositionControls() {
    if (!hwnd_) return;
    UINT dpi = GetDpiForWindow(hwnd_);
    if (dpi == 0) dpi = 96;
    layout_ = ComputeLayout(model_, (int)dpi);

    RECT cur{};
    GetWindowRect(hwnd_, &cur);
    SetWindowPos(hwnd_, model_.isPinned ? HWND_TOPMOST : HWND_TOP,
        cur.left, cur.top, layout_.width, layout_.height,
        SWP_NOMOVE | SWP_NOACTIVATE);

    if (combo_) {
        if (comboFont_) DeleteObject(comboFont_);
        comboFont_ = MakeFont(9, (int)dpi, FW_NORMAL);
        SendMessageW(combo_, WM_SETFONT, (WPARAM)comboFont_, TRUE);
        MoveWindow(combo_,
            layout_.comboRect.left, layout_.comboRect.top,
            layout_.comboRect.right - layout_.comboRect.left,
            S(180, (int)dpi), TRUE);
        EnableWindow(combo_, model_.canControl && !model_.busy);
    }
}

void PopupWindow::SyncComboItems() {
    if (!combo_) return;
    updatingCombo_ = true;
    SendMessageW(combo_, CB_RESETCONTENT, 0, 0);
    for (const auto& p : model_.presets) {
        std::wstring label = L10n::PresetLabel(p.id, p.fallbackLabel, model_.backendId);
        SendMessageW(combo_, CB_ADDSTRING, 0, (LPARAM)label.c_str());
    }
    SyncComboSelection();
    SyncComboPlaceholder();
    EnableWindow(combo_, model_.canControl && !model_.busy);
    updatingCombo_ = false;
}

void PopupWindow::SyncComboSelection() {
    if (!combo_) return;
    int sel = -1;  // -1 clears the selection and shows the placeholder
    for (size_t i = 0; i < model_.presets.size(); ++i) {
        if (model_.presets[i].id == model_.activePresetId) sel = (int)i;
    }
    SendMessageW(combo_, CB_SETCURSEL, (WPARAM)sel, 0);
}

void PopupWindow::SyncComboPlaceholder() {
    if (!combo_) return;
    std::wstring text = ComboPlaceholder(model_);
    SendMessageW(combo_, CB_SETCUEBANNER, 0, (LPARAM)text.c_str());
}

void PopupWindow::UpdateModel(const PopupModel& model) {
    bool authChanged = (model.needsAuth != model_.needsAuth);
    bool presetChanged = (model.activePresetId != model_.activePresetId || model.presets.size() != model_.presets.size());
    bool placeholderChanged = (ComboPlaceholder(model) != ComboPlaceholder(model_));
    bool applyEnded = (model_.busy && !model.busy);
    model_ = model;
    if (!hwnd_) return;
    if (authChanged) {
        RepositionControls();
        if (visible_) KeepBottomOnScreen(hwnd_, S(10, layout_.dpi));
    }
    if (placeholderChanged) SyncComboPlaceholder();
    if (presetChanged) {
        SyncComboItems();
    } else if (combo_) {
        if (applyEnded) SyncComboSelection();
        EnableWindow(combo_, model_.canControl && !model_.busy);
    }
    Repaint();
}

void PopupWindow::ApplyPinnedTopmost(bool pinned) {
    model_.isPinned = pinned;
    if (!hwnd_) return;
    SetWindowPos(hwnd_, pinned ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    Repaint();
}

void PopupWindow::ShowNearTray() {
    if (!hwnd_) return;
    RepositionControls();
    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    int margin = S(10, layout_.dpi);
    int x = mi.rcWork.right - layout_.width - margin;
    int y = mi.rcWork.bottom - layout_.height - margin;
    if (x < mi.rcWork.left) x = mi.rcWork.left;
    if (y < mi.rcWork.top) y = mi.rcWork.top;

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, layout_.width, layout_.height, SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd_);
    visible_ = true;
    Repaint();
    if (cb_.onVisibilityChanged) cb_.onVisibilityChanged(cb_.ctx, true);
}

void PopupWindow::Hide() {
    if (!hwnd_ || !visible_) return;
    ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
    if (cb_.onVisibilityChanged) cb_.onVisibilityChanged(cb_.ctx, false);
}

void PopupWindow::RestoreNoActivate() {
    if (!hwnd_ || visible_) return;
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    visible_ = true;
    Repaint();
    if (cb_.onVisibilityChanged) cb_.onVisibilityChanged(cb_.ctx, true);
}

bool PopupWindow::IsVisible() const { return visible_ && hwnd_ && IsWindowVisible(hwnd_); }

bool PopupWindow::LostFocusWithin(ULONGLONG ms) const {
    return !visible_ && focusHideTick_ != 0 && GetTickCount64() - focusHideTick_ < ms;
}

void PopupWindow::Repaint() {
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

PopupWindow::HitZone PopupWindow::HitTest(int x, int y) const {
    POINT pt = { x, y };
    if (PtInRect(&layout_.langBtn, pt)) return HIT_LANG_BTN;
    if (PtInRect(&layout_.pinBtn, pt)) return HIT_PIN_BTN;
    if (PtInRect(&layout_.chargeOnceBtn, pt)) return HIT_CHARGE_ONCE_BTN;
    if (model_.needsAuth && PtInRect(&layout_.authBtn, pt)) return HIT_AUTH_BTN;
    if (PtInRect(&layout_.updateBtn, pt)) return HIT_UPDATE_BTN;
    if (PtInRect(&layout_.headerRect, pt)) return HIT_HEADER;
    return HIT_NONE;
}

LRESULT CALLBACK PopupWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PopupWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<PopupWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<PopupWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT PopupWindow::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            HDC memDc = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, layout_.width, layout_.height);
            HGDIOBJ ob = SelectObject(memDc, bmp);
            PaintToDc(memDc, model_, layout_, hover_, false);
            BitBlt(hdc, 0, 0, layout_.width, layout_.height, memDc, 0, 0, SRCCOPY);
            SelectObject(memDc, ob);
            DeleteObject(bmp);
            DeleteDC(memDc);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_DPICHANGED:
            RepositionControls();
            Repaint();
            return 0;
        case WM_MOUSEMOVE: {
            HitZone h = HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            if (h != hover_) { hover_ = h; Repaint(); }
            TRACKMOUSEEVENT tme = {};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd_;
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (hover_ != HIT_NONE) { hover_ = HIT_NONE; Repaint(); }
            return 0;
        case WM_LBUTTONDOWN: {
            HitZone h = HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            if (h == HIT_HEADER) {
                ReleaseCapture();
                SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                return 0;
            }
            if (h == HIT_LANG_BTN && cb_.onToggleLang) cb_.onToggleLang(cb_.ctx);
            else if (h == HIT_PIN_BTN && cb_.onTogglePin) cb_.onTogglePin(cb_.ctx);
            else if (h == HIT_CHARGE_ONCE_BTN && model_.canControl && !model_.busy && cb_.onChargeOnce) cb_.onChargeOnce(cb_.ctx);
            else if (h == HIT_AUTH_BTN && cb_.onAuthorize) cb_.onAuthorize(cb_.ctx);
            else if (h == HIT_UPDATE_BTN && cb_.onCheckUpdate) cb_.onCheckUpdate(cb_.ctx);
            return 0;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == 1001 && HIWORD(wp) == CBN_SELCHANGE && !updatingCombo_) {
                LRESULT idx = SendMessageW(combo_, CB_GETCURSEL, 0, 0);
                if (idx >= 0 && (size_t)idx < model_.presets.size() && cb_.onSelectPreset) {
                    cb_.onSelectPreset(cb_.ctx, model_.presets[(size_t)idx].id);
                }
            }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && !model_.isPinned && visible_) {
                focusHideTick_ = GetTickCount64();
                Hide();
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) Hide();
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace lcg
