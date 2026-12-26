#pragma once

#include "app/app_settings.h"
#include "app/recording_library.h"
#include "dsp/analysis_types.h"
#include "ui/strings.h"
#include "ui/theme.h"

#include <d2d1.h>
#include <dwrite.h>
#include <windows.h>
#include <wrl/client.h>

#include <string>
#include <vector>

namespace fem::ui {

enum class HitTargetKind {
    None,
    ImportFile,
    RecordingCard,
    Title,
    ToggleMap,
    ExportAudio,
    MoreMenu,
    SettingsBtn,
    ZoomOut,
    ZoomFit,
    ZoomIn,
    TimelineScrub,
    MicSelect,
    RecordBtn,
    PauseRecBtn,
    PlayBtn,
    SkipBackBtn,
    SpeedBtn,
    MarkBtn,
    MarkMenuBtn,
    // Settings page controls
    SettingsBack,
    SettingFormat,
    SettingQuality,
    SettingFolder,
    SettingPitchMinDec,
    SettingPitchMinInc,
    SettingPitchMaxDec,
    SettingPitchMaxInc,
    SettingResMinDec,
    SettingResMinInc,
    SettingWeightMaxDec,
    SettingWeightMaxInc,
    SettingPresetFem,
    SettingPresetAndro,
    SettingThemeSystem,
    SettingThemeLight,
    SettingThemeDark,
    SettingLangEn,
    SettingLangPt,
};

struct HitRegion {
    HitTargetKind kind = HitTargetKind::None;
    D2D1_RECT_F rect{};
    int index = -1;
};

struct UiRenderState {
    const app::AppSettings* settings = nullptr;
    const std::vector<app::RecordingItem>* recordings = nullptr;
    int selectedIndex = -1;

    // Active audio & analysis
    std::wstring activeTitle;
    double totalDurationSec = 0.0;
    double playheadSec = 0.0;
    const std::vector<dsp::AnalysisFrame>* frames = nullptr;
    const dsp::AnalysisSummary* summary = nullptr;
    const std::vector<app::Marker>* markers = nullptr;

    // Live states
    bool isRecording = false;
    bool isRecordingPaused = false;
    bool isPlaying = false;
    bool isAnalyzing = false;
    bool inSettings = false;
    bool show2dMap = false;

    // Transport metadata
    std::wstring currentMicName;
    float playbackSpeed = 1.0f;

    // Viewport & interaction
    float sidebarScrollY = 0.0f;
    double viewStartSec = 0.0;
    double viewDurationSec = 15.0;
    bool hasHoverTime = false;
    double hoverTimeSec = 0.0;
    HitTargetKind hoveredKind = HitTargetKind::None;
    int hoveredIndex = -1;
};

class D2DRenderer {
public:
    D2DRenderer() = default;
    ~D2DRenderer() = default;

    bool initialize(HWND hwnd);
    void resize(UINT widthPx, UINT heightPx, float dpi);
    void discardDeviceResources();

    void render(const UiRenderState& state);

    // Hit testing in DIP coordinates
    HitRegion hitTest(float xDip, float yDip) const;
    bool mapXToTime(float xDip, double viewStartSec, double viewDurationSec, double& outTimeSec) const;
    D2D1_RECT_F sidebarListRect() const { return sidebarListRect_; }
    D2D1_RECT_F timelinePlotRect() const { return timelinePlotRect_; }
    float maxSidebarScroll() const { return maxSidebarScroll_; }

private:
    bool ensureDeviceResources();

    void drawSidebar(const UiRenderState& state, const ThemePalette& pal, const UiStrings& str);
    void drawMainHeader(const UiRenderState& state, const ThemePalette& pal, const UiStrings& str, float x0, float w);
    void drawInspectorBar(const UiRenderState& state, const ThemePalette& pal, const UiStrings& str, float x0, float w);
    void drawTimelineGraphs(const UiRenderState& state, const ThemePalette& pal, const UiStrings& str, float x0, float y0, float w, float h);
    void draw2dVoiceMap(const UiRenderState& state, const ThemePalette& pal, const UiStrings& str, float x0, float y0, float w, float h);
    void drawTransportBar(const UiRenderState& state, const ThemePalette& pal, const UiStrings& str);
    void drawSettingsPage(const UiRenderState& state, const ThemePalette& pal, const UiStrings& str);

    void drawRoundedButton(
        const D2D1_RECT_F& r,
        const wchar_t* label,
        const ThemePalette& pal,
        bool hovered,
        bool active = false,
        float radius = 6.0f,
        IDWriteTextFormat* fmt = nullptr);

    void addHit(HitTargetKind kind, const D2D1_RECT_F& rect, int index = -1);

    HWND hwnd_ = nullptr;
    float widthDip_ = 1120.0f;
    float heightDip_ = 720.0f;
    float dpi_ = 96.0f;

    Microsoft::WRL::ComPtr<ID2D1Factory> factory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> rt_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> dashedStroke_;

    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtTitle_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtHeading_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtBody_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtBodyBold_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtSmall_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtSmallCenter_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtSmallRight_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtCenter_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtMono_;

    std::vector<HitRegion> hits_;
    D2D1_RECT_F sidebarListRect_{};
    D2D1_RECT_F timelinePlotRect_{};
    float maxSidebarScroll_ = 0.0f;
};

std::wstring formatTimeShort(double sec);
std::wstring formatTimePrecise(double sec);

}  // namespace fem::ui
