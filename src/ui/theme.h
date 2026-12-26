#pragma once

#include "app/app_settings.h"

#include <d2d1.h>
#include <windows.h>

namespace fem::ui {

struct ThemePalette {
    bool isDark = false;

    D2D1_COLOR_F sidebarBg{};
    D2D1_COLOR_F canvasBg{};
    D2D1_COLOR_F transportBg{};
    D2D1_COLOR_F cardBg{};
    D2D1_COLOR_F cardHoverBg{};
    D2D1_COLOR_F cardSelectedBg{};
    D2D1_COLOR_F border{};
    D2D1_COLOR_F divider{};
    D2D1_COLOR_F gridLine{};

    D2D1_COLOR_F textPrimary{};
    D2D1_COLOR_F textSecondary{};
    D2D1_COLOR_F textMuted{};

    D2D1_COLOR_F accentRed{};
    D2D1_COLOR_F accentRedHover{};
    D2D1_COLOR_F buttonBg{};
    D2D1_COLOR_F buttonHoverBg{};
    D2D1_COLOR_F buttonBorder{};

    D2D1_COLOR_F waveformBar{};
    D2D1_COLOR_F playhead{};
    D2D1_COLOR_F markerLine{};

    D2D1_COLOR_F pitchLine{};
    D2D1_COLOR_F pitchBand{};
    D2D1_COLOR_F resonanceLine{};
    D2D1_COLOR_F resonanceBand{};
    D2D1_COLOR_F weightLine{};
    D2D1_COLOR_F weightBand{};
    D2D1_COLOR_F breathyWarn{};
};

bool isWindowsSystemDarkTheme();
ThemePalette makeThemePalette(app::ThemeMode mode);
void applyWindowThemeAttributes(HWND hwnd, bool isDark);

}  // namespace fem::ui
