#pragma once

#include <cstddef>
#include <vector>

namespace fem::dsp {

struct PitchEstimate {
    float frequencyHz = 0.0f;
    float confidence = 0.0f;  // 0 .. 1 (1 = perfectly periodic)
    bool voiced = false;
};

// YIN fundamental frequency estimator for speech (55 Hz .. 600 Hz).
PitchEstimate estimatePitchYin(
    const float* samples,
    size_t count,
    int sampleRate,
    float minHz = 55.0f,
    float maxHz = 600.0f,
    float threshold = 0.15f);

// Offline smoothing pass to remove single-frame glitches and octave-jump errors.
void smoothPitchContour(std::vector<float>& pitchHz, std::vector<bool>& voiced);

}  // namespace fem::dsp
