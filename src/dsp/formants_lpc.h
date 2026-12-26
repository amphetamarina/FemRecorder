#pragma once

#include <cstddef>
#include <vector>

namespace fem::dsp {

struct FormantEstimate {
    float f1Hz = 0.0f;
    float f2Hz = 0.0f;
    float f3Hz = 0.0f;
    float spectralCentroidHz = 0.0f;
    float resonanceIndex = 0.5f;  // 0 = dark/large vocal tract .. 1 = bright/small vocal tract
    bool valid = false;
};

// Estimates F1, F2, F3 using pre-emphasized Burg LPC + Aberth-Ehrlich root finding,
// combined with mid-high spectral centroid into a stable resonance index (0..1).
// Expects samples at ~16 kHz (or any sampleRate >= 8000 Hz).
FormantEstimate estimateFormantsAndResonance(
    const float* samples,
    size_t count,
    int sampleRate);

// Offline median smoothing across adjacent voiced frames to remove single-frame formant swaps.
void smoothFormantTracks(
    std::vector<float>& f1Hz,
    std::vector<float>& f2Hz,
    std::vector<float>& f3Hz,
    std::vector<float>& resonanceIndex,
    const std::vector<bool>& voiced);

}  // namespace fem::dsp
