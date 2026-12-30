#include <cstdint>
#include "tray_icon.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace lcg {

HICON TrayIconRenderer::CreatePercentIcon(int percent, TrayTone tone) {
    int size = GetSystemMetrics(SM_CXSMICON);
    if (size < 16) size = 16;
    if (size > 64) size = 64;

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = size;
    bmi.bmiHeader.biHeight = -size;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC screenDc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP hColor = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HBITMAP hMask = CreateBitmap(size, size, 1, 1, nullptr);
    if (!hColor || !hMask || !bits) {
        if (hColor) DeleteObject(hColor);
        if (hMask) DeleteObject(hMask);
        ReleaseDC(nullptr, screenDc);
        return nullptr;
    }

    memset(bits, 0, (size_t)size * (size_t)size * 4);
    HDC memDc = CreateCompatibleDC(screenDc);
    HGDIOBJ oldBmp = SelectObject(memDc, hColor);

    // Background badge (dark slate with high contrast white digits)
    COLORREF bg = RGB(24, 30, 42);
    COLORREF bar = RGB(59, 130, 246);
    if (tone == TrayTone::Charging) bar = RGB(34, 197, 94);
    else if (tone == TrayTone::Low) bar = RGB(239, 68, 68);
    else if (tone == TrayTone::Protected) bar = RGB(14, 165, 233);

    HBRUSH hBg = CreateSolidBrush(bg);
    HPEN hPen = CreatePen(PS_SOLID, 1, RGB(58, 68, 86));
    HGDIOBJ oldBr = SelectObject(memDc, hBg);
    HGDIOBJ oldPn = SelectObject(memDc, hPen);
    int r = std::max(3, size / 5);
    RoundRect(memDc, 0, 0, size, size, r, r);
    SelectObject(memDc, oldBr);
    SelectObject(memDc, oldPn);
    DeleteObject(hBg);
    DeleteObject(hPen);

    // Bottom progress bar
    int barH = std::max(2, size / 7);
    int clamped = std::max(0, std::min(100, percent));
    int barW = std::max(2, ((size - 4) * clamped) / 100);
    RECT barTrack = { 2, size - barH - 2, size - 2, size - 2 };
    HBRUSH hTrack = CreateSolidBrush(RGB(51, 65, 85));
    FillRect(memDc, &barTrack, hTrack);
    DeleteObject(hTrack);
    RECT barFill = { 2, size - barH - 2, 2 + barW, size - 2 };
    HBRUSH hFill = CreateSolidBrush(bar);
    FillRect(memDc, &barFill, hFill);
    DeleteObject(hFill);

    // Percentage text
    wchar_t txt[8];
    if (percent < 0) wcscpy(txt, L"--");
    else swprintf(txt, 8, L"%d", std::min(percent, 100));

    int fontH = (percent >= 100) ? -(int)(size * 0.44f) : -(int)(size * 0.56f);
    HFONT hFont = CreateFontW(fontH, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HGDIOBJ oldFont = SelectObject(memDc, hFont);
    SetBkMode(memDc, TRANSPARENT);
    SetTextColor(memDc, RGB(255, 255, 255));
    RECT textRc = { 0, 0, size, size - barH - 1 };
    DrawTextW(memDc, txt, -1, &textRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(memDc, oldFont);
    DeleteObject(hFont);

    // Fix alpha channel: GDI leaves alpha=0 on drawn pixels, set opaque alpha where pixel != 0
    uint32_t* px = static_cast<uint32_t*>(bits);
    for (int i = 0; i < size * size; ++i) {
        if ((px[i] & 0x00FFFFFFu) != 0) {
            px[i] |= 0xFF000000u;
        }
    }

    SelectObject(memDc, oldBmp);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);

    ICONINFO ii = {};
    ii.fIcon = TRUE;
    ii.hbmColor = hColor;
    ii.hbmMask = hMask;
    HICON hIcon = CreateIconIndirect(&ii);
    DeleteObject(hColor);
    DeleteObject(hMask);
    return hIcon;
}

} // namespace lcg
