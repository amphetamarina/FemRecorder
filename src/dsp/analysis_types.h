#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace fem::dsp {

struct AnalysisFrame {
    double timeSec = 0.0;

    // Loudness & waveform envelope
    float rmsDb = -90.0f;      // -90 .. 0 dBFS
    float peakAmp = 0.0f;      // 0 .. 1 linear peak for compact waveform strip

    // Voicing decision
    bool voiced = false;

    // Pitch (F0)
    float pitchHz = 0.0f;          // 0 if unvoiced
    float pitchConfidence = 0.0f;  // 0 .. 1

    // Resonance (formants + composite vocal tract brightness)
    float f1Hz = 0.0f;
    float f2Hz = 0.0f;
    float f3Hz = 0.0f;
    float spectralCentroidHz = 0.0f;
    float resonanceIndex = 0.5f;   // 0 = dark/large vocal tract .. 1 = bright/small vocal tract

    // Vocal weight (glottal fold mass / closure)
    float h1MinusH2Db = 0.0f;           // Formant-corrected H1* - H2* (higher = lighter)
    float spectralTiltDbPerOct = -12.0f; // Harmonic slope (more negative = lighter)
    float vocalWeight = 0.5f;           // 0 = very light .. 1 = very heavy
    float hnrDb = 0.0f;                 // Harmonics-to-Noise Ratio (clarity vs breathiness)
};

struct AnalysisSummary {
    double durationSec = 0.0;
    double voicedDurationSec = 0.0;

    float medianPitchHz = 0.0f;
    float pitchP10Hz = 0.0f;
    float pitchP90Hz = 0.0f;
    float pitchRangeSemitones = 0.0f;

    float medianResonance = 0.5f;
    float medianF1Hz = 0.0f;
    float medianF2Hz = 0.0f;
    float medianF3Hz = 0.0f;

    float medianWeight = 0.5f;
    float medianH1H2Db = 0.0f;
    float medianTiltDbPerOct = -12.0f;
    float medianHnrDb = 0.0f;

    int voicedFrameCount = 0;
};

struct TargetRanges {
    // Pitch target band (Hz)
    float pitchMinHz = 180.0f;
    float pitchMaxHz = 260.0f;

    // Resonance target band (0 = dark .. 1 = bright)
    float resonanceMin = 0.58f;
    float resonanceMax = 0.88f;

    // Vocal weight target band (0 = light .. 1 = heavy)
    float weightMin = 0.12f;
    float weightMax = 0.45f;
};

struct AnalysisResult {
    int analysisSampleRate = 16000;
    double hopSec = 0.01;
    std::vector<AnalysisFrame> frames;
    AnalysisSummary summary;
};

std::string hzToNoteName(float hz);
float hzToSemitones(float hz);

}  // namespace fem::dsp
