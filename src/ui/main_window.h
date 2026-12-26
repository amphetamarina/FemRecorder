#pragma once

#include "app/app_settings.h"
#include "app/recording_library.h"
#include "audio/wasapi_engine.h"
#include "dsp/voice_analyzer.h"
#include "ui/d2d_renderer.h"

#include <windows.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fem::ui {

class MainWindow {
public:
    MainWindow();
    ~MainWindow();

    bool create(HINSTANCE hInstance, int nCmdShow);
    int runMessageLoop();

private:
    static LRESULT CALLBACK staticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(UINT msg, WPARAM wp, LPARAM lp);

    void refreshDevices();
    void refreshLibrary(const std::wstring& selectPath = L"");
    void selectRecording(int index);
    void startBackgroundAnalysis(std::wstring path, std::vector<float> mono, int sampleRate);
    void joinAnalysisThread();

    // Transport & recording actions
    void toggleRecord();
    void togglePauseRecording();
    void togglePlay();
    void skipBack();
    void addMarkerAtCurrentPos();

    // Menus & dialogs
    void showMicMenu(const D2D1_RECT_F& anchorDip);
    void showSpeedMenu(const D2D1_RECT_F& anchorDip);
    void showMarkersMenu(const D2D1_RECT_F& anchorDip);
    void showMoreMenu(const D2D1_RECT_F& anchorDip);
    void showCardContextMenu(int cardIndex, int screenX, int screenY);
    void doImportFile();
    void doExportAudio();
    void doRenameRecording(int index);
    void doDeleteRecording(int index);
    void doRevealInExplorer(int index);
    void doChangeStorageFolder();

    // Timeline viewport helpers
    void zoomFit();
    void zoomAround(double factor, double anchorTimeSec);
    void clampViewport();
    void applyTheme();
    void renderNow();

    float pxToDip(int px) const { return static_cast<float>(px) * 96.0f / dpi_; }
    POINT dipToScreen(float xDip, float yDip) const;

    HWND hwnd_ = nullptr;
    HINSTANCE hInstance_ = nullptr;
    float dpi_ = 96.0f;

    app::AppSettings settings_;
    app::RecordingLibrary library_;
    audio::WasapiEngine audio_;
    D2DRenderer renderer_;

    std::vector<audio::AudioDeviceInfo> captureDevices_;
    std::vector<app::RecordingItem> recordings_;
    int selectedIndex_ = -1;

    // Active loaded recording
    audio::AudioBuffer activeAudio_;
    dsp::AnalysisResult activeAnalysis_;
    std::vector<app::Marker> activeMarkers_;
    double playheadSec_ = 0.0;
    float playbackSpeed_ = 1.0f;

    // Live recording state
    std::mutex liveMutex_;
    std::unique_ptr<dsp::StreamingVoiceAnalyzer> liveAnalyzer_;
    std::vector<dsp::AnalysisFrame> liveFrames_;
    std::vector<dsp::AnalysisFrame> renderFramesSnapshot_;
    std::vector<app::Marker> liveMarkers_;

    // Background offline analysis worker
    std::mutex analysisMutex_;
    std::atomic<uint64_t> analysisJobId_{0};
    std::atomic<bool> analyzing_{false};
    std::wstring pendingAnalysisPath_;
    dsp::AnalysisResult pendingAnalysisResult_;
    std::thread analysisThread_;

    // UI navigation & interaction state
    bool inSettings_ = false;
    bool show2dMap_ = false;
    float sidebarScrollY_ = 0.0f;
    double viewStartSec_ = 0.0;
    double viewDurationSec_ = 15.0;
    bool scrubbing_ = false;
    bool hasHoverTime_ = false;
    double hoverTimeSec_ = 0.0;
    HitTargetKind hoveredKind_ = HitTargetKind::None;
    int hoveredIndex_ = -1;
};

}  // namespace fem::ui
