#include "dsp/pitch_yin.h"
#include "dsp/analysis_types.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fem::dsp {

std::string hzToNoteName(float hz) {
    if (hz <= 20.0f) return "--";
    static constexpr const char* kNames[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    const double midi = 69.0 + 12.0 * std::log2(static_cast<double>(hz) / 440.0);
    const int rounded = static_cast<int>(std::lround(midi));
    const int noteIdx = ((rounded % 12) + 12) % 12;
    const int octave = (rounded / 12) - 1;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%s%d", kNames[noteIdx], octave);
    return std::string(buf);
}

float hzToSemitones(float hz) {
    if (hz <= 1.0f) return 0.0f;
    return static_cast<float>(69.0 + 12.0 * std::log2(static_cast<double>(hz) / 440.0));
}

PitchEstimate estimatePitchYin(
    const float* samples,
    size_t count,
    int sampleRate,
    float minHz,
    float maxHz,
    float threshold) {
    PitchEstimate result{};
    if (!samples || count < 64 || sampleRate <= 0) {
        return result;
    }

    const int minTau = std::max(2, static_cast<int>(std::floor(sampleRate / maxHz)));
    const int maxTau = std::min(
        static_cast<int>(count / 2) - 1,
        static_cast<int>(std::ceil(sampleRate / minHz)));
    if (maxTau <= minTau + 2) {
        return result;
    }

    // Remove DC offset to prevent bias in difference function
    double mean = 0.0;
    for (size_t i = 0; i < count; ++i) {
        mean += static_cast<double>(samples[i]);
    }
    mean /= static_cast<double>(count);

    std::vector<float> x(count);
    double energy = 0.0;
    for (size_t i = 0; i < count; ++i) {
        const float v = static_cast<float>(static_cast<double>(samples[i]) - mean);
        x[i] = v;
        energy += static_cast<double>(v) * static_cast<double>(v);
    }
    const double rms = std::sqrt(energy / static_cast<double>(count));
    if (rms < 1e-4) {
        return result;
    }

    const int windowLen = static_cast<int>(count) - maxTau;
    std::vector<double> diff(static_cast<size_t>(maxTau + 1), 0.0);

    for (int tau = 1; tau <= maxTau; ++tau) {
        double sum = 0.0;
        for (int j = 0; j < windowLen; ++j) {
            const double d = static_cast<double>(x[j]) - static_cast<double>(x[j + tau]);
            sum += d * d;
        }
        diff[static_cast<size_t>(tau)] = sum;
    }

    // Cumulative mean normalized difference function (CMNDF)
    std::vector<double> cmndf(static_cast<size_t>(maxTau + 1), 1.0);
    double runningSum = 0.0;
    for (int tau = 1; tau <= maxTau; ++tau) {
        runningSum += diff[static_cast<size_t>(tau)];
        if (runningSum > 1e-12) {
            cmndf[static_cast<size_t>(tau)] = diff[static_cast<size_t>(tau)] * tau / runningSum;
        } else {
            cmndf[static_cast<size_t>(tau)] = 1.0;
        }
    }

    // Absolute threshold search: pick the first dip below threshold
    int bestTau = -1;
    for (int tau = minTau; tau <= maxTau; ++tau) {
        if (cmndf[static_cast<size_t>(tau)] < threshold) {
            while (tau + 1 <= maxTau &&
                   cmndf[static_cast<size_t>(tau + 1)] < cmndf[static_cast<size_t>(tau)]) {
                ++tau;
            }
            bestTau = tau;
            break;
        }
    }

    // Fallback to global minimum if moderately periodic
    if (bestTau < 0) {
        double minVal = 1.0;
        for (int tau = minTau; tau <= maxTau; ++tau) {
            if (cmndf[static_cast<size_t>(tau)] < minVal) {
                minVal = cmndf[static_cast<size_t>(tau)];
                bestTau = tau;
            }
        }
        if (minVal > 0.35) {
            result.confidence = static_cast<float>(std::clamp(1.0 - minVal, 0.0, 1.0));
            return result;
        }
    }

    const double minCmndf = cmndf[static_cast<size_t>(bestTau)];

    // Parabolic interpolation around bestTau (minimum of quadratic through s0, s1, s2)
    double refinedTau = static_cast<double>(bestTau);
    if (bestTau > minTau && bestTau < maxTau) {
        const double s0 = cmndf[static_cast<size_t>(bestTau - 1)];
        const double s1 = cmndf[static_cast<size_t>(bestTau)];
        const double s2 = cmndf[static_cast<size_t>(bestTau + 1)];
        const double denom = 2.0 * (s0 - 2.0 * s1 + s2);
        if (std::abs(denom) > 1e-12) {
            const double delta = (s0 - s2) / denom;
            if (std::abs(delta) < 1.0) {
                refinedTau += delta;
            }
        }
    }

    const double freq = static_cast<double>(sampleRate) / refinedTau;
    if (freq < minHz || freq > maxHz) {
        return result;
    }

    result.frequencyHz = static_cast<float>(freq);
    result.confidence = static_cast<float>(std::clamp(1.0 - minCmndf, 0.0, 1.0));
    result.voiced = (minCmndf < 0.32);
    return result;
}

void smoothPitchContour(std::vector<float>& pitchHz, std::vector<bool>& voiced) {
    const size_t n = pitchHz.size();
    if (n < 5 || voiced.size() != n) return;

    // Step 1: Drop isolated 1-frame voiced islands (usually transient clicks)
    for (size_t i = 1; i + 1 < n; ++i) {
        if (voiced[i] && !voiced[i - 1] && !voiced[i + 1]) {
            voiced[i] = false;
            pitchHz[i] = 0.0f;
        }
    }

    // Step 2: Compute global voiced median for octave-error reference
    std::vector<float> allVoiced;
    allVoiced.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        if (voiced[i] && pitchHz[i] > 0.0f) {
            allVoiced.push_back(pitchHz[i]);
        }
    }
    if (allVoiced.size() < 5) return;
    std::nth_element(allVoiced.begin(), allVoiced.begin() + allVoiced.size() / 2, allVoiced.end());
    const float globalMed = allVoiced[allVoiced.size() / 2];

    // Step 3: Correct local octave halving/doubling relative to local +/-5 frame neighborhood
    std::vector<float> fixed = pitchHz;
    for (size_t i = 0; i < n; ++i) {
        if (!voiced[i] || pitchHz[i] <= 0.0f) continue;

        std::vector<float> neighbors;
        const size_t lo = (i > 5) ? i - 5 : 0;
        const size_t hi = std::min(n - 1, i + 5);
        for (size_t j = lo; j <= hi; ++j) {
            if (j != i && voiced[j] && pitchHz[j] > 0.0f) {
                neighbors.push_back(pitchHz[j]);
            }
        }
        float ref = globalMed;
        if (neighbors.size() >= 3) {
            std::nth_element(neighbors.begin(), neighbors.begin() + neighbors.size() / 2, neighbors.end());
            ref = neighbors[neighbors.size() / 2];
        }

        const float f = pitchHz[i];
        const float distOrig = std::abs(std::log2(f / ref));
        const float distHalf = std::abs(std::log2((f * 0.5f) / ref));
        const float distDouble = std::abs(std::log2((f * 2.0f) / ref));

        if (distHalf + 0.25f < distOrig && f * 0.5f >= 55.0f) {
            fixed[i] = f * 0.5f;
        } else if (distDouble + 0.25f < distOrig && f * 2.0f <= 600.0f) {
            fixed[i] = f * 2.0f;
        }
    }

    // Step 4: 3-point median filter within contiguous voiced segments
    std::vector<float> out = fixed;
    for (size_t i = 1; i + 1 < n; ++i) {
        if (voiced[i - 1] && voiced[i] && voiced[i + 1]) {
            float a = fixed[i - 1];
            float b = fixed[i];
            float c = fixed[i + 1];
            if (a > b) std::swap(a, b);
            if (b > c) std::swap(b, c);
            if (a > b) std::swap(a, b);
            out[i] = b;
        }
    }
    pitchHz = std::move(out);
}

}  // namespace fem::dsp
