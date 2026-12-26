#include "ui/d2d_renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fem::ui {

namespace {

constexpr float kSidebarWidth = 268.0f;
constexpr float kTransportHeight = 76.0f;

bool ptInRect(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

std::wstring utf8ToWideSimple(const std::string& s) {
    std::wstring out;
    out.reserve(s.size());
    for (char c : s) out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
    return out;
}

// Finds nearest frame to timeSec via binary search
const dsp::AnalysisFrame* findNearestFrame(const std::vector<dsp::AnalysisFrame>* frames, double timeSec) {
    if (!frames || frames->empty()) return nullptr;
    auto it = std::lower_bound(
        frames->begin(), frames->end(), timeSec,
        [](const dsp::AnalysisFrame& fr, double t) { return fr.timeSec < t; });
    if (it == frames->end()) return &frames->back();
    if (it == frames->begin()) return &frames->front();
    const auto prev = std::prev(it);
    return (std::abs(prev->timeSec - timeSec) <= std::abs(it->timeSec - timeSec)) ? &(*prev) : &(*it);
}

// Color ramp for Pitch Hz on the 2D scatter plot (blue-indigo -> violet -> magenta)
D2D1_COLOR_F pitchToScatterColor(float hz, float targetMin, float targetMax, bool isDark) {
    const float t = std::clamp((hz - 100.0f) / 200.0f, 0.0f, 1.0f);
    if (hz >= targetMin && hz <= targetMax) {
        return isDark ? D2D1::ColorF(0.68f, 0.52f, 1.0f, 0.72f) : D2D1::ColorF(0.45f, 0.24f, 0.95f, 0.65f);
    }
    const float r = 0.20f + 0.75f * t;
    const float g = 0.42f - 0.15f * std::abs(t - 0.5f);
    const float b = 0.92f - 0.35f * t;
    return D2D1::ColorF(r, g, b, isDark ? 0.55f : 0.48f);
}

}  // namespace

std::wstring formatTimeShort(double sec) {
    if (sec < 0.0) sec = 0.0;
    const int totalSec = static_cast<int>(std::floor(sec + 0.5));
    const int mins = totalSec / 60;
    const int secs = totalSec % 60;
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%d:%02d", mins, secs);
    return buf;
}

std::wstring formatTimePrecise(double sec) {
    if (sec < 0.0) sec = 0.0;
    const int totalCs = static_cast<int>(std::floor(sec * 100.0));
    const int cs = totalCs % 100;
    const int totalSec = totalCs / 100;
    const int s = totalSec % 60;
    const int m = (totalSec / 60) % 60;
    const int h = totalSec / 3600;
    wchar_t buf[40];
    std::swprintf(buf, 40, L"%02d:%02d:%02d.%02d", h, m, s, cs);
    return buf;
}

bool D2DRenderer::initialize(HWND hwnd) {
    hwnd_ = hwnd;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.GetAddressOf()))) {
        return false;
    }
    if (FAILED(DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf())))) {
        return false;
    }

    D2D1_STROKE_STYLE_PROPERTIES dashProps = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
        D2D1_LINE_JOIN_MITER, 10.0f, D2D1_DASH_STYLE_DASH, 0.0f);
    factory_->CreateStrokeStyle(dashProps, nullptr, 0, &dashedStroke_);

    auto makeFmt = [&](const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight,
                       DWRITE_TEXT_ALIGNMENT align, Microsoft::WRL::ComPtr<IDWriteTextFormat>& out) {
        dwrite_->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                  DWRITE_FONT_STRETCH_NORMAL, size, L"", &out);
        if (out) {
            out->SetTextAlignment(align);
            out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsis;
            dwrite_->CreateEllipsisTrimmingSign(out.Get(), &ellipsis);
            out->SetTrimming(&trim, ellipsis.Get());
        }
    };

    makeFmt(L"Segoe UI", 22.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, fmtTitle_);
    makeFmt(L"Segoe UI", 15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, fmtHeading_);
    makeFmt(L"Segoe UI", 13.0f, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_LEADING, fmtBody_);
    makeFmt(L"Segoe UI", 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, fmtBodyBold_);
    makeFmt(L"Segoe UI", 11.5f, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_LEADING, fmtSmall_);
    makeFmt(L"Segoe UI", 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, fmtSmallCenter_);
    makeFmt(L"Segoe UI", 11.5f, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_TRAILING, fmtSmallRight_);
    makeFmt(L"Segoe UI", 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, fmtCenter_);
    makeFmt(L"Consolas", 14.5f, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_CENTER, fmtMono_);

    return ensureDeviceResources();
}

bool D2DRenderer::ensureDeviceResources() {
    if (rt_) return true;
    if (!hwnd_ || !factory_) return false;

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const UINT w = std::max<UINT>(1, static_cast<UINT>(rc.right - rc.left));
    const UINT h = std::max<UINT>(1, static_cast<UINT>(rc.bottom - rc.top));

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties();
    rtProps.dpiX = dpi_;
    rtProps.dpiY = dpi_;
    D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(w, h));
    if (FAILED(factory_->CreateHwndRenderTarget(rtProps, hwndProps, &rt_))) {
        return false;
    }
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    rt_->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), &brush_);

    widthDip_ = static_cast<float>(w) * 96.0f / dpi_;
    heightDip_ = static_cast<float>(h) * 96.0f / dpi_;
    return true;
}

void D2DRenderer::resize(UINT widthPx, UINT heightPx, float dpi) {
    dpi_ = std::max(96.0f, dpi);
    widthDip_ = static_cast<float>(std::max<UINT>(1, widthPx)) * 96.0f / dpi_;
    heightDip_ = static_cast<float>(std::max<UINT>(1, heightPx)) * 96.0f / dpi_;
    if (rt_) {
        rt_->SetDpi(dpi_, dpi_);
        rt_->Resize(D2D1::SizeU(std::max<UINT>(1, widthPx), std::max<UINT>(1, heightPx)));
    }
}

void D2DRenderer::discardDeviceResources() {
    brush_.Reset();
    rt_.Reset();
}

void D2DRenderer::addHit(HitTargetKind kind, const D2D1_RECT_F& rect, int index) {
    hits_.push_back({kind, rect, index});
}

HitRegion D2DRenderer::hitTest(float xDip, float yDip) const {
    // Search in reverse so top-most controls win over background regions
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
        if (ptInRect(it->rect, xDip, yDip)) {
            return *it;
        }
    }
    return {};
}

bool D2DRenderer::mapXToTime(float xDip, double viewStartSec, double viewDurationSec, double& outTimeSec) const {
    const float plotW = timelinePlotRect_.right - timelinePlotRect_.left;
    if (plotW <= 1.0f) return false;
    const double frac = std::clamp(
        static_cast<double>(xDip - timelinePlotRect_.left) / static_cast<double>(plotW), 0.0, 1.0);
    outTimeSec = viewStartSec + frac * viewDurationSec;
    return true;
}

void D2DRenderer::drawRoundedButton(
    const D2D1_RECT_F& r,
    const wchar_t* label,
    const ThemePalette& pal,
    bool hovered,
    bool active,
    float radius,
    IDWriteTextFormat* fmt) {
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, radius, radius);
    brush_->SetColor(active ? pal.pitchBand : (hovered ? pal.buttonHoverBg : pal.buttonBg));
    rt_->FillRoundedRectangle(rr, brush_.Get());

    brush_->SetColor(active ? pal.pitchLine : pal.buttonBorder);
    rt_->DrawRoundedRectangle(rr, brush_.Get(), active ? 1.4f : 1.0f);

    if (label && *label) {
        brush_->SetColor(active ? pal.pitchLine : pal.textPrimary);
        rt_->DrawText(label, static_cast<UINT32>(wcslen(label)),
                      fmt ? fmt : fmtCenter_.Get(), r, brush_.Get());
    }
}

void D2DRenderer::render(const UiRenderState& state) {
    if (!ensureDeviceResources() || !state.settings) return;

    hits_.clear();
    const ThemePalette pal = makeThemePalette(state.settings->themeMode);
    const UiStrings& str = getUiStrings(state.settings->language);

    rt_->BeginDraw();
    rt_->Clear(pal.canvasBg);

    if (state.inSettings) {
        drawSettingsPage(state, pal, str);
    } else {
        const bool showSidebar = (widthDip_ >= 640.0f);
        const float mainX = showSidebar ? kSidebarWidth : 0.0f;
        const float mainW = std::max(200.0f, widthDip_ - mainX);
        const float mainH = std::max(180.0f, heightDip_ - kTransportHeight);

        if (showSidebar) {
            drawSidebar(state, pal, str);
        }

        drawMainHeader(state, pal, str, mainX, mainW);
        drawInspectorBar(state, pal, str, mainX, mainW);

        const float graphY = 128.0f;
        const float graphH = std::max(120.0f, mainH - graphY - 8.0f);
        if (state.show2dMap) {
            draw2dVoiceMap(state, pal, str, mainX, graphY, mainW, graphH);
        } else {
            drawTimelineGraphs(state, pal, str, mainX, graphY, mainW, graphH);
        }

        drawTransportBar(state, pal, str);
    }

    const HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        discardDeviceResources();
    }
}

void D2DRenderer::drawSidebar(const UiRenderState& state, const ThemePalette& pal, const UiStrings& str) {
    const float h = std::max(100.0f, heightDip_ - kTransportHeight);
    brush_->SetColor(pal.sidebarBg);
    rt_->FillRectangle(D2D1::RectF(0.0f, 0.0f, kSidebarWidth, h), brush_.Get());

    // Vertical divider on right edge of sidebar
    brush_->SetColor(pal.divider);
    rt_->DrawLine(D2D1::Point2F(kSidebarWidth - 0.5f, 0.0f),
                  D2D1::Point2F(kSidebarWidth - 0.5f, h), brush_.Get(), 1.0f);

    // "+ Import file" button matching Windows 11 Sound Recorder
    const D2D1_RECT_F importRect = D2D1::RectF(14.0f, 14.0f, 174.0f, 46.0f);
    const bool importHover = (state.hoveredKind == HitTargetKind::ImportFile);
    drawRoundedButton(importRect, str.importFile, pal, importHover, false, 6.0f, fmtCenter_.Get());
    addHit(HitTargetKind::ImportFile, importRect);

    // Scrollable card list
    sidebarListRect_ = D2D1::RectF(0.0f, 58.0f, kSidebarWidth - 1.0f, h);
    rt_->PushAxisAlignedClip(sidebarListRect_, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    const float cardH = 68.0f;
    const float cardGap = 8.0f;
    const size_t count = state.recordings ? state.recordings->size() : 0;
    const float totalContentH = static_cast<float>(count) * (cardH + cardGap) + 12.0f;
    const float listH = sidebarListRect_.bottom - sidebarListRect_.top;
    maxSidebarScroll_ = std::max(0.0f, totalContentH - listH);

    if (state.recordings) {
        for (size_t i = 0; i < count; ++i) {
            const auto& rec = (*state.recordings)[i];
            const float top = sidebarListRect_.top + 4.0f + static_cast<float>(i) * (cardH + cardGap) - state.sidebarScrollY;
            const float bottom = top + cardH;
            if (bottom < sidebarListRect_.top || top > sidebarListRect_.bottom) continue;

            const D2D1_RECT_F cardRect = D2D1::RectF(12.0f, top, kSidebarWidth - 14.0f, bottom);
            const bool selected = (static_cast<int>(i) == state.selectedIndex);
            const bool hovered = (state.hoveredKind == HitTargetKind::RecordingCard &&
                                  state.hoveredIndex == static_cast<int>(i));

            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(cardRect, 8.0f, 8.0f);
            brush_->SetColor(selected ? pal.cardSelectedBg : (hovered ? pal.cardHoverBg : pal.cardBg));
            rt_->FillRoundedRectangle(rr, brush_.Get());

            brush_->SetColor(selected ? pal.border : pal.divider);
            rt_->DrawRoundedRectangle(rr, brush_.Get(), selected ? 1.2f : 0.8f);

            // Red left accent pill on active recording (exact Windows 11 Sound Recorder detail)
            if (selected) {
                D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(
                    D2D1::RectF(cardRect.left + 1.0f, cardRect.top + 10.0f,
                                cardRect.left + 4.5f, cardRect.bottom - 10.0f),
                    2.0f, 2.0f);
                brush_->SetColor(pal.accentRed);
                rt_->FillRoundedRectangle(pill, brush_.Get());
            }

            // Title
            brush_->SetColor(pal.textPrimary);
            rt_->DrawText(rec.title.c_str(), static_cast<UINT32>(rec.title.size()),
                          fmtBodyBold_.Get(),
                          D2D1::RectF(cardRect.left + 14.0f, cardRect.top + 6.0f, cardRect.right - 12.0f, cardRect.top + 26.0f),
                          brush_.Get());

            // Date/time + duration row
            brush_->SetColor(pal.textSecondary);
            rt_->DrawText(rec.createdDisplay.c_str(), static_cast<UINT32>(rec.createdDisplay.size()),
                          fmtSmall_.Get(),
                          D2D1::RectF(cardRect.left + 14.0f, cardRect.top + 26.0f, cardRect.right - 56.0f, cardRect.top + 44.0f),
                          brush_.Get());

            const std::wstring durStr = formatTimeShort(rec.durationSec);
            rt_->DrawText(durStr.c_str(), static_cast<UINT32>(durStr.size()),
                          fmtSmallRight_.Get(),
                          D2D1::RectF(cardRect.right - 56.0f, cardRect.top + 26.0f, cardRect.right - 12.0f, cardRect.top + 44.0f),
                          brush_.Get());

            // Compact voice summary pill row when analyzed
            if (rec.hasSummary && rec.summary.voicedFrameCount > 0) {
                wchar_t badge[96];
                const int resPct = static_cast<int>(std::lround(rec.summary.medianResonance * 100.0f));
                const int lightPct = static_cast<int>(std::lround((1.0f - rec.summary.medianWeight) * 100.0f));
                std::swprintf(badge, 96, L"%.0f Hz  \u00b7  Res %d%%  \u00b7  Light %d%%",
                              rec.summary.medianPitchHz, resPct, lightPct);
                brush_->SetColor(pal.pitchLine);
                rt_->DrawText(badge, static_cast<UINT32>(wcslen(badge)),
                              fmtSmall_.Get(),
                              D2D1::RectF(cardRect.left + 14.0f, cardRect.top + 44.0f, cardRect.right - 12.0f, cardRect.bottom - 4.0f),
                              brush_.Get());
            }

            // Clamp hit rect to visible scroll area
            D2D1_RECT_F visRect = cardRect;
            visRect.top = std::max(visRect.top, sidebarListRect_.top);
            visRect.bottom = std::min(visRect.bottom, sidebarListRect_.bottom);
            if (visRect.bottom > visRect.top) {
                addHit(HitTargetKind::RecordingCard, visRect, static_cast<int>(i));
            }
        }
    }

    rt_->PopAxisAlignedClip();
}

void D2DRenderer::drawMainHeader(
    const UiRenderState& state,
    const ThemePalette& pal,
    const UiStrings& str,
    float x0,
    float w) {
    const float pad = 22.0f;
    const float rightEdge = x0 + w - pad;

    // Action buttons on right: [2D Map / Timeline] [Export] [Settings] [...]
    const D2D1_RECT_F moreRect = D2D1::RectF(rightEdge - 34.0f, 14.0f, rightEdge, 44.0f);
    const D2D1_RECT_F settingsRect = D2D1::RectF(moreRect.left - 42.0f, 14.0f, moreRect.left - 8.0f, 44.0f);
    const D2D1_RECT_F exportRect = D2D1::RectF(settingsRect.left - 78.0f, 14.0f, settingsRect.left - 8.0f, 44.0f);
    const D2D1_RECT_F mapRect = D2D1::RectF(exportRect.left - 88.0f, 14.0f, exportRect.left - 8.0f, 44.0f);

    drawRoundedButton(moreRect, L"\u22ef", pal, state.hoveredKind == HitTargetKind::MoreMenu);
    addHit(HitTargetKind::MoreMenu, moreRect);

    drawRoundedButton(settingsRect, L"\u2699", pal, state.hoveredKind == HitTargetKind::SettingsBtn);
    addHit(HitTargetKind::SettingsBtn, settingsRect);

    drawRoundedButton(exportRect, str.exportAudio, pal, state.hoveredKind == HitTargetKind::ExportAudio);
    addHit(HitTargetKind::ExportAudio, exportRect);

    drawRoundedButton(mapRect, state.show2dMap ? str.timeline : str.map2d, pal,
                      state.hoveredKind == HitTargetKind::ToggleMap, state.show2dMap);
    addHit(HitTargetKind::ToggleMap, mapRect);

    // Title
    std::wstring title = state.activeTitle;
    if (state.isRecording) {
        title = state.isRecordingPaused ? str.paused : str.liveRecording;
    } else if (title.empty()) {
        title = str.appTitle;
    }

    const D2D1_RECT_F titleRect = D2D1::RectF(x0 + pad, 10.0f, mapRect.left - 12.0f, 48.0f);
    brush_->SetColor(state.isRecording ? pal.accentRed : pal.textPrimary);
    rt_->DrawText(title.c_str(), static_cast<UINT32>(title.size()), fmtTitle_.Get(), titleRect, brush_.Get());
    if (!state.isRecording && state.selectedIndex >= 0) {
        addHit(HitTargetKind::Title, titleRect);
    }
}

void D2DRenderer::drawInspectorBar(
    const UiRenderState& state,
    const ThemePalette& pal,
    const UiStrings& str,
    float x0,
    float w) {
    const float pad = 22.0f;
    const float barW = std::max(200.0f, w - 2.0f * pad);
    const float gap = 10.0f;
    const float cardW = (barW - 3.0f * gap) / 4.0f;
    const float top = 56.0f;
    const float bottom = 118.0f;

    // Pick values to display: hovered frame > active recording latest voiced frame > recording median summary
    const dsp::AnalysisFrame* inspectFrame = nullptr;
    if (state.hasHoverTime && state.frames && !state.frames->empty()) {
        inspectFrame = findNearestFrame(state.frames, state.hoverTimeSec);
    } else if ((state.isRecording || state.isPlaying) && state.frames && !state.frames->empty()) {
        const double t = state.isRecording ? state.frames->back().timeSec : state.playheadSec;
        inspectFrame = findNearestFrame(state.frames, t);
        // If live/playhead frame is unvoiced, walk back slightly (~200 ms) to keep readout readable
        if (inspectFrame && !inspectFrame->voiced && state.isRecording) {
            for (int back = 1; back <= 20 && back < static_cast<int>(state.frames->size()); ++back) {
                const auto& cand = (*state.frames)[state.frames->size() - 1 - static_cast<size_t>(back)];
                if (cand.voiced) {
                    inspectFrame = &cand;
                    break;
                }
            }
        }
    }

    bool hasValues = false;
    float pitchHz = 0.0f, resIdx = 0.5f, f1 = 0.0f, f2 = 0.0f, f3 = 0.0f;
    float weight = 0.5f, h1h2 = 0.0f, tilt = -12.0f, hnr = 0.0f;
    float pitchSpreadSt = 0.0f;

    if (inspectFrame && inspectFrame->voiced) {
        hasValues = true;
        pitchHz = inspectFrame->pitchHz;
        resIdx = inspectFrame->resonanceIndex;
        f1 = inspectFrame->f1Hz;
        f2 = inspectFrame->f2Hz;
        f3 = inspectFrame->f3Hz;
        weight = inspectFrame->vocalWeight;
        h1h2 = inspectFrame->h1MinusH2Db;
        tilt = inspectFrame->spectralTiltDbPerOct;
        hnr = inspectFrame->hnrDb;
    } else if (state.summary && state.summary->voicedFrameCount > 0) {
        hasValues = true;
        pitchHz = state.summary->medianPitchHz;
        pitchSpreadSt = state.summary->pitchRangeSemitones;
        resIdx = state.summary->medianResonance;
        f1 = state.summary->medianF1Hz;
        f2 = state.summary->medianF2Hz;
        f3 = state.summary->medianF3Hz;
        weight = state.summary->medianWeight;
        h1h2 = state.summary->medianH1H2Db;
        tilt = state.summary->medianTiltDbPerOct;
        hnr = state.summary->medianHnrDb;
    }

    auto drawMetricCard = [&](int idx, const wchar_t* label, const std::wstring& bigVal,
                              const std::wstring& subVal, D2D1_COLOR_F accent, bool inTarget) {
        const float left = x0 + pad + static_cast<float>(idx) * (cardW + gap);
        const D2D1_RECT_F r = D2D1::RectF(left, top, left + cardW, bottom);
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, 8.0f, 8.0f);

        brush_->SetColor(pal.cardBg);
        rt_->FillRoundedRectangle(rr, brush_.Get());
        brush_->SetColor(pal.border);
        rt_->DrawRoundedRectangle(rr, brush_.Get(), 1.0f);

        // Top color accent strip
        brush_->SetColor(accent);
        rt_->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(r.left + 10.0f, r.top + 1.0f, r.left + 44.0f, r.top + 4.0f), 1.5f, 1.5f),
            brush_.Get());

        // Label
        brush_->SetColor(pal.textSecondary);
        rt_->DrawText(label, static_cast<UINT32>(wcslen(label)), fmtSmall_.Get(),
                      D2D1::RectF(r.left + 10.0f, r.top + 6.0f, r.right - 18.0f, r.top + 22.0f), brush_.Get());

        // Small green/amber target indicator dot in top-right
        if (hasValues) {
            brush_->SetColor(inTarget ? D2D1::ColorF(0.16f, 0.72f, 0.42f, 1.0f) : pal.textMuted);
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(r.right - 12.0f, r.top + 14.0f), 4.0f, 4.0f), brush_.Get());
        }

        // Main value
        brush_->SetColor(pal.textPrimary);
        rt_->DrawText(bigVal.c_str(), static_cast<UINT32>(bigVal.size()), fmtHeading_.Get(),
                      D2D1::RectF(r.left + 10.0f, r.top + 21.0f, r.right - 8.0f, r.top + 42.0f), brush_.Get());

        // Sub detail
        brush_->SetColor(pal.textMuted);
        rt_->DrawText(subVal.c_str(), static_cast<UINT32>(subVal.size()), fmtSmall_.Get(),
                      D2D1::RectF(r.left + 10.0f, r.top + 41.0f, r.right - 8.0f, r.bottom - 4.0f), brush_.Get());
    };

    const auto& targets = state.settings->targets;

    std::wstring pitchMain = L"--";
    std::wstring pitchSub = L"";
    bool pitchOk = false;
    if (hasValues) {
        const auto note = utf8ToWideSimple(dsp::hzToNoteName(pitchHz));
        wchar_t buf[64];
        std::swprintf(buf, 64, L"%.0f Hz (%s)", pitchHz, note.c_str());
        pitchMain = buf;
        if (pitchSpreadSt > 0.1f) {
            std::swprintf(buf, 64, L"Range %.1f st  \u00b7  %.0f-%.0f", pitchSpreadSt, targets.pitchMinHz, targets.pitchMaxHz);
        } else {
            std::swprintf(buf, 64, L"%s %.0f-%.0f Hz", str.targetZone, targets.pitchMinHz, targets.pitchMaxHz);
        }
        pitchSub = buf;
        pitchOk = (pitchHz >= targets.pitchMinHz && pitchHz <= targets.pitchMaxHz);
    }

    std::wstring resMain = L"--";
    std::wstring resSub = L"";
    bool resOk = false;
    if (hasValues) {
        const int pct = static_cast<int>(std::lround(resIdx * 100.0f));
        wchar_t buf[80];
        const wchar_t* desc = (resIdx >= 0.60f) ? str.bright : ((resIdx <= 0.40f) ? str.dark : L"Balanced");
        std::swprintf(buf, 80, L"%d%% %s", pct, desc);
        resMain = buf;
        std::swprintf(buf, 80, L"F1 %.0f \u00b7 F2 %.0f \u00b7 F3 %.0f", f1, f2, f3);
        resSub = buf;
        resOk = (resIdx >= targets.resonanceMin && resIdx <= targets.resonanceMax);
    }

    std::wstring weightMain = L"--";
    std::wstring weightSub = L"";
    bool weightOk = false;
    if (hasValues) {
        const int lightPct = static_cast<int>(std::lround((1.0f - weight) * 100.0f));
        wchar_t buf[80];
        const wchar_t* desc = (weight <= 0.42f) ? str.light : ((weight >= 0.62f) ? str.heavy : L"Medium");
        std::swprintf(buf, 80, L"%d%% %s", lightPct, desc);
        weightMain = buf;
        std::swprintf(buf, 80, L"H1-H2 %+.1f dB \u00b7 %.1f dB/oct", h1h2, tilt);
        weightSub = buf;
        weightOk = (weight >= targets.weightMin && weight <= targets.weightMax);
    }

    std::wstring hnrMain = L"--";
    std::wstring hnrSub = L"";
    bool hnrOk = false;
    if (hasValues) {
        wchar_t buf[64];
        std::swprintf(buf, 64, L"%.1f dB", hnr);
        hnrMain = buf;
        hnrSub = (hnr < 6.0f) ? str.breathy : L"Clear phonation";
        hnrOk = (hnr >= 7.0f);
    }

    drawMetricCard(0, str.lanePitch, pitchMain, pitchSub, pal.pitchLine, pitchOk);
    drawMetricCard(1, str.laneResonance, resMain, resSub, pal.resonanceLine, resOk);
    drawMetricCard(2, str.laneWeight, weightMain, weightSub, pal.weightLine, weightOk);
    drawMetricCard(3, str.clarity, hnrMain, hnrSub, (hasValues && hnr < 6.0f) ? pal.breathyWarn : pal.textSecondary, hnrOk);
}

void D2DRenderer::drawTimelineGraphs(
    const UiRenderState& state,
    const ThemePalette& pal,
    const UiStrings& str,
    float x0,
    float y0,
    float w,
    float h) {
    const float padLeft = 22.0f;
    const float padRight = 22.0f;
    const float labelColW = 84.0f;
    const float rulerH = 28.0f;

    const float plotLeft = x0 + padLeft + labelColW;
    const float plotRight = x0 + w - padRight;
    const float plotW = std::max(60.0f, plotRight - plotLeft);
    const float lanesTop = y0 + rulerH;
    const float lanesBottom = y0 + h;
    const float lanesH = std::max(80.0f, lanesBottom - lanesTop);

    timelinePlotRect_ = D2D1::RectF(plotLeft, y0, plotRight, lanesBottom);

    // Zoom buttons in top-left label margin above lanes (with clean clearance from ruler)
    const float zbY = y0 + 2.0f;
    const D2D1_RECT_F zOutR = D2D1::RectF(x0 + padLeft, zbY, x0 + padLeft + 21.0f, zbY + 22.0f);
    const D2D1_RECT_F zFitR = D2D1::RectF(zOutR.right + 3.0f, zbY, zOutR.right + 29.0f, zbY + 22.0f);
    const D2D1_RECT_F zInR = D2D1::RectF(zFitR.right + 3.0f, zbY, zFitR.right + 24.0f, zbY + 22.0f);

    drawRoundedButton(zOutR, L"-", pal, state.hoveredKind == HitTargetKind::ZoomOut, false, 4.0f, fmtSmallCenter_.Get());
    drawRoundedButton(zFitR, str.fit, pal, state.hoveredKind == HitTargetKind::ZoomFit, false, 4.0f, fmtSmallCenter_.Get());
    drawRoundedButton(zInR, L"+", pal, state.hoveredKind == HitTargetKind::ZoomIn, false, 4.0f, fmtSmallCenter_.Get());

    const double viewStart = std::max(0.0, state.viewStartSec);
    const double viewDur = std::max(0.5, state.viewDurationSec);
    auto timeToX = [&](double t) -> float {
        return plotLeft + static_cast<float>((t - viewStart) / viewDur) * plotW;
    };

    // Timeline ruler ticks (clean human-friendly step)
    const double rawStep = viewDur / std::max(2.0, static_cast<double>(plotW) / 100.0);
    const double steps[] = {0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0};
    double tickStep = 60.0;
    for (double s : steps) {
        if (s >= rawStep) {
            tickStep = s;
            break;
        }
    }

    const double firstTick = std::ceil(viewStart / tickStep) * tickStep;
    for (double t = firstTick; t <= viewStart + viewDur + 1e-6; t += tickStep) {
        const float tx = timeToX(t);
        if (tx < plotLeft - 2.0f || tx > plotRight + 2.0f) continue;

        brush_->SetColor(pal.gridLine);
        rt_->DrawLine(D2D1::Point2F(tx, lanesTop), D2D1::Point2F(tx, lanesBottom), brush_.Get(), 1.0f);

        brush_->SetColor(pal.textMuted);
        rt_->DrawLine(D2D1::Point2F(tx, lanesTop - 6.0f), D2D1::Point2F(tx, lanesTop), brush_.Get(), 1.0f);

        wchar_t tBuf[32];
        const int mins = static_cast<int>(t) / 60;
        const double remSec = t - static_cast<double>(mins * 60);
        std::swprintf(tBuf, 32, L"%02d:%05.2f", mins, remSec);
        const float lblLeft = std::max(plotLeft, tx - 22.0f);
        rt_->DrawText(tBuf, static_cast<UINT32>(wcslen(tBuf)), fmtSmall_.Get(),
                      D2D1::RectF(lblLeft, y0, lblLeft + 62.0f, y0 + 18.0f), brush_.Get());
    }

    // Divider below ruler
    brush_->SetColor(pal.divider);
    rt_->DrawLine(D2D1::Point2F(plotLeft, lanesTop), D2D1::Point2F(plotRight, lanesTop), brush_.Get(), 1.0f);

    // Split vertical space into 4 synchronized lanes
    const float laneGap = 6.0f;
    const float usableH = lanesH - 3.0f * laneGap;
    const float hWave = usableH * 0.12f;
    const float hPitch = usableH * 0.32f;
    const float hRes = usableH * 0.28f;
    const float hWeight = usableH * 0.28f;

    const D2D1_RECT_F rWave = D2D1::RectF(plotLeft, lanesTop, plotRight, lanesTop + hWave);
    const D2D1_RECT_F rPitch = D2D1::RectF(plotLeft, rWave.bottom + laneGap, plotRight, rWave.bottom + laneGap + hPitch);
    const D2D1_RECT_F rRes = D2D1::RectF(plotLeft, rPitch.bottom + laneGap, plotRight, rPitch.bottom + laneGap + hRes);
    const D2D1_RECT_F rWeight = D2D1::RectF(plotLeft, rRes.bottom + laneGap, plotRight, rRes.bottom + laneGap + hWeight);

    auto drawLaneFrame = [&](const D2D1_RECT_F& r, const wchar_t* title, const wchar_t* topAxis,
                             const wchar_t* botAxis, D2D1_COLOR_F accent) {
        brush_->SetColor(pal.cardBg);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(r, 6.0f, 6.0f), brush_.Get());
        brush_->SetColor(pal.divider);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(r, 6.0f, 6.0f), brush_.Get(), 1.0f);

        // Left lane title & axis annotations
        brush_->SetColor(accent);
        rt_->DrawText(title, static_cast<UINT32>(wcslen(title)), fmtSmall_.Get(),
                      D2D1::RectF(x0 + padLeft, r.top + 2.0f, plotLeft - 6.0f, r.top + 20.0f), brush_.Get());

        brush_->SetColor(pal.textMuted);
        if (topAxis) {
            rt_->DrawText(topAxis, static_cast<UINT32>(wcslen(topAxis)), fmtSmallRight_.Get(),
                          D2D1::RectF(x0 + padLeft, r.top + 16.0f, plotLeft - 8.0f, r.top + 32.0f), brush_.Get());
        }
        if (botAxis) {
            rt_->DrawText(botAxis, static_cast<UINT32>(wcslen(botAxis)), fmtSmallRight_.Get(),
                          D2D1::RectF(x0 + padLeft, r.bottom - 18.0f, plotLeft - 8.0f, r.bottom - 2.0f), brush_.Get());
        }
    };

    drawLaneFrame(rWave, str.laneAmplitude, nullptr, nullptr, pal.textSecondary);
    drawLaneFrame(rPitch, str.lanePitch, L"360 Hz", L"75 Hz", pal.pitchLine);
    drawLaneFrame(rRes, str.laneResonance, str.bright, str.dark, pal.resonanceLine);
    drawLaneFrame(rWeight, str.laneWeight, str.light, str.heavy, pal.weightLine);

    const auto& targets = state.settings->targets;

    // Pitch helper: logarithmic mapping [75 Hz .. 360 Hz]
    const float logMinPitch = std::log2(75.0f);
    const float logMaxPitch = std::log2(360.0f);
    auto pitchToY = [&](float hz) -> float {
        const float clamped = std::clamp(hz, 75.0f, 360.0f);
        const float norm = (std::log2(clamped) - logMinPitch) / (logMaxPitch - logMinPitch);
        return rPitch.bottom - 4.0f - norm * (rPitch.bottom - rPitch.top - 8.0f);
    };
    auto resToY = [&](float res) -> float {
        const float norm = std::clamp(res, 0.0f, 1.0f);
        return rRes.bottom - 4.0f - norm * (rRes.bottom - rRes.top - 8.0f);
    };
    // Vocal weight: Light (0.0) at top, Heavy (1.0) at bottom so all 3 feminine goals move UP
    auto weightToY = [&](float wVal) -> float {
        const float lightness = 1.0f - std::clamp(wVal, 0.0f, 1.0f);
        return rWeight.bottom - 4.0f - lightness * (rWeight.bottom - rWeight.top - 8.0f);
    };

    // Draw target zones & guide lines inside each lane
    rt_->PushAxisAlignedClip(D2D1::RectF(plotLeft, lanesTop, plotRight, lanesBottom), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    // Pitch target band + Hz guides
    brush_->SetColor(pal.pitchBand);
    rt_->FillRectangle(D2D1::RectF(plotLeft, pitchToY(targets.pitchMaxHz), plotRight, pitchToY(targets.pitchMinHz)), brush_.Get());
    const float pitchGuides[] = {100.0f, 150.0f, 200.0f, 250.0f, 300.0f};
    for (float gHz : pitchGuides) {
        const float gy = pitchToY(gHz);
        brush_->SetColor(pal.gridLine);
        rt_->DrawLine(D2D1::Point2F(plotLeft, gy), D2D1::Point2F(plotRight, gy), brush_.Get(), 1.0f, dashedStroke_.Get());
        wchar_t gBuf[16];
        std::swprintf(gBuf, 16, L"%.0f", gHz);
        brush_->SetColor(pal.textMuted);
        rt_->DrawText(gBuf, static_cast<UINT32>(wcslen(gBuf)), fmtSmall_.Get(),
                      D2D1::RectF(plotLeft + 4.0f, gy - 12.0f, plotLeft + 34.0f, gy + 2.0f), brush_.Get());
    }

    // Resonance target band + midline
    brush_->SetColor(pal.resonanceBand);
    rt_->FillRectangle(D2D1::RectF(plotLeft, resToY(targets.resonanceMax), plotRight, resToY(targets.resonanceMin)), brush_.Get());
    brush_->SetColor(pal.gridLine);
    rt_->DrawLine(D2D1::Point2F(plotLeft, resToY(0.5f)), D2D1::Point2F(plotRight, resToY(0.5f)), brush_.Get(), 1.0f, dashedStroke_.Get());

    // Vocal weight target band (lightness) + midline
    brush_->SetColor(pal.weightBand);
    rt_->FillRectangle(D2D1::RectF(plotLeft, weightToY(targets.weightMin), plotRight, weightToY(targets.weightMax)), brush_.Get());
    brush_->SetColor(pal.gridLine);
    rt_->DrawLine(D2D1::Point2F(plotLeft, weightToY(0.5f)), D2D1::Point2F(plotRight, weightToY(0.5f)), brush_.Get(), 1.0f, dashedStroke_.Get());

    // Waveform center dotted line
    const float waveMidY = 0.5f * (rWave.top + rWave.bottom);
    brush_->SetColor(pal.gridLine);
    rt_->DrawLine(D2D1::Point2F(plotLeft, waveMidY), D2D1::Point2F(plotRight, waveMidY), brush_.Get(), 1.0f, dashedStroke_.Get());

    // Render analysis data if available
    if (state.frames && !state.frames->empty()) {
        const auto& frames = *state.frames;

        // 1. Waveform symmetric bars (classic Windows 11 Sound Recorder feel)
        brush_->SetColor(pal.waveformBar);
        const float waveHalfH = std::max(4.0f, (rWave.bottom - rWave.top) * 0.44f);
        const float barSpacing = 4.0f;
        const int numBars = static_cast<int>(plotW / barSpacing);
        for (int b = 0; b < numBars; ++b) {
            const double t0 = viewStart + (static_cast<double>(b) / numBars) * viewDur;
            const double t1 = viewStart + (static_cast<double>(b + 1) / numBars) * viewDur;
            auto it = std::lower_bound(frames.begin(), frames.end(), t0,
                                       [](const dsp::AnalysisFrame& fr, double t) { return fr.timeSec < t; });
            float peak = 0.0f;
            while (it != frames.end() && it->timeSec <= t1) {
                peak = std::max(peak, it->peakAmp);
                ++it;
            }
            if (peak > 0.004f) {
                const float bx = plotLeft + static_cast<float>(b) * barSpacing + 1.5f;
                const float bh = std::max(1.5f, std::pow(peak, 0.7f) * waveHalfH);
                rt_->DrawLine(D2D1::Point2F(bx, waveMidY - bh), D2D1::Point2F(bx, waveMidY + bh), brush_.Get(), 2.0f);
            }
        }

        // 2. Curves for Pitch, Resonance, Vocal Weight
        auto itStart = std::lower_bound(frames.begin(), frames.end(), viewStart - 0.05,
                                        [](const dsp::AnalysisFrame& fr, double t) { return fr.timeSec < t; });
        const size_t startIdx = static_cast<size_t>(std::distance(frames.begin(), itStart));
        // Adaptive stride when zoomed far out so rendering stays 60+ FPS even on hour-long recordings
        const size_t approxVisible = static_cast<size_t>(viewDur / 0.01);
        const size_t stride = std::max<size_t>(1, approxVisible / static_cast<size_t>(std::max(120.0f, plotW)));

        bool hasPrev = false;
        D2D1_POINT_2F prevPitch{}, prevRes{}, prevWeight{};
        double prevTime = -1.0;

        for (size_t i = startIdx; i < frames.size(); i += stride) {
            const auto& fr = frames[i];
            if (fr.timeSec > viewStart + viewDur + 0.05) break;

            const float x = timeToX(fr.timeSec);
            if (!fr.voiced || fr.pitchHz <= 0.0f) {
                hasPrev = false;
                continue;
            }

            const D2D1_POINT_2F pPitch = D2D1::Point2F(x, pitchToY(fr.pitchHz));
            const D2D1_POINT_2F pRes = D2D1::Point2F(x, resToY(fr.resonanceIndex));
            const D2D1_POINT_2F pWeight = D2D1::Point2F(x, weightToY(fr.vocalWeight));

            const bool contiguous = hasPrev && ((fr.timeSec - prevTime) <= (0.045 * static_cast<double>(stride)));
            if (contiguous) {
                brush_->SetColor(pal.pitchLine);
                rt_->DrawLine(prevPitch, pPitch, brush_.Get(), 2.2f);

                brush_->SetColor(pal.resonanceLine);
                rt_->DrawLine(prevRes, pRes, brush_.Get(), 2.2f);

                brush_->SetColor(pal.weightLine);
                rt_->DrawLine(prevWeight, pWeight, brush_.Get(), 2.2f);
            } else {
                // Single voiced dot
                brush_->SetColor(pal.pitchLine);
                rt_->FillEllipse(D2D1::Ellipse(pPitch, 1.8f, 1.8f), brush_.Get());
                brush_->SetColor(pal.resonanceLine);
                rt_->FillEllipse(D2D1::Ellipse(pRes, 1.8f, 1.8f), brush_.Get());
                brush_->SetColor(pal.weightLine);
                rt_->FillEllipse(D2D1::Ellipse(pWeight, 1.8f, 1.8f), brush_.Get());
            }

            // Highlight breathy frames subtly along bottom of Vocal Weight lane
            if (fr.hnrDb < 6.0f) {
                brush_->SetColor(pal.breathyWarn);
                rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, rWeight.bottom - 5.0f), 2.0f, 2.0f), brush_.Get());
            }

            prevPitch = pPitch;
            prevRes = pRes;
            prevWeight = pWeight;
            prevTime = fr.timeSec;
            hasPrev = true;
        }
    } else if (state.isAnalyzing) {
        brush_->SetColor(pal.textSecondary);
        rt_->DrawText(str.analyzing, static_cast<UINT32>(wcslen(str.analyzing)), fmtCenter_.Get(),
                      D2D1::RectF(plotLeft, lanesTop, plotRight, lanesBottom), brush_.Get());
    } else if (!state.isRecording) {
        brush_->SetColor(pal.textMuted);
        rt_->DrawText(str.noRecordingsHint, static_cast<UINT32>(wcslen(str.noRecordingsHint)), fmtCenter_.Get(),
                      D2D1::RectF(plotLeft + 16.0f, lanesTop, plotRight - 16.0f, lanesBottom), brush_.Get());
    }

    // Draw markers (vertical pins matching Windows 11 Sound Recorder)
    if (state.markers) {
        for (const auto& mk : *state.markers) {
            if (mk.timeSec < viewStart || mk.timeSec > viewStart + viewDur) continue;
            const float mx = timeToX(mk.timeSec);
            brush_->SetColor(pal.markerLine);
            rt_->DrawLine(D2D1::Point2F(mx, lanesTop), D2D1::Point2F(mx, lanesBottom), brush_.Get(), 2.2f);
            brush_->SetColor(pal.accentRed);
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(mx, lanesTop + 5.0f), 4.0f, 4.0f), brush_.Get());
        }
    }

    // Hover crosshair
    if (state.hasHoverTime && state.hoverTimeSec >= viewStart && state.hoverTimeSec <= viewStart + viewDur) {
        const float hx = timeToX(state.hoverTimeSec);
        brush_->SetColor(pal.textMuted);
        rt_->DrawLine(D2D1::Point2F(hx, lanesTop), D2D1::Point2F(hx, lanesBottom), brush_.Get(), 1.0f, dashedStroke_.Get());
    }

    rt_->PopAxisAlignedClip();

    // Playhead cursor + classic Sound Recorder pentagon cap (drawn unclipped so cap sits above ruler line)
    const double cursorTime = state.isRecording ? state.totalDurationSec : state.playheadSec;
    if (cursorTime >= viewStart - 0.01 && cursorTime <= viewStart + viewDur + 0.01) {
        const float px = std::clamp(timeToX(cursorTime), plotLeft, plotRight);
        brush_->SetColor(state.isRecording ? pal.accentRed : pal.playhead);
        rt_->DrawLine(D2D1::Point2F(px, lanesTop + 4.0f), D2D1::Point2F(px, lanesBottom), brush_.Get(), 2.4f);

        Microsoft::WRL::ComPtr<ID2D1PathGeometry> cap;
        if (SUCCEEDED(factory_->CreatePathGeometry(&cap))) {
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(cap->Open(&sink))) {
                sink->BeginFigure(D2D1::Point2F(px - 5.5f, lanesTop - 7.0f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(D2D1::Point2F(px + 5.5f, lanesTop - 7.0f));
                sink->AddLine(D2D1::Point2F(px + 5.5f, lanesTop + 1.0f));
                sink->AddLine(D2D1::Point2F(px, lanesTop + 6.0f));
                sink->AddLine(D2D1::Point2F(px - 5.5f, lanesTop + 1.0f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                rt_->FillGeometry(cap.Get(), brush_.Get());
            }
        }
    }

    // Register scrub region first, then zoom buttons on top
    addHit(HitTargetKind::TimelineScrub, timelinePlotRect_);
    addHit(HitTargetKind::ZoomOut, zOutR);
    addHit(HitTargetKind::ZoomFit, zFitR);
    addHit(HitTargetKind::ZoomIn, zInR);
}

void D2DRenderer::draw2dVoiceMap(
    const UiRenderState& state,
    const ThemePalette& pal,
    const UiStrings& str,
    float x0,
    float y0,
    float w,
    float h) {
    const float pad = 28.0f;
    const float left = x0 + pad + 48.0f;
    const float right = x0 + w - pad - 20.0f;
    const float top = y0 + 18.0f;
    const float bottom = y0 + h - 36.0f;
    const float pw = std::max(80.0f, right - left);
    const float ph = std::max(80.0f, bottom - top);

    const D2D1_RECT_F box = D2D1::RectF(left, top, right, bottom);
    brush_->SetColor(pal.cardBg);
    rt_->FillRoundedRectangle(D2D1::RoundedRect(box, 8.0f, 8.0f), brush_.Get());
    brush_->SetColor(pal.border);
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(box, 8.0f, 8.0f), brush_.Get(), 1.0f);

    const auto& targets = state.settings->targets;
    auto resX = [&](float r) { return left + std::clamp(r, 0.0f, 1.0f) * pw; };
    auto weightY = [&](float wv) { return bottom - (1.0f - std::clamp(wv, 0.0f, 1.0f)) * ph; };

    // Target box (Resonance in target AND Weight in target)
    const D2D1_RECT_F targetBox = D2D1::RectF(
        resX(targets.resonanceMin), weightY(targets.weightMin),
        resX(targets.resonanceMax), weightY(targets.weightMax));
    brush_->SetColor(pal.resonanceBand);
    rt_->FillRectangle(targetBox, brush_.Get());
    brush_->SetColor(pal.resonanceLine);
    rt_->DrawRectangle(targetBox, brush_.Get(), 1.2f, dashedStroke_.Get());

    // Quadrant crosshairs at 50%
    brush_->SetColor(pal.gridLine);
    rt_->DrawLine(D2D1::Point2F(resX(0.5f), top), D2D1::Point2F(resX(0.5f), bottom), brush_.Get(), 1.0f);
    rt_->DrawLine(D2D1::Point2F(left, weightY(0.5f)), D2D1::Point2F(right, weightY(0.5f)), brush_.Get(), 1.0f);

    // Axis labels
    brush_->SetColor(pal.textSecondary);
    rt_->DrawText(str.dark, static_cast<UINT32>(wcslen(str.dark)), fmtSmall_.Get(),
                  D2D1::RectF(left, bottom + 6.0f, left + 100.0f, bottom + 24.0f), brush_.Get());
    rt_->DrawText(str.bright, static_cast<UINT32>(wcslen(str.bright)), fmtSmallRight_.Get(),
                  D2D1::RectF(right - 100.0f, bottom + 6.0f, right, bottom + 24.0f), brush_.Get());
    rt_->DrawText(str.laneResonance, static_cast<UINT32>(wcslen(str.laneResonance)), fmtCenter_.Get(),
                  D2D1::RectF(left, bottom + 6.0f, right, bottom + 24.0f), brush_.Get());

    rt_->DrawText(str.light, static_cast<UINT32>(wcslen(str.light)), fmtSmallRight_.Get(),
                  D2D1::RectF(x0 + 6.0f, top + 2.0f, left - 8.0f, top + 22.0f), brush_.Get());
    rt_->DrawText(str.heavy, static_cast<UINT32>(wcslen(str.heavy)), fmtSmallRight_.Get(),
                  D2D1::RectF(x0 + 6.0f, bottom - 22.0f, left - 8.0f, bottom - 2.0f), brush_.Get());

    // Plot voiced frames colored by pitch
    if (state.frames && !state.frames->empty()) {
        const size_t stride = std::max<size_t>(1, state.frames->size() / 1200);
        for (size_t i = 0; i < state.frames->size(); i += stride) {
            const auto& fr = (*state.frames)[i];
            if (!fr.voiced || fr.pitchHz <= 0.0f) continue;
            brush_->SetColor(pitchToScatterColor(fr.pitchHz, targets.pitchMinHz, targets.pitchMaxHz, pal.isDark));
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(resX(fr.resonanceIndex), weightY(fr.vocalWeight)), 3.2f, 3.2f),
                             brush_.Get());
        }
    }

    // Median centroid marker
    if (state.summary && state.summary->voicedFrameCount > 0) {
        const D2D1_POINT_2F medPt = D2D1::Point2F(resX(state.summary->medianResonance),
                                                  weightY(state.summary->medianWeight));
        brush_->SetColor(pal.canvasBg);
        rt_->FillEllipse(D2D1::Ellipse(medPt, 8.0f, 8.0f), brush_.Get());
        brush_->SetColor(pal.accentRed);
        rt_->DrawEllipse(D2D1::Ellipse(medPt, 7.5f, 7.5f), brush_.Get(), 2.6f);
    }

    // Legend note in top-right of chart
    const wchar_t* legend = L"Target zone  \u00b7  Color = Pitch (violet = in target)  \u00b7  Red ring = Median";
    brush_->SetColor(pal.textMuted);
    rt_->DrawText(legend, static_cast<UINT32>(wcslen(legend)), fmtSmallRight_.Get(),
                  D2D1::RectF(left + 12.0f, top + 6.0f, right - 12.0f, top + 24.0f), brush_.Get());
}

void D2DRenderer::drawTransportBar(const UiRenderState& state, const ThemePalette& pal, const UiStrings& str) {
    const float top = std::max(0.0f, heightDip_ - kTransportHeight);
    const float cy = top + kTransportHeight * 0.5f;

    brush_->SetColor(pal.transportBg);
    rt_->FillRectangle(D2D1::RectF(0.0f, top, widthDip_, heightDip_), brush_.Get());
    brush_->SetColor(pal.divider);
    rt_->DrawLine(D2D1::Point2F(0.0f, top + 0.5f), D2D1::Point2F(widthDip_, top + 0.5f), brush_.Get(), 1.0f);

    // Left: Microphone selector dropdown
    const float micW = std::min(230.0f, std::max(140.0f, widthDip_ * 0.22f));
    const D2D1_RECT_F micRect = D2D1::RectF(14.0f, cy - 17.0f, 14.0f + micW, cy + 17.0f);
    const bool micHover = (state.hoveredKind == HitTargetKind::MicSelect);
    if (micHover) {
        brush_->SetColor(pal.buttonHoverBg);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(micRect, 6.0f, 6.0f), brush_.Get());
    }
    const std::wstring micLabel = L"\U0001F3A4  " + (state.currentMicName.empty() ? L"Default microphone" : state.currentMicName) + L"  \u25be";
    brush_->SetColor(pal.textPrimary);
    rt_->DrawText(micLabel.c_str(), static_cast<UINT32>(micLabel.size()), fmtBody_.Get(),
                  D2D1::RectF(micRect.left + 8.0f, micRect.top, micRect.right - 8.0f, micRect.bottom), brush_.Get());
    addHit(HitTargetKind::MicSelect, micRect);

    // Center transport group
    const float cx = widthDip_ * 0.5f;

    // Timer text centered around cx - 6
    const std::wstring curStr = formatTimePrecise(state.isRecording ? state.totalDurationSec : state.playheadSec);
    const std::wstring totStr = formatTimeShort(state.totalDurationSec);
    const std::wstring timeDisplay = curStr + L"  /  " + totStr;
    const D2D1_RECT_F timerRect = D2D1::RectF(cx - 108.0f, cy - 16.0f, cx + 108.0f, cy + 16.0f);
    brush_->SetColor(pal.textSecondary);
    rt_->DrawText(timeDisplay.c_str(), static_cast<UINT32>(timeDisplay.size()), fmtMono_.Get(), timerRect, brush_.Get());

    // Record / Stop circular red button (left of timer)
    const float recCx = timerRect.left - 34.0f;
    const float recR = 23.0f;
    const D2D1_RECT_F recRect = D2D1::RectF(recCx - recR, cy - recR, recCx + recR, cy + recR);
    brush_->SetColor(state.hoveredKind == HitTargetKind::RecordBtn ? pal.accentRedHover : pal.accentRed);
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(recCx, cy), recR, recR), brush_.Get());

    brush_->SetColor(D2D1::ColorF(D2D1::ColorF::White));
    if (state.isRecording) {
        // Stop square icon
        rt_->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(recCx - 7.5f, cy - 7.5f, recCx + 7.5f, cy + 7.5f), 2.5f, 2.5f),
            brush_.Get());
    } else {
        // Classic Sound Recorder concentric ring + dot
        rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(recCx, cy), 9.0f, 9.0f), brush_.Get(), 1.8f);
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(recCx, cy), 4.5f, 4.5f), brush_.Get());
    }
    addHit(HitTargetKind::RecordBtn, recRect);

    // Pause/Resume button when actively recording
    if (state.isRecording) {
        const float pauseCx = recCx - 48.0f;
        const float pauseR = 17.0f;
        const D2D1_RECT_F pauseRect = D2D1::RectF(pauseCx - pauseR, cy - pauseR, pauseCx + pauseR, cy + pauseR);
        brush_->SetColor(state.hoveredKind == HitTargetKind::PauseRecBtn ? pal.buttonHoverBg : pal.buttonBg);
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(pauseCx, cy), pauseR, pauseR), brush_.Get());
        brush_->SetColor(pal.buttonBorder);
        rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(pauseCx, cy), pauseR, pauseR), brush_.Get(), 1.0f);

        brush_->SetColor(pal.textPrimary);
        if (state.isRecordingPaused) {
            rt_->DrawText(L"\u25b6", 1, fmtCenter_.Get(), pauseRect, brush_.Get());
        } else {
            rt_->FillRectangle(D2D1::RectF(pauseCx - 5.0f, cy - 6.0f, pauseCx - 1.5f, cy + 6.0f), brush_.Get());
            rt_->FillRectangle(D2D1::RectF(pauseCx + 1.5f, cy - 6.0f, pauseCx + 5.0f, cy + 6.0f), brush_.Get());
        }
        addHit(HitTargetKind::PauseRecBtn, pauseRect);
    }

    // Play / Pause circular button (right of timer)
    const float playCx = timerRect.right + 32.0f;
    const float playR = 21.0f;
    const D2D1_RECT_F playRect = D2D1::RectF(playCx - playR, cy - playR, playCx + playR, cy + playR);
    brush_->SetColor(state.hoveredKind == HitTargetKind::PlayBtn ? pal.buttonHoverBg : pal.buttonBg);
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(playCx, cy), playR, playR), brush_.Get());
    brush_->SetColor(pal.buttonBorder);
    rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(playCx, cy), playR, playR), brush_.Get(), 1.0f);

    brush_->SetColor(state.isRecording ? pal.textMuted : pal.textPrimary);
    if (state.isPlaying) {
        rt_->FillRectangle(D2D1::RectF(playCx - 5.5f, cy - 7.0f, playCx - 1.5f, cy + 7.0f), brush_.Get());
        rt_->FillRectangle(D2D1::RectF(playCx + 1.5f, cy - 7.0f, playCx + 5.5f, cy + 7.0f), brush_.Get());
    } else {
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> tri;
        if (SUCCEEDED(factory_->CreatePathGeometry(&tri))) {
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(tri->Open(&sink))) {
                sink->BeginFigure(D2D1::Point2F(playCx - 4.5f, cy - 7.5f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(D2D1::Point2F(playCx + 8.0f, cy));
                sink->AddLine(D2D1::Point2F(playCx - 4.5f, cy + 7.5f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                rt_->FillGeometry(tri.Get(), brush_.Get());
            }
        }
    }
    addHit(HitTargetKind::PlayBtn, playRect);

    // Skip back button (|< vector icon matching Windows 11 Sound Recorder)
    const D2D1_RECT_F skipRect = D2D1::RectF(playRect.right + 14.0f, cy - 17.0f, playRect.right + 48.0f, cy + 17.0f);
    if (state.hoveredKind == HitTargetKind::SkipBackBtn) {
        brush_->SetColor(pal.buttonHoverBg);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(skipRect, 6.0f, 6.0f), brush_.Get());
    }
    brush_->SetColor(pal.textPrimary);
    const float sx = 0.5f * (skipRect.left + skipRect.right);
    rt_->DrawLine(D2D1::Point2F(sx - 5.5f, cy - 6.0f), D2D1::Point2F(sx - 5.5f, cy + 6.0f), brush_.Get(), 1.6f);
    {
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> tri;
        if (SUCCEEDED(factory_->CreatePathGeometry(&tri))) {
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(tri->Open(&sink))) {
                sink->BeginFigure(D2D1::Point2F(sx + 5.5f, cy - 6.0f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(D2D1::Point2F(sx - 3.5f, cy));
                sink->AddLine(D2D1::Point2F(sx + 5.5f, cy + 6.0f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                rt_->DrawGeometry(tri.Get(), brush_.Get(), 1.4f);
            }
        }
    }
    addHit(HitTargetKind::SkipBackBtn, skipRect);

    // Right controls: Speed dropdown + Mark split button
    const float rightPad = 14.0f;
    const D2D1_RECT_F markMenuRect = D2D1::RectF(widthDip_ - rightPad - 26.0f, cy - 17.0f, widthDip_ - rightPad, cy + 17.0f);
    const D2D1_RECT_F markRect = D2D1::RectF(markMenuRect.left - 82.0f, cy - 17.0f, markMenuRect.left - 2.0f, cy + 17.0f);
    const D2D1_RECT_F speedRect = D2D1::RectF(markRect.left - 68.0f, cy - 17.0f, markRect.left - 10.0f, cy + 17.0f);

    wchar_t spdBuf[24];
    if (std::abs(state.playbackSpeed - std::round(state.playbackSpeed)) < 0.01f) {
        std::swprintf(spdBuf, 24, L"%.0f\u00d7 \u25be", state.playbackSpeed);
    } else {
        std::swprintf(spdBuf, 24, L"%.2g\u00d7 \u25be", state.playbackSpeed);
    }
    drawRoundedButton(speedRect, spdBuf, pal, state.hoveredKind == HitTargetKind::SpeedBtn);
    addHit(HitTargetKind::SpeedBtn, speedRect);

    const std::wstring markLbl = std::wstring(L"\u2691 ") + str.mark;
    drawRoundedButton(markRect, markLbl.c_str(), pal, state.hoveredKind == HitTargetKind::MarkBtn);
    addHit(HitTargetKind::MarkBtn, markRect);

    drawRoundedButton(markMenuRect, L"\u25be", pal, state.hoveredKind == HitTargetKind::MarkMenuBtn);
    addHit(HitTargetKind::MarkMenuBtn, markMenuRect);
}

void D2DRenderer::drawSettingsPage(const UiRenderState& state, const ThemePalette& pal, const UiStrings& str) {
    brush_->SetColor(pal.sidebarBg);
    rt_->FillRectangle(D2D1::RectF(0.0f, 0.0f, widthDip_, heightDip_), brush_.Get());

    const float padX = 40.0f;
    const float contentW = std::min(760.0f, std::max(360.0f, widthDip_ - 2.0f * padX));

    // Back button & Title
    const D2D1_RECT_F backRect = D2D1::RectF(padX, 16.0f, padX + 86.0f, 46.0f);
    const std::wstring backLbl = std::wstring(L"\u2190 ") + str.back;
    drawRoundedButton(backRect, backLbl.c_str(), pal, state.hoveredKind == HitTargetKind::SettingsBack);
    addHit(HitTargetKind::SettingsBack, backRect);

    brush_->SetColor(pal.textPrimary);
    rt_->DrawText(str.settings, static_cast<UINT32>(wcslen(str.settings)), fmtTitle_.Get(),
                  D2D1::RectF(padX, 58.0f, padX + contentW, 92.0f), brush_.Get());

    float y = 104.0f;
    const auto& s = *state.settings;

    auto drawSectionHeader = [&](const wchar_t* text) {
        brush_->SetColor(pal.textPrimary);
        rt_->DrawText(text, static_cast<UINT32>(wcslen(text)), fmtBodyBold_.Get(),
                      D2D1::RectF(padX, y, padX + contentW, y + 24.0f), brush_.Get());
        y += 28.0f;
    };

    auto beginCard = [&](float cardH) -> D2D1_RECT_F {
        D2D1_RECT_F r = D2D1::RectF(padX, y, padX + contentW, y + cardH);
        brush_->SetColor(pal.cardSelectedBg);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), brush_.Get());
        brush_->SetColor(pal.border);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), brush_.Get(), 1.0f);
        y += cardH + 8.0f;
        return r;
    };

    // --- Section 1: Recording ---
    drawSectionHeader(str.sectionRecording);

    {
        auto r = beginCard(50.0f);
        brush_->SetColor(pal.textPrimary);
        rt_->DrawText(str.recordingFormat, static_cast<UINT32>(wcslen(str.recordingFormat)), fmtBody_.Get(),
                      D2D1::RectF(r.left + 16.0f, r.top, r.right - 220.0f, r.bottom), brush_.Get());
        const wchar_t* fmtName = L"WAV (16-bit PCM)";
        if (s.recordingFormat == audio::AudioFileFormat::WavFloat32) fmtName = L"WAV (32-bit Float)";
        else if (s.recordingFormat == audio::AudioFileFormat::M4aAac) fmtName = L"M4A (AAC)";
        const D2D1_RECT_F btn = D2D1::RectF(r.right - 200.0f, r.top + 9.0f, r.right - 14.0f, r.bottom - 9.0f);
        drawRoundedButton(btn, fmtName, pal, state.hoveredKind == HitTargetKind::SettingFormat);
        addHit(HitTargetKind::SettingFormat, btn);
    }

    {
        auto r = beginCard(50.0f);
        brush_->SetColor(pal.textPrimary);
        rt_->DrawText(str.audioQuality, static_cast<UINT32>(wcslen(str.audioQuality)), fmtBody_.Get(),
                      D2D1::RectF(r.left + 16.0f, r.top, r.right - 220.0f, r.bottom), brush_.Get());
        const wchar_t* qName = (s.preferredQuality == 0) ? str.qualityStandard :
                               (s.preferredQuality == 2) ? str.qualityBest : str.qualityHigh;
        const D2D1_RECT_F btn = D2D1::RectF(r.right - 200.0f, r.top + 9.0f, r.right - 14.0f, r.bottom - 9.0f);
        drawRoundedButton(btn, qName, pal, state.hoveredKind == HitTargetKind::SettingQuality);
        addHit(HitTargetKind::SettingQuality, btn);
    }

    {
        auto r = beginCard(54.0f);
        brush_->SetColor(pal.textPrimary);
        rt_->DrawText(str.storageFolder, static_cast<UINT32>(wcslen(str.storageFolder)), fmtBody_.Get(),
                      D2D1::RectF(r.left + 16.0f, r.top + 6.0f, r.right - 130.0f, r.top + 26.0f), brush_.Get());
        brush_->SetColor(pal.textSecondary);
        rt_->DrawText(s.storageFolder.c_str(), static_cast<UINT32>(s.storageFolder.size()), fmtSmall_.Get(),
                      D2D1::RectF(r.left + 16.0f, r.top + 26.0f, r.right - 130.0f, r.bottom - 6.0f), brush_.Get());
        const D2D1_RECT_F btn = D2D1::RectF(r.right - 116.0f, r.top + 11.0f, r.right - 14.0f, r.bottom - 11.0f);
        drawRoundedButton(btn, str.change, pal, state.hoveredKind == HitTargetKind::SettingFolder);
        addHit(HitTargetKind::SettingFolder, btn);
    }

    y += 6.0f;

    // --- Section 2: Voice analysis targets ---
    drawSectionHeader(str.sectionVoiceAnalysis);

    {
        auto r = beginCard(54.0f);
        brush_->SetColor(pal.textPrimary);
        rt_->DrawText(str.pitchTargetHz, static_cast<UINT32>(wcslen(str.pitchTargetHz)), fmtBody_.Get(),
                      D2D1::RectF(r.left + 16.0f, r.top, r.left + 260.0f, r.bottom), brush_.Get());

        wchar_t valBuf[64];
        std::swprintf(valBuf, 64, L"%.0f - %.0f Hz", s.targets.pitchMinHz, s.targets.pitchMaxHz);
        rt_->DrawText(valBuf, static_cast<UINT32>(wcslen(valBuf)), fmtCenter_.Get(),
                      D2D1::RectF(r.right - 260.0f, r.top, r.right - 150.0f, r.bottom), brush_.Get());

        const D2D1_RECT_F b1 = D2D1::RectF(r.right - 144.0f, r.top + 11.0f, r.right - 114.0f, r.bottom - 11.0f);
        const D2D1_RECT_F b2 = D2D1::RectF(r.right - 110.0f, r.top + 11.0f, r.right - 80.0f, r.bottom - 11.0f);
        const D2D1_RECT_F b3 = D2D1::RectF(r.right - 72.0f, r.top + 11.0f, r.right - 42.0f, r.bottom - 11.0f);
        const D2D1_RECT_F b4 = D2D1::RectF(r.right - 38.0f, r.top + 11.0f, r.right - 8.0f, r.bottom - 11.0f);
        drawRoundedButton(b1, L"-", pal, state.hoveredKind == HitTargetKind::SettingPitchMinDec);
        drawRoundedButton(b2, L"+", pal, state.hoveredKind == HitTargetKind::SettingPitchMinInc);
        drawRoundedButton(b3, L"-", pal, state.hoveredKind == HitTargetKind::SettingPitchMaxDec);
        drawRoundedButton(b4, L"+", pal, state.hoveredKind == HitTargetKind::SettingPitchMaxInc);
        addHit(HitTargetKind::SettingPitchMinDec, b1);
        addHit(HitTargetKind::SettingPitchMinInc, b2);
        addHit(HitTargetKind::SettingPitchMaxDec, b3);
        addHit(HitTargetKind::SettingPitchMaxInc, b4);
    }

    {
        auto r = beginCard(50.0f);
        brush_->SetColor(pal.textPrimary);
        rt_->DrawText(str.resonanceTarget, static_cast<UINT32>(wcslen(str.resonanceTarget)), fmtBody_.Get(),
                      D2D1::RectF(r.left + 16.0f, r.top, r.right - 220.0f, r.bottom), brush_.Get());
        wchar_t valBuf[48];
        std::swprintf(valBuf, 48, L"\u2265 %d%%", static_cast<int>(std::lround(s.targets.resonanceMin * 100.0f)));
        rt_->DrawText(valBuf, static_cast<UINT32>(wcslen(valBuf)), fmtCenter_.Get(),
                      D2D1::RectF(r.right - 170.0f, r.top, r.right - 90.0f, r.bottom), brush_.Get());
        const D2D1_RECT_F bDec = D2D1::RectF(r.right - 82.0f, r.top + 9.0f, r.right - 50.0f, r.bottom - 9.0f);
        const D2D1_RECT_F bInc = D2D1::RectF(r.right - 46.0f, r.top + 9.0f, r.right - 14.0f, r.bottom - 9.0f);
        drawRoundedButton(bDec, L"-", pal, state.hoveredKind == HitTargetKind::SettingResMinDec);
        drawRoundedButton(bInc, L"+", pal, state.hoveredKind == HitTargetKind::SettingResMinInc);
        addHit(HitTargetKind::SettingResMinDec, bDec);
        addHit(HitTargetKind::SettingResMinInc, bInc);
    }

    {
        auto r = beginCard(50.0f);
        brush_->SetColor(pal.textPrimary);
        rt_->DrawText(str.weightTarget, static_cast<UINT32>(wcslen(str.weightTarget)), fmtBody_.Get(),
                      D2D1::RectF(r.left + 16.0f, r.top, r.right - 260.0f, r.bottom), brush_.Get());

        const D2D1_RECT_F pFem = D2D1::RectF(r.right - 296.0f, r.top + 9.0f, r.right - 166.0f, r.bottom - 9.0f);
        const D2D1_RECT_F pAnd = D2D1::RectF(r.right - 160.0f, r.top + 9.0f, r.right - 90.0f, r.bottom - 9.0f);
        const D2D1_RECT_F bDec = D2D1::RectF(r.right - 82.0f, r.top + 9.0f, r.right - 50.0f, r.bottom - 9.0f);
        const D2D1_RECT_F bInc = D2D1::RectF(r.right - 46.0f, r.top + 9.0f, r.right - 14.0f, r.bottom - 9.0f);
        drawRoundedButton(pFem, str.presetFeminine, pal, state.hoveredKind == HitTargetKind::SettingPresetFem);
        drawRoundedButton(pAnd, str.presetAndrogynous, pal, state.hoveredKind == HitTargetKind::SettingPresetAndro);
        drawRoundedButton(bDec, L"-", pal, state.hoveredKind == HitTargetKind::SettingWeightMaxDec);
        drawRoundedButton(bInc, L"+", pal, state.hoveredKind == HitTargetKind::SettingWeightMaxInc);
        addHit(HitTargetKind::SettingPresetFem, pFem);
        addHit(HitTargetKind::SettingPresetAndro, pAnd);
        addHit(HitTargetKind::SettingWeightMaxDec, bDec);
        addHit(HitTargetKind::SettingWeightMaxInc, bInc);
    }

    y += 6.0f;

    // --- Section 3: Appearance ---
    drawSectionHeader(str.sectionAppearance);

    {
        auto r = beginCard(52.0f);
        brush_->SetColor(pal.textPrimary);
        rt_->DrawText(str.appTheme, static_cast<UINT32>(wcslen(str.appTheme)), fmtBody_.Get(),
                      D2D1::RectF(r.left + 16.0f, r.top, r.right - 340.0f, r.bottom), brush_.Get());
        const D2D1_RECT_F bSys = D2D1::RectF(r.right - 332.0f, r.top + 10.0f, r.right - 182.0f, r.bottom - 10.0f);
        const D2D1_RECT_F bLgt = D2D1::RectF(r.right - 176.0f, r.top + 10.0f, r.right - 98.0f, r.bottom - 10.0f);
        const D2D1_RECT_F bDrk = D2D1::RectF(r.right - 92.0f, r.top + 10.0f, r.right - 14.0f, r.bottom - 10.0f);
        drawRoundedButton(bSys, str.themeSystem, pal, state.hoveredKind == HitTargetKind::SettingThemeSystem,
                          s.themeMode == app::ThemeMode::System);
        drawRoundedButton(bLgt, str.themeLight, pal, state.hoveredKind == HitTargetKind::SettingThemeLight,
                          s.themeMode == app::ThemeMode::Light);
        drawRoundedButton(bDrk, str.themeDark, pal, state.hoveredKind == HitTargetKind::SettingThemeDark,
                          s.themeMode == app::ThemeMode::Dark);
        addHit(HitTargetKind::SettingThemeSystem, bSys);
        addHit(HitTargetKind::SettingThemeLight, bLgt);
        addHit(HitTargetKind::SettingThemeDark, bDrk);
    }

    {
        auto r = beginCard(52.0f);
        brush_->SetColor(pal.textPrimary);
        rt_->DrawText(str.uiLanguage, static_cast<UINT32>(wcslen(str.uiLanguage)), fmtBody_.Get(),
                      D2D1::RectF(r.left + 16.0f, r.top, r.right - 220.0f, r.bottom), brush_.Get());
        const D2D1_RECT_F bEn = D2D1::RectF(r.right - 200.0f, r.top + 10.0f, r.right - 110.0f, r.bottom - 10.0f);
        const D2D1_RECT_F bPt = D2D1::RectF(r.right - 104.0f, r.top + 10.0f, r.right - 14.0f, r.bottom - 10.0f);
        drawRoundedButton(bEn, L"English", pal, state.hoveredKind == HitTargetKind::SettingLangEn,
                          s.language == app::UiLanguage::English);
        drawRoundedButton(bPt, L"Portugu\u00eas", pal, state.hoveredKind == HitTargetKind::SettingLangPt,
                          s.language == app::UiLanguage::Portuguese);
        addHit(HitTargetKind::SettingLangEn, bEn);
        addHit(HitTargetKind::SettingLangPt, bPt);
    }
}

}  // namespace fem::ui
