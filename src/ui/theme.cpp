#include "ui/theme.h"

#include <dwmapi.h>

namespace fem::ui {

namespace {

D2D1_COLOR_F rgba(uint32_t hexRgb, float alpha = 1.0f) {
    const float r = static_cast<float>((hexRgb >> 16) & 0xFF) / 255.0f;
    const float g = static_cast<float>((hexRgb >> 8) & 0xFF) / 255.0f;
    const float b = static_cast<float>(hexRgb & 0xFF) / 255.0f;
    return D2D1::ColorF(r, g, b, alpha);
}

}  // namespace

bool isWindowsSystemDarkTheme() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    const LSTATUS status = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        nullptr,
        &value,
        &size);
    if (status == ERROR_SUCCESS) {
        return value == 0;
    }
    return false;
}

ThemePalette makeThemePalette(app::ThemeMode mode) {
    const bool dark = (mode == app::ThemeMode::Dark) ||
                      (mode == app::ThemeMode::System && isWindowsSystemDarkTheme());
    ThemePalette p{};
    p.isDark = dark;

    if (!dark) {
        p.sidebarBg = rgba(0xF3F3F3);
        p.canvasBg = rgba(0xFFFFFF);
        p.transportBg = rgba(0xF5F5F5);
        p.cardBg = rgba(0xFBFBFB);
        p.cardHoverBg = rgba(0xF2F2F2);
        p.cardSelectedBg = rgba(0xFFFFFF);
        p.border = rgba(0xE2E2E2);
        p.divider = rgba(0xE5E5E5);
        p.gridLine = rgba(0xEFEFEF);

        p.textPrimary = rgba(0x1A1A1A);
        p.textSecondary = rgba(0x5C5C5C);
        p.textMuted = rgba(0x8A8A8A);

        p.accentRed = rgba(0xC42B1C);
        p.accentRedHover = rgba(0xD13438);
        p.buttonBg = rgba(0xFFFFFF);
        p.buttonHoverBg = rgba(0xEBEBEB);
        p.buttonBorder = rgba(0xD8D8D8);

        p.waveformBar = rgba(0xB8B8B8);
        p.playhead = rgba(0x1A1A1A);
        p.markerLine = rgba(0x9A9A9A);

        p.pitchLine = rgba(0x6D3BFF);
        p.pitchBand = rgba(0x6D3BFF, 0.09f);
        p.resonanceLine = rgba(0x00897B);
        p.resonanceBand = rgba(0x00897B, 0.09f);
        p.weightLine = rgba(0xD81B60);
        p.weightBand = rgba(0xD81B60, 0.09f);
        p.breathyWarn = rgba(0xE67E22, 0.85f);
    } else {
        p.sidebarBg = rgba(0x202020);
        p.canvasBg = rgba(0x191919);
        p.transportBg = rgba(0x202020);
        p.cardBg = rgba(0x272727);
        p.cardHoverBg = rgba(0x303030);
        p.cardSelectedBg = rgba(0x2E2E2E);
        p.border = rgba(0x383838);
        p.divider = rgba(0x323232);
        p.gridLine = rgba(0x282828);

        p.textPrimary = rgba(0xF3F3F3);
        p.textSecondary = rgba(0xB0B0B0);
        p.textMuted = rgba(0x7E7E7E);

        p.accentRed = rgba(0xD13438);
        p.accentRedHover = rgba(0xE04347);
        p.buttonBg = rgba(0x2D2D2D);
        p.buttonHoverBg = rgba(0x3A3A3A);
        p.buttonBorder = rgba(0x454545);

        p.waveformBar = rgba(0x5A5A5A);
        p.playhead = rgba(0xF5F5F5);
        p.markerLine = rgba(0x888888);

        p.pitchLine = rgba(0xA682FF);
        p.pitchBand = rgba(0xA682FF, 0.13f);
        p.resonanceLine = rgba(0x26C6DA);
        p.resonanceBand = rgba(0x26C6DA, 0.13f);
        p.weightLine = rgba(0xFF6090);
        p.weightBand = rgba(0xFF6090, 0.13f);
        p.breathyWarn = rgba(0xFFB74D, 0.90f);
    }
    return p;
}

void applyWindowThemeAttributes(HWND hwnd, bool isDark) {
    if (!hwnd) return;
    // DWMWA_USE_IMMERSIVE_DARK_MODE = 20 (Windows 11)
    const BOOL darkFlag = isDark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &darkFlag, sizeof(darkFlag));

    // DWMWA_WINDOW_CORNER_PREFERENCE = 33 -> DWMWCP_ROUND (2)
    const DWORD cornerPref = 2;
    DwmSetWindowAttribute(hwnd, 33, &cornerPref, sizeof(cornerPref));
}

}  // namespace fem::ui
