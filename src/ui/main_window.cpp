#include "ui/main_window.h"
#include "resource.h"

#include <commdlg.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace fem::ui {

namespace {

constexpr UINT WM_APP_ANALYSIS_DONE = WM_APP + 1;
constexpr UINT WM_APP_DEVICES_CHANGED = WM_APP + 2;
constexpr UINT WM_APP_PLAYBACK_ENDED = WM_APP + 3;
constexpr UINT_PTR kAnimTimerId = 101;
constexpr wchar_t kWindowClassName[] = L"FemRecorderMainWindow";
constexpr wchar_t kRenameClassName[] = L"FemRecorderRenameDlg";

struct RenameDialogState {
    std::wstring value;
    const wchar_t* okText = L"OK";
    const wchar_t* cancelText = L"Cancel";
    bool accepted = false;
    bool done = false;
    HWND editHwnd = nullptr;
};

LRESULT CALLBACK renameDlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<RenameDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<RenameDialogState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            HFONT font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
            st->editHwnd = CreateWindowExW(
                WS_EX_CLIENTEDGE, L"EDIT", st->value.c_str(),
                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP,
                16, 18, 308, 26, hwnd, reinterpret_cast<HMENU>(1001), cs->hInstance, nullptr);
            SendMessageW(st->editHwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            SendMessageW(st->editHwnd, EM_SETSEL, 0, -1);

            HWND okBtn = CreateWindowExW(
                0, L"BUTTON", st->okText, WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP,
                164, 58, 76, 28, hwnd, reinterpret_cast<HMENU>(IDOK), cs->hInstance, nullptr);
            HWND cancelBtn = CreateWindowExW(
                0, L"BUTTON", st->cancelText, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
                248, 58, 76, 28, hwnd, reinterpret_cast<HMENU>(IDCANCEL), cs->hInstance, nullptr);
            SendMessageW(okBtn, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            SendMessageW(cancelBtn, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            SetFocus(st->editHwnd);
            return 0;
        }
        case WM_COMMAND: {
            const WORD id = LOWORD(wp);
            if (id == IDOK && st) {
                wchar_t buf[260]{};
                GetWindowTextW(st->editHwnd, buf, 260);
                st->value = buf;
                st->accepted = true;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDCANCEL && st) {
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            if (st) st->done = true;
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool showRenameDialog(
    HWND owner,
    HINSTANCE hInst,
    const wchar_t* caption,
    const wchar_t* okText,
    const wchar_t* cancelText,
    std::wstring& inOutName) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = renameDlgProc;
        wc.hInstance = hInst;
        wc.lpszClassName = kRenameClassName;
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        registered = true;
    }

    RenameDialogState st;
    st.value = inOutName;
    st.okText = okText;
    st.cancelText = cancelText;

    RECT ownerRc{};
    GetWindowRect(owner, &ownerRc);
    const int w = 356;
    const int h = 136;
    const int x = ownerRc.left + ((ownerRc.right - ownerRc.left) - w) / 2;
    const int y = ownerRc.top + ((ownerRc.bottom - ownerRc.top) - h) / 2;

    EnableWindow(owner, FALSE);
    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, kRenameClassName, caption,
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, w, h, owner, nullptr, hInst, &st);

    MSG msg{};
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(dlg, WM_COMMAND, IDOK, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    if (st.accepted && !st.value.empty()) {
        inOutName = st.value;
        return true;
    }
    return false;
}

}  // namespace

MainWindow::MainWindow()
    : settings_(app::loadAppSettings()),
      library_(settings_.storageFolder) {}

MainWindow::~MainWindow() {
    joinAnalysisThread();
}

bool MainWindow::create(HINSTANCE hInstance, int nCmdShow) {
    hInstance_ = hInstance;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = staticWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    wc.hIconSm = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    wc.lpszClassName = kWindowClassName;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        0,
        kWindowClassName,
        L"FemRecorder",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 1180, 740,
        nullptr, nullptr, hInstance, this);
    if (!hwnd_) return false;

    dpi_ = static_cast<float>(GetDpiForWindow(hwnd_));
    if (!renderer_.initialize(hwnd_)) {
        return false;
    }

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    renderer_.resize(static_cast<UINT>(rc.right - rc.left), static_cast<UINT>(rc.bottom - rc.top), dpi_);

    show2dMap_ = settings_.showSummaryScatter;
    applyTheme();
    refreshDevices();

    audio_.setDevicesChangedCallback([this]() {
        if (hwnd_) PostMessageW(hwnd_, WM_APP_DEVICES_CHANGED, 0, 0);
    });

    refreshLibrary();
    SetTimer(hwnd_, kAnimTimerId, 33, nullptr);

    ShowWindow(hwnd_, nCmdShow);
    UpdateWindow(hwnd_);
    return true;
}

int MainWindow::runMessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK MainWindow::staticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->handleMessage(msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

POINT MainWindow::dipToScreen(float xDip, float yDip) const {
    POINT pt{};
    pt.x = static_cast<LONG>(std::lround(xDip * dpi_ / 96.0f));
    pt.y = static_cast<LONG>(std::lround(yDip * dpi_ / 96.0f));
    ClientToScreen(hwnd_, &pt);
    return pt;
}

void MainWindow::applyTheme() {
    const auto pal = makeThemePalette(settings_.themeMode);
    applyWindowThemeAttributes(hwnd_, pal.isDark);
}

void MainWindow::refreshDevices() {
    captureDevices_ = audio_.enumerateCaptureDevices();
    if (captureDevices_.empty()) return;

    bool found = false;
    for (const auto& d : captureDevices_) {
        if (d.id == settings_.selectedDeviceId) {
            found = true;
            break;
        }
    }
    if (!found) {
        settings_.selectedDeviceId = captureDevices_.front().id;
    }
}

void MainWindow::refreshLibrary(const std::wstring& selectPath) {
    std::wstring prevPath = selectPath;
    if (prevPath.empty() && selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(recordings_.size())) {
        prevPath = recordings_[static_cast<size_t>(selectedIndex_)].filePath;
    }

    recordings_ = library_.scanRecordings();
    int targetIdx = -1;
    for (size_t i = 0; i < recordings_.size(); ++i) {
        if (!prevPath.empty() && recordings_[i].filePath == prevPath) {
            targetIdx = static_cast<int>(i);
            break;
        }
    }
    if (targetIdx < 0 && !recordings_.empty()) {
        targetIdx = 0;
    }

    if (targetIdx >= 0) {
        selectRecording(targetIdx);
    } else {
        selectedIndex_ = -1;
        activeAudio_.mono.clear();
        activeAnalysis_ = {};
        activeMarkers_.clear();
        playheadSec_ = 0.0;
        viewStartSec_ = 0.0;
        viewDurationSec_ = 15.0;
    }
}

void MainWindow::joinAnalysisThread() {
    ++analysisJobId_;
    if (analysisThread_.joinable()) {
        analysisThread_.join();
    }
    analyzing_.store(false);
}

void MainWindow::selectRecording(int index) {
    if (audio_.isRecording()) return;
    if (index < 0 || index >= static_cast<int>(recordings_.size())) return;

    audio_.stopPlayback();
    selectedIndex_ = index;
    playheadSec_ = 0.0;
    const auto& item = recordings_[static_cast<size_t>(index)];

    activeMarkers_ = app::RecordingLibrary::loadMarkers(item.filePath);

    std::string err;
    activeAudio_.mono.clear();
    audio::loadAudioFileMono(item.filePath, activeAudio_, &err);

    // Try fast binary analysis cache first
    dsp::AnalysisResult cached;
    if (app::RecordingLibrary::loadAnalysisCache(item.filePath, cached)) {
        joinAnalysisThread();
        activeAnalysis_ = std::move(cached);
        recordings_[static_cast<size_t>(index)].hasSummary = true;
        recordings_[static_cast<size_t>(index)].summary = activeAnalysis_.summary;
        recordings_[static_cast<size_t>(index)].durationSec = activeAudio_.durationSec();
        zoomFit();
    } else {
        activeAnalysis_ = {};
        zoomFit();
        if (!activeAudio_.mono.empty()) {
            startBackgroundAnalysis(item.filePath, activeAudio_.mono, activeAudio_.sampleRate);
        }
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::startBackgroundAnalysis(std::wstring path, std::vector<float> mono, int sampleRate) {
    joinAnalysisThread();
    const uint64_t jobId = ++analysisJobId_;
    analyzing_.store(true);

    analysisThread_ = std::thread([this, jobId, path = std::move(path), mono = std::move(mono), sampleRate]() {
        auto result = dsp::analyzeAudioBuffer(mono.data(), mono.size(), sampleRate);
        app::RecordingLibrary::saveAnalysisCache(path, result);

        if (analysisJobId_.load() == jobId) {
            {
                std::lock_guard<std::mutex> lock(analysisMutex_);
                pendingAnalysisPath_ = path;
                pendingAnalysisResult_ = std::move(result);
            }
            analyzing_.store(false);
            if (hwnd_) PostMessageW(hwnd_, WM_APP_ANALYSIS_DONE, 0, 0);
        }
    });
}

void MainWindow::toggleRecord() {
    if (audio_.isRecording()) {
        // Stop recording and save
        audio::AudioBuffer recorded;
        audio_.stopRecording(recorded);

        std::vector<app::Marker> savedMarkers;
        {
            std::lock_guard<std::mutex> lock(liveMutex_);
            savedMarkers = liveMarkers_;
            liveMarkers_.clear();
            liveAnalyzer_.reset();
        }

        if (!recorded.mono.empty()) {
            const auto& str = getUiStrings(settings_.language);
            const std::wstring outPath = library_.nextRecordingPath(settings_.recordingFormat, str.defaultRecordingBase);
            const int bitrate = (settings_.preferredQuality == 0) ? 128000 :
                                (settings_.preferredQuality == 2) ? 256000 : 192000;
            std::string err;
            if (audio::saveAudioFile(outPath, recorded.mono, recorded.sampleRate,
                                     settings_.recordingFormat, bitrate, &err)) {
                app::RecordingLibrary::saveMarkers(outPath, savedMarkers);
                refreshLibrary(outPath);
            }
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    // Start live recording
    audio_.stopPlayback();
    inSettings_ = false;
    {
        std::lock_guard<std::mutex> lock(liveMutex_);
        liveFrames_.clear();
        liveMarkers_.clear();
        liveAnalyzer_.reset();
    }

    viewStartSec_ = 0.0;
    viewDurationSec_ = 15.0;
    playheadSec_ = 0.0;

    std::string err;
    audio_.startRecording(
        settings_.selectedDeviceId,
        [this](const float* mono, size_t count, int sampleRate) {
            std::lock_guard<std::mutex> lock(liveMutex_);
            if (!liveAnalyzer_) {
                liveAnalyzer_ = std::make_unique<dsp::StreamingVoiceAnalyzer>(sampleRate);
            }
            liveAnalyzer_->pushSamples(mono, count, liveFrames_);
        },
        &err);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::togglePauseRecording() {
    if (!audio_.isRecording()) return;
    audio_.setRecordingPaused(!audio_.isRecordingPaused());
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::togglePlay() {
    if (audio_.isRecording()) return;
    if (activeAudio_.mono.empty()) return;

    if (audio_.isPlaying()) {
        playheadSec_ = audio_.playbackTimeSec();
        audio_.stopPlayback();
    } else {
        const double total = activeAudio_.durationSec();
        if (playheadSec_ >= total - 0.05) {
            playheadSec_ = 0.0;
        }
        std::string err;
        audio_.startPlayback(
            activeAudio_.mono,
            activeAudio_.sampleRate,
            playheadSec_,
            playbackSpeed_,
            [this]() {
                if (hwnd_) PostMessageW(hwnd_, WM_APP_PLAYBACK_ENDED, 0, 0);
            },
            &err);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::skipBack() {
    if (audio_.isRecording()) return;
    const double cur = audio_.isPlaying() ? audio_.playbackTimeSec() : playheadSec_;
    const double next = (cur > 5.0) ? (cur - 5.0) : 0.0;
    playheadSec_ = next;
    if (audio_.isPlaying()) {
        audio_.seekPlayback(next);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::addMarkerAtCurrentPos() {
    const auto& str = getUiStrings(settings_.language);
    if (audio_.isRecording()) {
        std::lock_guard<std::mutex> lock(liveMutex_);
        const double t = audio_.recordedDurationSec();
        liveMarkers_.push_back({t, std::wstring(str.markerPrefix) + std::to_wstring(liveMarkers_.size() + 1)});
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    if (selectedIndex_ < 0 || selectedIndex_ >= static_cast<int>(recordings_.size())) return;
    const double t = audio_.isPlaying() ? audio_.playbackTimeSec() : playheadSec_;
    activeMarkers_.push_back({t, std::wstring(str.markerPrefix) + std::to_wstring(activeMarkers_.size() + 1)});
    std::sort(activeMarkers_.begin(), activeMarkers_.end(), [](const app::Marker& a, const app::Marker& b) {
        return a.timeSec < b.timeSec;
    });
    const auto& path = recordings_[static_cast<size_t>(selectedIndex_)].filePath;
    app::RecordingLibrary::saveMarkers(path, activeMarkers_);
    recordings_[static_cast<size_t>(selectedIndex_)].markers = activeMarkers_;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::zoomFit() {
    const double dur = std::max(1.0, activeAudio_.durationSec());
    viewStartSec_ = 0.0;
    viewDurationSec_ = dur;
}

void MainWindow::zoomAround(double factor, double anchorTimeSec) {
    const double total = std::max(1.0, audio_.isRecording() ? audio_.recordedDurationSec() : activeAudio_.durationSec());
    const double newDur = std::clamp(viewDurationSec_ * factor, 1.0, std::max(15.0, total));
    const double rel = (viewDurationSec_ > 1e-6) ? ((anchorTimeSec - viewStartSec_) / viewDurationSec_) : 0.5;
    viewDurationSec_ = newDur;
    viewStartSec_ = anchorTimeSec - rel * newDur;
    clampViewport();
}

void MainWindow::clampViewport() {
    const double total = std::max(1.0, audio_.isRecording() ? audio_.recordedDurationSec() : activeAudio_.durationSec());
    if (viewDurationSec_ >= total) {
        viewStartSec_ = 0.0;
        viewDurationSec_ = std::max(1.0, total);
    } else {
        viewStartSec_ = std::clamp(viewStartSec_, 0.0, std::max(0.0, total - viewDurationSec_));
    }
}

void MainWindow::showMicMenu(const D2D1_RECT_F& anchorDip) {
    refreshDevices();
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < captureDevices_.size(); ++i) {
        UINT flags = MF_STRING;
        if (captureDevices_[i].id == settings_.selectedDeviceId) {
            flags |= MF_CHECKED;
        }
        AppendMenuW(menu, flags, 100 + i, captureDevices_[i].name.c_str());
    }
    if (captureDevices_.empty()) {
        const auto& str = getUiStrings(settings_.language);
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, str.noMicsDetected);
    }

    const POINT pt = dipToScreen(anchorDip.left, anchorDip.top);
    const UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN | TPM_LEFTALIGN,
                                    pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (cmd >= 100 && (cmd - 100) < captureDevices_.size()) {
        settings_.selectedDeviceId = captureDevices_[cmd - 100].id;
        app::saveAppSettings(settings_);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::showSpeedMenu(const D2D1_RECT_F& anchorDip) {
    static constexpr float kSpeeds[] = {0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f};
    static constexpr const wchar_t* kLabels[] = {L"0.5\u00d7", L"0.75\u00d7", L"1\u00d7", L"1.25\u00d7", L"1.5\u00d7", L"2\u00d7"};
    HMENU menu = CreatePopupMenu();
    for (int i = 0; i < 6; ++i) {
        UINT flags = MF_STRING;
        if (std::abs(playbackSpeed_ - kSpeeds[i]) < 0.01f) flags |= MF_CHECKED;
        AppendMenuW(menu, flags, 200 + i, kLabels[i]);
    }
    const POINT pt = dipToScreen(anchorDip.left, anchorDip.top);
    const UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN | TPM_LEFTALIGN,
                                    pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (cmd >= 200 && cmd < 206) {
        playbackSpeed_ = kSpeeds[cmd - 200];
        audio_.setPlaybackSpeed(playbackSpeed_);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::showMarkersMenu(const D2D1_RECT_F& anchorDip) {
    const auto& str = getUiStrings(settings_.language);
    HMENU menu = CreatePopupMenu();
    if (activeMarkers_.empty()) {
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, str.noMarkers);
    } else {
        for (size_t i = 0; i < activeMarkers_.size(); ++i) {
            const std::wstring itemText = formatTimePrecise(activeMarkers_[i].timeSec) + L"  -  " + activeMarkers_[i].label;
            AppendMenuW(menu, MF_STRING, 300 + i, itemText.c_str());
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, 999, str.clearMarkers);
    }
    const POINT pt = dipToScreen(anchorDip.right, anchorDip.top);
    const UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN | TPM_RIGHTALIGN,
                                    pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);

    if (cmd == 999 && selectedIndex_ >= 0) {
        activeMarkers_.clear();
        const auto& path = recordings_[static_cast<size_t>(selectedIndex_)].filePath;
        app::RecordingLibrary::saveMarkers(path, activeMarkers_);
        recordings_[static_cast<size_t>(selectedIndex_)].markers.clear();
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (cmd >= 300 && (cmd - 300) < activeMarkers_.size()) {
        playheadSec_ = activeMarkers_[cmd - 300].timeSec;
        if (audio_.isPlaying()) audio_.seekPlayback(playheadSec_);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::showMoreMenu(const D2D1_RECT_F& anchorDip) {
    const auto& str = getUiStrings(settings_.language);
    HMENU menu = CreatePopupMenu();
    const bool hasSel = (selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(recordings_.size()));
    AppendMenuW(menu, MF_STRING | (hasSel ? 0 : MF_GRAYED), 401, str.rename);
    AppendMenuW(menu, MF_STRING | (hasSel ? 0 : MF_GRAYED), 402, str.revealInExplorer);
    AppendMenuW(menu, MF_STRING | (hasSel ? 0 : MF_GRAYED), 403, str.deleteItem);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 404, str.settings);

    const POINT pt = dipToScreen(anchorDip.right, anchorDip.bottom);
    const UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_TOPALIGN | TPM_RIGHTALIGN,
                                    pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (cmd == 401) doRenameRecording(selectedIndex_);
    else if (cmd == 402) doRevealInExplorer(selectedIndex_);
    else if (cmd == 403) doDeleteRecording(selectedIndex_);
    else if (cmd == 404) {
        inSettings_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::showCardContextMenu(int cardIndex, int screenX, int screenY) {
    if (cardIndex < 0 || cardIndex >= static_cast<int>(recordings_.size())) return;
    const auto& str = getUiStrings(settings_.language);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 501, str.rename);
    AppendMenuW(menu, MF_STRING, 502, str.revealInExplorer);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 503, str.deleteItem);

    const UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_TOPALIGN | TPM_LEFTALIGN,
                                    screenX, screenY, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (cmd == 501) doRenameRecording(cardIndex);
    else if (cmd == 502) doRevealInExplorer(cardIndex);
    else if (cmd == 503) doDeleteRecording(cardIndex);
}

void MainWindow::doImportFile() {
    wchar_t fileBuf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Audio files (*.wav;*.m4a;*.mp3;*.flac;*.wma)\0*.wav;*.m4a;*.mp3;*.flac;*.wma\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        std::wstring imported;
        std::string err;
        if (library_.importFile(fileBuf, imported, &err)) {
            refreshLibrary(imported);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void MainWindow::doExportAudio() {
    if (activeAudio_.mono.empty() || selectedIndex_ < 0) return;

    wchar_t fileBuf[MAX_PATH]{};
    const auto& title = recordings_[static_cast<size_t>(selectedIndex_)].title;
    wcsncpy_s(fileBuf, title.c_str(), _TRUNCATE);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"WAV 16-bit PCM (*.wav)\0*.wav\0WAV 32-bit Float (*.wav)\0*.wav\0M4A AAC (*.m4a)\0*.m4a\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"wav";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (GetSaveFileNameW(&ofn)) {
        auto fmt = audio::AudioFileFormat::WavPcm16;
        if (ofn.nFilterIndex == 2) fmt = audio::AudioFileFormat::WavFloat32;
        else if (ofn.nFilterIndex == 3) fmt = audio::AudioFileFormat::M4aAac;
        std::string err;
        audio::saveAudioFile(fileBuf, activeAudio_.mono, activeAudio_.sampleRate, fmt, 192000, &err);
    }
}

void MainWindow::doRenameRecording(int index) {
    if (index < 0 || index >= static_cast<int>(recordings_.size())) return;
    std::wstring name = recordings_[static_cast<size_t>(index)].title;
    const auto& str = getUiStrings(settings_.language);
    if (showRenameDialog(hwnd_, hInstance_, str.rename, str.okBtn, str.cancelBtn, name)) {
        std::wstring newPath;
        std::string err;
        if (library_.renameRecording(recordings_[static_cast<size_t>(index)].filePath, name, newPath, &err)) {
            refreshLibrary(newPath);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void MainWindow::doDeleteRecording(int index) {
    if (index < 0 || index >= static_cast<int>(recordings_.size())) return;
    if (index == selectedIndex_) {
        audio_.stopPlayback();
        joinAnalysisThread();
    }
    library_.deleteRecording(recordings_[static_cast<size_t>(index)].filePath);
    refreshLibrary();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::doRevealInExplorer(int index) {
    if (index < 0 || index >= static_cast<int>(recordings_.size())) return;
    const std::wstring arg = L"/select,\"" + recordings_[static_cast<size_t>(index)].filePath + L"\"";
    ShellExecuteW(hwnd_, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
}

void MainWindow::doChangeStorageFolder() {
    Microsoft::WRL::ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) {
        return;
    }
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    if (SUCCEEDED(dlg->Show(hwnd_))) {
        Microsoft::WRL::ComPtr<IShellItem> item;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                settings_.storageFolder = path;
                CoTaskMemFree(path);
                app::saveAppSettings(settings_);
                library_.setStorageFolder(settings_.storageFolder);
                refreshLibrary();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
    }
}

void MainWindow::renderNow() {
    UiRenderState st{};
    st.settings = &settings_;
    st.recordings = &recordings_;
    st.selectedIndex = selectedIndex_;
    st.isRecording = audio_.isRecording();
    st.isRecordingPaused = audio_.isRecordingPaused();
    st.isPlaying = audio_.isPlaying();
    st.isAnalyzing = analyzing_.load();
    st.inSettings = inSettings_;
    st.show2dMap = show2dMap_;
    st.playbackSpeed = playbackSpeed_;
    st.sidebarScrollY = sidebarScrollY_;
    st.hasHoverTime = hasHoverTime_;
    st.hoverTimeSec = hoverTimeSec_;
    st.hoveredKind = hoveredKind_;
    st.hoveredIndex = hoveredIndex_;

    for (const auto& dev : captureDevices_) {
        if (dev.id == settings_.selectedDeviceId) {
            st.currentMicName = dev.name;
            break;
        }
    }

    if (st.isRecording) {
        {
            std::lock_guard<std::mutex> lock(liveMutex_);
            renderFramesSnapshot_ = liveFrames_;
            st.markers = &liveMarkers_;
        }
        st.totalDurationSec = audio_.recordedDurationSec();
        st.playheadSec = st.totalDurationSec;
        st.frames = &renderFramesSnapshot_;
        st.viewDurationSec = 15.0;
        st.viewStartSec = std::max(0.0, st.totalDurationSec - 14.0);
    } else {
        if (selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(recordings_.size())) {
            st.activeTitle = recordings_[static_cast<size_t>(selectedIndex_)].title;
        }
        st.totalDurationSec = activeAudio_.durationSec();
        st.playheadSec = st.isPlaying ? audio_.playbackTimeSec() : playheadSec_;
        st.frames = &activeAnalysis_.frames;
        st.summary = &activeAnalysis_.summary;
        st.markers = &activeMarkers_;
        st.viewStartSec = viewStartSec_;
        st.viewDurationSec = viewDurationSec_;
    }

    renderer_.render(st);
}

LRESULT MainWindow::handleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SIZE: {
            const UINT w = LOWORD(lp);
            const UINT h = HIWORD(lp);
            renderer_.resize(w, h, dpi_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_DPICHANGED: {
            dpi_ = static_cast<float>(HIWORD(wp));
            auto* suggested = reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            renderer_.resize(static_cast<UINT>(rc.right - rc.left), static_cast<UINT>(rc.bottom - rc.top), dpi_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_SETTINGCHANGE: {
            if (settings_.themeMode == app::ThemeMode::System) {
                applyTheme();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            renderNow();
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;

        case WM_TIMER: {
            if (wp == kAnimTimerId) {
                if (audio_.isRecording() || audio_.isPlaying() || analyzing_.load()) {
                    if (audio_.isPlaying()) {
                        playheadSec_ = audio_.playbackTimeSec();
                        // Auto-page timeline during zoomed playback
                        if (playheadSec_ > viewStartSec_ + viewDurationSec_) {
                            viewStartSec_ = playheadSec_ - viewDurationSec_ * 0.1;
                            clampViewport();
                        }
                    }
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            return 0;
        }

        case WM_APP_ANALYSIS_DONE: {
            std::wstring donePath;
            dsp::AnalysisResult doneRes;
            {
                std::lock_guard<std::mutex> lock(analysisMutex_);
                donePath = pendingAnalysisPath_;
                doneRes = std::move(pendingAnalysisResult_);
            }
            if (selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(recordings_.size()) &&
                recordings_[static_cast<size_t>(selectedIndex_)].filePath == donePath) {
                activeAnalysis_ = std::move(doneRes);
                recordings_[static_cast<size_t>(selectedIndex_)].hasSummary = true;
                recordings_[static_cast<size_t>(selectedIndex_)].summary = activeAnalysis_.summary;
                recordings_[static_cast<size_t>(selectedIndex_)].durationSec = activeAudio_.durationSec();
                zoomFit();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_APP_DEVICES_CHANGED: {
            refreshDevices();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_APP_PLAYBACK_ENDED: {
            playheadSec_ = activeAudio_.durationSec();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSEMOVE: {
            const float x = pxToDip(GET_X_LPARAM(lp));
            const float y = pxToDip(GET_Y_LPARAM(lp));

            if (scrubbing_ && !audio_.isRecording()) {
                double t = 0.0;
                if (renderer_.mapXToTime(x, viewStartSec_, viewDurationSec_, t)) {
                    playheadSec_ = std::clamp(t, 0.0, activeAudio_.durationSec());
                    if (audio_.isPlaying()) {
                        audio_.seekPlayback(playheadSec_);
                    }
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            const auto hit = renderer_.hitTest(x, y);
            const bool hoverChanged = (hit.kind != hoveredKind_ || hit.index != hoveredIndex_);
            hoveredKind_ = hit.kind;
            hoveredIndex_ = hit.index;

            bool newHasHover = false;
            double newHoverTime = hoverTimeSec_;
            if (!inSettings_ && !show2dMap_ && !audio_.isRecording() && hit.kind == HitTargetKind::TimelineScrub) {
                if (renderer_.mapXToTime(x, viewStartSec_, viewDurationSec_, newHoverTime)) {
                    newHasHover = true;
                }
            }
            if (hoverChanged || newHasHover != hasHoverTime_ ||
                (newHasHover && std::abs(newHoverTime - hoverTimeSec_) > 0.015)) {
                hasHoverTime_ = newHasHover;
                hoverTimeSec_ = newHoverTime;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            SetFocus(hwnd_);
            const float x = pxToDip(GET_X_LPARAM(lp));
            const float y = pxToDip(GET_Y_LPARAM(lp));
            const auto hit = renderer_.hitTest(x, y);

            switch (hit.kind) {
                case HitTargetKind::ImportFile:
                    doImportFile();
                    break;
                case HitTargetKind::RecordingCard:
                    selectRecording(hit.index);
                    break;
                case HitTargetKind::Title:
                    doRenameRecording(selectedIndex_);
                    break;
                case HitTargetKind::ToggleMap:
                    show2dMap_ = !show2dMap_;
                    settings_.showSummaryScatter = show2dMap_;
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::ExportAudio:
                    doExportAudio();
                    break;
                case HitTargetKind::MoreMenu:
                    showMoreMenu(hit.rect);
                    break;
                case HitTargetKind::SettingsBtn:
                    inSettings_ = true;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::ZoomOut:
                    zoomAround(1.5, viewStartSec_ + viewDurationSec_ * 0.5);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::ZoomFit:
                    zoomFit();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::ZoomIn:
                    zoomAround(1.0 / 1.5, playheadSec_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::TimelineScrub:
                    if (!audio_.isRecording() && !activeAudio_.mono.empty()) {
                        scrubbing_ = true;
                        SetCapture(hwnd_);
                        double t = 0.0;
                        if (renderer_.mapXToTime(x, viewStartSec_, viewDurationSec_, t)) {
                            playheadSec_ = std::clamp(t, 0.0, activeAudio_.durationSec());
                            if (audio_.isPlaying()) audio_.seekPlayback(playheadSec_);
                            InvalidateRect(hwnd_, nullptr, FALSE);
                        }
                    }
                    break;
                case HitTargetKind::MicSelect:
                    showMicMenu(hit.rect);
                    break;
                case HitTargetKind::RecordBtn:
                    toggleRecord();
                    break;
                case HitTargetKind::PauseRecBtn:
                    togglePauseRecording();
                    break;
                case HitTargetKind::PlayBtn:
                    togglePlay();
                    break;
                case HitTargetKind::SkipBackBtn:
                    skipBack();
                    break;
                case HitTargetKind::SpeedBtn:
                    showSpeedMenu(hit.rect);
                    break;
                case HitTargetKind::MarkBtn:
                    addMarkerAtCurrentPos();
                    break;
                case HitTargetKind::MarkMenuBtn:
                    showMarkersMenu(hit.rect);
                    break;
                // Settings controls
                case HitTargetKind::SettingsBack:
                    inSettings_ = false;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingFormat: {
                    const int next = (static_cast<int>(settings_.recordingFormat) + 1) % 3;
                    settings_.recordingFormat = static_cast<audio::AudioFileFormat>(next);
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                }
                case HitTargetKind::SettingQuality:
                    settings_.preferredQuality = (settings_.preferredQuality + 1) % 3;
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingFolder:
                    doChangeStorageFolder();
                    break;
                case HitTargetKind::SettingPitchMinDec:
                    settings_.targets.pitchMinHz = std::max(85.0f, settings_.targets.pitchMinHz - 5.0f);
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingPitchMinInc:
                    settings_.targets.pitchMinHz = std::min(settings_.targets.pitchMaxHz - 15.0f, settings_.targets.pitchMinHz + 5.0f);
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingPitchMaxDec:
                    settings_.targets.pitchMaxHz = std::max(settings_.targets.pitchMinHz + 15.0f, settings_.targets.pitchMaxHz - 5.0f);
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingPitchMaxInc:
                    settings_.targets.pitchMaxHz = std::min(360.0f, settings_.targets.pitchMaxHz + 5.0f);
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingResMinDec:
                    settings_.targets.resonanceMin = std::max(0.10f, settings_.targets.resonanceMin - 0.04f);
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingResMinInc:
                    settings_.targets.resonanceMin = std::min(0.85f, settings_.targets.resonanceMin + 0.04f);
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingWeightMaxDec:
                    settings_.targets.weightMax = std::max(0.20f, settings_.targets.weightMax - 0.04f);
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingWeightMaxInc:
                    settings_.targets.weightMax = std::min(0.85f, settings_.targets.weightMax + 0.04f);
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingPresetFem:
                    settings_.targets = {180.0f, 260.0f, 0.58f, 0.88f, 0.12f, 0.45f};
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingPresetAndro:
                    settings_.targets = {150.0f, 195.0f, 0.44f, 0.68f, 0.28f, 0.58f};
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingThemeSystem:
                    settings_.themeMode = app::ThemeMode::System;
                    app::saveAppSettings(settings_);
                    applyTheme();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingThemeLight:
                    settings_.themeMode = app::ThemeMode::Light;
                    app::saveAppSettings(settings_);
                    applyTheme();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingThemeDark:
                    settings_.themeMode = app::ThemeMode::Dark;
                    app::saveAppSettings(settings_);
                    applyTheme();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingLangEn:
                    settings_.language = app::UiLanguage::English;
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case HitTargetKind::SettingLangPt:
                    settings_.language = app::UiLanguage::Portuguese;
                    app::saveAppSettings(settings_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                default:
                    break;
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (scrubbing_) {
                scrubbing_ = false;
                ReleaseCapture();
            }
            return 0;
        }

        case WM_RBUTTONUP: {
            const float x = pxToDip(GET_X_LPARAM(lp));
            const float y = pxToDip(GET_Y_LPARAM(lp));
            const auto hit = renderer_.hitTest(x, y);
            if (hit.kind == HitTargetKind::RecordingCard) {
                POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                ClientToScreen(hwnd_, &pt);
                showCardContextMenu(hit.index, pt.x, pt.y);
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd_, &pt);
            const float x = pxToDip(pt.x);
            const float y = pxToDip(pt.y);
            const int delta = GET_WHEEL_DELTA_WPARAM(wp);

            const auto sb = renderer_.sidebarListRect();
            if (!inSettings_ && x >= sb.left && x <= sb.right && y >= sb.top && y <= sb.bottom) {
                sidebarScrollY_ = std::clamp(sidebarScrollY_ - static_cast<float>(delta) * 0.4f,
                                             0.0f, renderer_.maxSidebarScroll());
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (!inSettings_ && !show2dMap_ && !audio_.isRecording()) {
                double anchorT = playheadSec_;
                renderer_.mapXToTime(x, viewStartSec_, viewDurationSec_, anchorT);
                if (GetKeyState(VK_SHIFT) & 0x8000) {
                    // Horizontal pan
                    viewStartSec_ -= (static_cast<double>(delta) / 120.0) * viewDurationSec_ * 0.15;
                    clampViewport();
                } else {
                    // Zoom around cursor
                    zoomAround(delta > 0 ? 0.8 : 1.25, anchorT);
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_KEYDOWN: {
            if (wp == VK_ESCAPE && inSettings_) {
                inSettings_ = false;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (inSettings_) return 0;

            if (wp == VK_SPACE) {
                togglePlay();
                return 0;
            }
            if (wp == 'R') {
                toggleRecord();
                return 0;
            }
            if (wp == 'P' && audio_.isRecording()) {
                togglePauseRecording();
                return 0;
            }
            if (wp == 'M') {
                addMarkerAtCurrentPos();
                return 0;
            }
            if (wp == VK_LEFT && !audio_.isRecording()) {
                playheadSec_ = std::max(0.0, (audio_.isPlaying() ? audio_.playbackTimeSec() : playheadSec_) - 2.0);
                if (audio_.isPlaying()) audio_.seekPlayback(playheadSec_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (wp == VK_RIGHT && !audio_.isRecording()) {
                playheadSec_ = std::min(activeAudio_.durationSec(),
                                        (audio_.isPlaying() ? audio_.playbackTimeSec() : playheadSec_) + 2.0);
                if (audio_.isPlaying()) audio_.seekPlayback(playheadSec_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            break;
        }

        case WM_DESTROY: {
            KillTimer(hwnd_, kAnimTimerId);
            joinAnalysisThread();
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace fem::ui
