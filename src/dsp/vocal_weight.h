#pragma once

#include <cstddef>

namespace fem::dsp {

struct VocalWeightEstimate {
    float h1MinusH2Db = 0.0f;           // Formant-corrected H1* - H2* (higher = lighter)
    float spectralTiltDbPerOct = -12.0f; // Harmonic slope (more negative = lighter)
    float vocalWeight = 0.5f;           // 0 = very light .. 1 = very heavy
    float hnrDb = 0.0f;                 // Harmonics-to-Noise Ratio (dB)
    bool valid = false;
};

// Estimates vocal weight (glottal fold mass / spectral slope) and HNR for a voiced frame.
VocalWeightEstimate estimateVocalWeight(
    const float* samples,
    size_t count,
    int sampleRate,
    float f0Hz,
    float f1Hz = 0.0f,
    float f2Hz = 0.0f);

}  // namespace fem::dsp
