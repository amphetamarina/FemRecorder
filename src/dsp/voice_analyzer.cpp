#include "dsp/voice_analyzer.h"
#include "dsp/formants_lpc.h"
#include "dsp/pitch_yin.h"
#include "dsp/vocal_weight.h"

#include <algorithm>
#include <cmath>

namespace fem::dsp {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr float kMinVoicedRmsDb = -50.0f;

float percentileOfSorted(const std::vector<float>& sorted, double p) {
    if (sorted.empty()) return 0.0f;
    const double idx = std::clamp(p, 0.0, 1.0) * static_cast<double>(sorted.size() - 1);
    const size_t lo = static_cast<size_t>(std::floor(idx));
    const size_t hi = std::min(sorted.size() - 1, lo + 1);
    const double frac = idx - static_cast<double>(lo);
    return static_cast<float>(sorted[lo] * (1.0 - frac) + sorted[hi] * frac);
}

AnalysisFrame analyzeSingleWindow16k(
    const float* window,
    size_t windowSize,
    size_t hopSize,
    double frameCenterSec) {
    AnalysisFrame frame{};
    frame.timeSec = frameCenterSec;

    // RMS over window and peak amplitude over center hop
    double sumSq = 0.0;
    for (size_t i = 0; i < windowSize; ++i) {
        const double v = static_cast<double>(window[i]);
        sumSq += v * v;
    }
    const double rms = std::sqrt(sumSq / static_cast<double>(windowSize));
    frame.rmsDb = static_cast<float>(20.0 * std::log10(std::max(rms, 1e-5)));

    const size_t hopStart = (windowSize > hopSize) ? (windowSize - hopSize) / 2 : 0;
    const size_t hopEnd = std::min(windowSize, hopStart + hopSize);
    float peak = 0.0f;
    for (size_t i = hopStart; i < hopEnd; ++i) {
        peak = std::max(peak, std::abs(window[i]));
    }
    frame.peakAmp = std::clamp(peak, 0.0f, 1.0f);

    if (frame.rmsDb < kMinVoicedRmsDb) {
        frame.voiced = false;
        return frame;
    }

    const auto pitch = estimatePitchYin(window, windowSize, 16000);
    frame.pitchConfidence = pitch.confidence;
    if (!pitch.voiced || pitch.frequencyHz <= 0.0f) {
        frame.voiced = false;
        return frame;
    }

    frame.voiced = true;
    frame.pitchHz = pitch.frequencyHz;

    const auto formants = estimateFormantsAndResonance(window, windowSize, 16000);
    frame.f1Hz = formants.f1Hz;
    frame.f2Hz = formants.f2Hz;
    frame.f3Hz = formants.f3Hz;
    frame.spectralCentroidHz = formants.spectralCentroidHz;
    frame.resonanceIndex = formants.resonanceIndex;

    const auto weight = estimateVocalWeight(window, windowSize, 16000, frame.pitchHz, frame.f1Hz, frame.f2Hz);
    if (weight.valid) {
        frame.h1MinusH2Db = weight.h1MinusH2Db;
        frame.spectralTiltDbPerOct = weight.spectralTiltDbPerOct;
        frame.vocalWeight = weight.vocalWeight;
        frame.hnrDb = weight.hnrDb;
    }

    return frame;
}

}  // namespace

std::vector<float> resampleMono(
    const float* samples,
    size_t count,
    int inputSampleRate,
    int targetSampleRate) {
    if (!samples || count == 0 || inputSampleRate <= 0 || targetSampleRate <= 0) {
        return {};
    }
    if (inputSampleRate == targetSampleRate) {
        return std::vector<float>(samples, samples + count);
    }

    // Apply windowed-sinc anti-alias FIR filter when downsampling
    std::vector<float> filtered;
    const float* src = samples;
    if (inputSampleRate > targetSampleRate) {
        constexpr int kHalfTaps = 15;
        constexpr int kNumTaps = 2 * kHalfTaps + 1;
        const double cutoff = 0.45 * static_cast<double>(targetSampleRate) / static_cast<double>(inputSampleRate);

        double kernel[kNumTaps];
        double kSum = 0.0;
        for (int i = 0; i < kNumTaps; ++i) {
            const int n = i - kHalfTaps;
            const double sinc = (n == 0)
                                    ? (2.0 * cutoff)
                                    : (std::sin(2.0 * kPi * cutoff * n) / (kPi * n));
            const double win = 0.54 - 0.46 * std::cos(2.0 * kPi * i / (kNumTaps - 1));
            kernel[i] = sinc * win;
            kSum += kernel[i];
        }
        for (double& k : kernel) {
            k /= kSum;
        }

        filtered.resize(count);
        for (size_t i = 0; i < count; ++i) {
            double acc = 0.0;
            for (int t = -kHalfTaps; t <= kHalfTaps; ++t) {
                const ptrdiff_t idx = std::clamp(
                    static_cast<ptrdiff_t>(i) + t,
                    static_cast<ptrdiff_t>(0),
                    static_cast<ptrdiff_t>(count - 1));
                acc += static_cast<double>(samples[idx]) * kernel[t + kHalfTaps];
            }
            filtered[i] = static_cast<float>(acc);
        }
        src = filtered.data();
    }

    const double ratio = static_cast<double>(inputSampleRate) / static_cast<double>(targetSampleRate);
    const size_t outCount = static_cast<size_t>(std::floor(static_cast<double>(count) / ratio));
    std::vector<float> out(outCount, 0.0f);
    for (size_t i = 0; i < outCount; ++i) {
        const double pos = static_cast<double>(i) * ratio;
        const size_t idx = static_cast<size_t>(pos);
        const double frac = pos - static_cast<double>(idx);
        const float s0 = src[std::min(idx, count - 1)];
        const float s1 = src[std::min(idx + 1, count - 1)];
        out[i] = static_cast<float>(s0 + (s1 - s0) * frac);
    }
    return out;
}

AnalysisSummary computeSummary(const std::vector<AnalysisFrame>& frames, double hopSec) {
    AnalysisSummary sum{};
    sum.durationSec = static_cast<double>(frames.size()) * hopSec;

    std::vector<float> pitches, resonances, weights, f1s, f2s, f3s, h1h2s, tilts, hnrs;
    pitches.reserve(frames.size());
    resonances.reserve(frames.size());
    weights.reserve(frames.size());

    for (const auto& fr : frames) {
        if (!fr.voiced || fr.pitchHz <= 0.0f) continue;
        pitches.push_back(fr.pitchHz);
        resonances.push_back(fr.resonanceIndex);
        weights.push_back(fr.vocalWeight);
        if (fr.f1Hz > 0.0f) f1s.push_back(fr.f1Hz);
        if (fr.f2Hz > 0.0f) f2s.push_back(fr.f2Hz);
        if (fr.f3Hz > 0.0f) f3s.push_back(fr.f3Hz);
        h1h2s.push_back(fr.h1MinusH2Db);
        tilts.push_back(fr.spectralTiltDbPerOct);
        hnrs.push_back(fr.hnrDb);
    }

    sum.voicedFrameCount = static_cast<int>(pitches.size());
    sum.voicedDurationSec = static_cast<double>(sum.voicedFrameCount) * hopSec;
    if (pitches.empty()) {
        return sum;
    }

    auto sortAndMedian = [](std::vector<float>& v) -> float {
        if (v.empty()) return 0.0f;
        std::sort(v.begin(), v.end());
        return percentileOfSorted(v, 0.5);
    };

    std::sort(pitches.begin(), pitches.end());
    sum.medianPitchHz = percentileOfSorted(pitches, 0.5);
    sum.pitchP10Hz = percentileOfSorted(pitches, 0.10);
    sum.pitchP90Hz = percentileOfSorted(pitches, 0.90);
    if (sum.pitchP10Hz > 1.0f && sum.pitchP90Hz >= sum.pitchP10Hz) {
        sum.pitchRangeSemitones = static_cast<float>(
            12.0 * std::log2(static_cast<double>(sum.pitchP90Hz) / static_cast<double>(sum.pitchP10Hz)));
    }

    sum.medianResonance = sortAndMedian(resonances);
    sum.medianWeight = sortAndMedian(weights);
    sum.medianF1Hz = sortAndMedian(f1s);
    sum.medianF2Hz = sortAndMedian(f2s);
    sum.medianF3Hz = sortAndMedian(f3s);
    sum.medianH1H2Db = sortAndMedian(h1h2s);
    sum.medianTiltDbPerOct = sortAndMedian(tilts);
    sum.medianHnrDb = sortAndMedian(hnrs);
    return sum;
}

AnalysisResult analyzeAudioBuffer(
    const float* monoSamples,
    size_t count,
    int sampleRate) {
    AnalysisResult res{};
    res.analysisSampleRate = 16000;
    res.hopSec = 0.01;
    if (!monoSamples || count == 0 || sampleRate <= 0) {
        return res;
    }

    const auto audio16k = resampleMono(monoSamples, count, sampleRate, 16000);
    constexpr size_t kWin = 640;  // 40 ms
    constexpr size_t kHop = 160;  // 10 ms
    if (audio16k.size() < kWin) {
        return res;
    }

    const size_t numFrames = (audio16k.size() - kWin) / kHop + 1;
    res.frames.resize(numFrames);

    std::vector<float> pitches(numFrames, 0.0f);
    std::vector<bool> voiced(numFrames, false);
    std::vector<float> f1s(numFrames, 0.0f);
    std::vector<float> f2s(numFrames, 0.0f);
    std::vector<float> f3s(numFrames, 0.0f);
    std::vector<float> resonances(numFrames, 0.5f);

    for (size_t i = 0; i < numFrames; ++i) {
        const size_t start = i * kHop;
        const double centerSec = static_cast<double>(start + kWin / 2) / 16000.0;
        auto fr = analyzeSingleWindow16k(audio16k.data() + start, kWin, kHop, centerSec);
        res.frames[i] = fr;
        pitches[i] = fr.pitchHz;
        voiced[i] = fr.voiced;
        f1s[i] = fr.f1Hz;
        f2s[i] = fr.f2Hz;
        f3s[i] = fr.f3Hz;
        resonances[i] = fr.resonanceIndex;
    }

    // Offline smoothing passes
    smoothPitchContour(pitches, voiced);
    smoothFormantTracks(f1s, f2s, f3s, resonances, voiced);

    for (size_t i = 0; i < numFrames; ++i) {
        res.frames[i].voiced = voiced[i];
        res.frames[i].pitchHz = voiced[i] ? pitches[i] : 0.0f;
        res.frames[i].f1Hz = voiced[i] ? f1s[i] : 0.0f;
        res.frames[i].f2Hz = voiced[i] ? f2s[i] : 0.0f;
        res.frames[i].f3Hz = voiced[i] ? f3s[i] : 0.0f;
        res.frames[i].resonanceIndex = resonances[i];
    }

    // Mild 3-point median smoothing on vocalWeight within voiced regions
    std::vector<float> smoothedWeight(numFrames, 0.5f);
    for (size_t i = 0; i < numFrames; ++i) {
        smoothedWeight[i] = res.frames[i].vocalWeight;
        if (i > 0 && i + 1 < numFrames &&
            res.frames[i - 1].voiced && res.frames[i].voiced && res.frames[i + 1].voiced) {
            float a = res.frames[i - 1].vocalWeight;
            float b = res.frames[i].vocalWeight;
            float c = res.frames[i + 1].vocalWeight;
            if (a > b) std::swap(a, b);
            if (b > c) std::swap(b, c);
            if (a > b) std::swap(a, b);
            smoothedWeight[i] = b;
        }
    }
    for (size_t i = 0; i < numFrames; ++i) {
        res.frames[i].vocalWeight = smoothedWeight[i];
    }

    res.summary = computeSummary(res.frames, res.hopSec);
    return res;
}

StreamingVoiceAnalyzer::StreamingVoiceAnalyzer(int inputSampleRate) {
    reset(inputSampleRate);
}

void StreamingVoiceAnalyzer::reset(int inputSampleRate) {
    inputSampleRate_ = std::max(8000, inputSampleRate);
    resamplePhase_ = 0.0;
    prevInputSample_ = 0.0f;
    lpState_ = 0.0f;
    // Simple 1-pole anti-aliasing low-pass before decimation (fc ~= 7 kHz)
    if (inputSampleRate_ > kAnalysisRate) {
        const double rc = 1.0 / (2.0 * kPi * 7000.0);
        const double dt = 1.0 / static_cast<double>(inputSampleRate_);
        lpAlpha_ = static_cast<float>(dt / (rc + dt));
    } else {
        lpAlpha_ = 1.0f;
    }
    buffer16k_.clear();
    totalFramesEmitted_ = 0;
}

void StreamingVoiceAnalyzer::pushSamples(
    const float* monoSamples,
    size_t count,
    std::vector<AnalysisFrame>& outNewFrames) {
    if (!monoSamples || count == 0) return;

    const double step = static_cast<double>(inputSampleRate_) / static_cast<double>(kAnalysisRate);
    for (size_t i = 0; i < count; ++i) {
        lpState_ += lpAlpha_ * (monoSamples[i] - lpState_);
        const float cur = lpState_;

        if (inputSampleRate_ == kAnalysisRate) {
            buffer16k_.push_back(cur);
        } else {
            while (resamplePhase_ < 1.0) {
                const float interp = static_cast<float>(
                    prevInputSample_ + (cur - prevInputSample_) * resamplePhase_);
                buffer16k_.push_back(interp);
                resamplePhase_ += step;
            }
            resamplePhase_ -= 1.0;
        }
        prevInputSample_ = cur;
    }

    size_t consumed = 0;
    while (buffer16k_.size() - consumed >= kWindowSize) {
        const double centerSec =
            (static_cast<double>(totalFramesEmitted_ * kHopSize) + static_cast<double>(kWindowSize) * 0.5) /
            static_cast<double>(kAnalysisRate);
        outNewFrames.push_back(
            analyzeSingleWindow16k(buffer16k_.data() + consumed, kWindowSize, kHopSize, centerSec));
        consumed += kHopSize;
        ++totalFramesEmitted_;
    }

    if (consumed > 0) {
        buffer16k_.erase(buffer16k_.begin(), buffer16k_.begin() + static_cast<ptrdiff_t>(consumed));
    }
}

}  // namespace fem::dsp
