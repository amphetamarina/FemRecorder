#include "dsp/vocal_weight.h"
#include "dsp/fft.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace fem::dsp {

namespace {

constexpr double kPi = 3.14159265358979323846;

// Finds the peak magnitude (in dB) near targetHz within +/- toleranceHz using parabolic interpolation.
double measureHarmonicDb(
    const std::vector<double>& mag,
    double binHz,
    double targetHz,
    double toleranceHz) {
    const int lo = std::max(1, static_cast<int>(std::floor((targetHz - toleranceHz) / binHz)));
    const int hi = std::min(
        static_cast<int>(mag.size()) - 2,
        static_cast<int>(std::ceil((targetHz + toleranceHz) / binHz)));
    if (hi < lo) return -120.0;

    int bestBin = lo;
    double bestVal = mag[static_cast<size_t>(lo)];
    for (int b = lo + 1; b <= hi; ++b) {
        if (mag[static_cast<size_t>(b)] > bestVal) {
            bestVal = mag[static_cast<size_t>(b)];
            bestBin = b;
        }
    }

    // Parabolic refinement in log-magnitude domain
    const double y0 = 20.0 * std::log10(std::max(mag[static_cast<size_t>(bestBin - 1)], 1e-12));
    const double y1 = 20.0 * std::log10(std::max(mag[static_cast<size_t>(bestBin)], 1e-12));
    const double y2 = 20.0 * std::log10(std::max(mag[static_cast<size_t>(bestBin + 1)], 1e-12));
    const double denom = (y0 - 2.0 * y1 + y2);
    if (std::abs(denom) > 1e-9 && y1 >= y0 && y1 >= y2) {
        const double p = 0.5 * (y0 - y2) / denom;
        return y1 - 0.25 * (y0 - y2) * p;
    }
    return y1;
}

// Single-formant resonator transfer function boost (dB) at frequency f (Iseli et al. 2007).
double formantBoostDb(double f, double formantHz, double bandwidthHz, double sampleRate) {
    if (formantHz <= 100.0 || f <= 0.0) return 0.0;
    const double r = std::exp(-kPi * bandwidthHz / sampleRate);
    const double omegaF = 2.0 * kPi * formantHz / sampleRate;
    const double omega = 2.0 * kPi * f / sampleRate;

    const double num = (1.0 - 2.0 * r * std::cos(omegaF) + r * r);
    const double d1 = 1.0 - 2.0 * r * std::cos(omega - omegaF) + r * r;
    const double d2 = 1.0 - 2.0 * r * std::cos(omega + omegaF) + r * r;
    const double magSq = (num * num) / std::max(d1 * d2, 1e-12);
    return 10.0 * std::log10(std::max(magSq, 1e-12));
}

// Boersma autocorrelation Harmonics-to-Noise Ratio (dB) at pitch period tau0.
float computeHnrDb(const float* samples, size_t count, int sampleRate, float f0Hz) {
    if (f0Hz < 50.0f || count < 64) return 0.0f;
    const int lag = static_cast<int>(std::lround(static_cast<double>(sampleRate) / static_cast<double>(f0Hz)));
    if (lag < 2 || static_cast<size_t>(lag) >= count / 2) return 0.0f;

    // Search +/- 2 samples around lag for peak normalized autocorrelation
    const int loLag = std::max(2, lag - 2);
    const int hiLag = std::min(static_cast<int>(count / 2) - 1, lag + 2);

    double bestR = 0.0;
    for (int tau = loLag; tau <= hiLag; ++tau) {
        double num = 0.0;
        double e0 = 0.0;
        double e1 = 0.0;
        const size_t n = count - static_cast<size_t>(tau);
        for (size_t i = 0; i < n; ++i) {
            const double a = static_cast<double>(samples[i]);
            const double b = static_cast<double>(samples[i + static_cast<size_t>(tau)]);
            num += a * b;
            e0 += a * a;
            e1 += b * b;
        }
        const double denom = std::sqrt(e0 * e1);
        if (denom > 1e-12) {
            bestR = std::max(bestR, num / denom);
        }
    }

    bestR = std::clamp(bestR, 0.001, 0.999);
    const double hnr = 10.0 * std::log10(bestR / (1.0 - bestR));
    return static_cast<float>(std::clamp(hnr, -10.0, 35.0));
}

}  // namespace

VocalWeightEstimate estimateVocalWeight(
    const float* samples,
    size_t count,
    int sampleRate,
    float f0Hz,
    float f1Hz,
    float f2Hz) {
    VocalWeightEstimate out{};
    if (!samples || count < 128 || sampleRate < 8000 || f0Hz < 55.0f || f0Hz > 600.0f) {
        return out;
    }

    // Zero-padded 2048-point FFT for fine harmonic peak resolution (~7.8 Hz/bin at 16 kHz)
    size_t fftSize = 2048;
    while (fftSize < count && fftSize < 8192) {
        fftSize <<= 1;
    }
    const auto mag = computeMagnitudeSpectrum(samples, count, fftSize);
    const double binHz = static_cast<double>(sampleRate) / static_cast<double>(fftSize);
    const double tolHz = std::clamp(static_cast<double>(f0Hz) * 0.18, 12.0, 45.0);

    // Measure harmonic peaks up to min(4000 Hz, Nyquist - f0)
    const double maxFreq = std::min(4000.0, static_cast<double>(sampleRate) * 0.48);
    const int maxHarmonics = std::min(20, static_cast<int>(std::floor(maxFreq / static_cast<double>(f0Hz))));
    if (maxHarmonics < 3) {
        return out;
    }

    std::vector<double> octaves;
    std::vector<double> ampsDb;
    octaves.reserve(static_cast<size_t>(maxHarmonics));
    ampsDb.reserve(static_cast<size_t>(maxHarmonics));

    for (int k = 1; k <= maxHarmonics; ++k) {
        const double fk = static_cast<double>(k) * static_cast<double>(f0Hz);
        const double db = measureHarmonicDb(mag, binHz, fk, tolHz);
        octaves.push_back(std::log2(static_cast<double>(k)));
        ampsDb.push_back(db);
    }

    // Raw and formant-corrected H1* - H2*
    double h1 = ampsDb[0];
    double h2 = ampsDb[1];
    if (f1Hz >= 200.0f && f1Hz <= 1200.0f) {
        const double b1 = 80.0;
        h1 -= formantBoostDb(f0Hz, f1Hz, b1, sampleRate);
        h2 -= formantBoostDb(2.0 * f0Hz, f1Hz, b1, sampleRate);
    }
    if (f2Hz >= 650.0f && f2Hz <= 3200.0f) {
        const double b2 = 120.0;
        h1 -= formantBoostDb(f0Hz, f2Hz, b2, sampleRate);
        h2 -= formantBoostDb(2.0 * f0Hz, f2Hz, b2, sampleRate);
    }
    const double h1MinusH2 = std::clamp(h1 - h2, -15.0, 25.0);

    // Linear regression of harmonic amplitudes (dB) vs log2(k) -> spectral tilt (dB/octave)
    double sumX = 0.0, sumY = 0.0, sumXX = 0.0, sumXY = 0.0;
    const size_t m = octaves.size();
    for (size_t i = 0; i < m; ++i) {
        sumX += octaves[i];
        sumY += ampsDb[i];
        sumXX += octaves[i] * octaves[i];
        sumXY += octaves[i] * ampsDb[i];
    }
    const double denom = static_cast<double>(m) * sumXX - sumX * sumX;
    double slopeDbPerOct = -12.0;
    if (std::abs(denom) > 1e-9) {
        slopeDbPerOct = (static_cast<double>(m) * sumXY - sumX * sumY) / denom;
    }
    slopeDbPerOct = std::clamp(slopeDbPerOct, -30.0, 2.0);

    // Normalize both indicators to vocal weight [0 = very light .. 1 = very heavy]:
    // - Spectral tilt: -20 dB/oct (light, 0.0) .. -4 dB/oct (heavy, 1.0)
    // - H1* - H2*: +14 dB (light, 0.0) .. -4 dB (heavy, 1.0)
    const double tiltWeight = std::clamp((slopeDbPerOct - (-20.0)) / (-4.0 - (-20.0)), 0.0, 1.0);
    const double h1h2Weight = std::clamp((14.0 - h1MinusH2) / (14.0 - (-4.0)), 0.0, 1.0);

    out.h1MinusH2Db = static_cast<float>(h1MinusH2);
    out.spectralTiltDbPerOct = static_cast<float>(slopeDbPerOct);
    out.vocalWeight = static_cast<float>(std::clamp(0.65 * tiltWeight + 0.35 * h1h2Weight, 0.0, 1.0));
    out.hnrDb = computeHnrDb(samples, count, sampleRate, f0Hz);
    out.valid = true;
    return out;
}

}  // namespace fem::dsp
