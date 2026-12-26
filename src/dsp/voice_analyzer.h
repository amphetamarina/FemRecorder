#pragma once

#include "dsp/analysis_types.h"

#include <cstddef>
#include <vector>

namespace fem::dsp {

// Resamples mono audio from inputSampleRate to targetSampleRate with anti-alias filtering.
std::vector<float> resampleMono(
    const float* samples,
    size_t count,
    int inputSampleRate,
    int targetSampleRate);

// Computes summary statistics from a sequence of analysis frames.
AnalysisSummary computeSummary(const std::vector<AnalysisFrame>& frames, double hopSec);

// Full-context offline analyzer (includes octave-error rejection and median smoothing).
AnalysisResult analyzeAudioBuffer(
    const float* monoSamples,
    size_t count,
    int sampleRate);

// Low-latency streaming analyzer for live visualization while recording.
class StreamingVoiceAnalyzer {
public:
    explicit StreamingVoiceAnalyzer(int inputSampleRate);

    void reset(int inputSampleRate);

    // Pushes a chunk of mono samples at inputSampleRate and appends any newly completed frames.
    void pushSamples(const float* monoSamples, size_t count, std::vector<AnalysisFrame>& outNewFrames);

    int analysisSampleRate() const { return kAnalysisRate; }
    double hopSec() const { return static_cast<double>(kHopSize) / static_cast<double>(kAnalysisRate); }

private:
    static constexpr int kAnalysisRate = 16000;
    static constexpr size_t kWindowSize = 640;  // 40 ms at 16 kHz
    static constexpr size_t kHopSize = 160;     // 10 ms at 16 kHz

    int inputSampleRate_ = 48000;
    double resamplePhase_ = 0.0;
    float prevInputSample_ = 0.0f;
    float lpState_ = 0.0f;
    float lpAlpha_ = 1.0f;
    std::vector<float> buffer16k_;
    size_t totalFramesEmitted_ = 0;
};

}  // namespace fem::dsp
