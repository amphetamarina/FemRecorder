#include "dsp/formants_lpc.h"
#include "dsp/fft.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace fem::dsp {

namespace {

constexpr double kPi = 3.14159265358979323846;

// Computes Burg LPC coefficients a[0..order] with a[0] = 1.0
// such that the prediction error polynomial is A(z) = sum_{k=0..p} a[k] z^{-k}.
std::vector<double> computeBurgLpc(const std::vector<double>& x, int order) {
    const size_t n = x.size();
    std::vector<double> a(static_cast<size_t>(order + 1), 0.0);
    a[0] = 1.0;
    if (n <= static_cast<size_t>(order + 2)) {
        return a;
    }

    std::vector<double> ef(x);
    std::vector<double> eb(x);
    std::vector<double> aPrev(static_cast<size_t>(order + 1), 0.0);

    for (int m = 1; m <= order; ++m) {
        double num = 0.0;
        double den = 0.0;
        for (size_t i = static_cast<size_t>(m); i < n; ++i) {
            num += ef[i] * eb[i - 1];
            den += ef[i] * ef[i] + eb[i - 1] * eb[i - 1];
        }
        if (den < 1e-18) {
            break;
        }
        const double k = -2.0 * num / den;
        if (std::abs(k) >= 0.9999) {
            break;
        }

        aPrev = a;
        a[static_cast<size_t>(m)] = k;
        for (int i = 1; i < m; ++i) {
            a[static_cast<size_t>(i)] =
                aPrev[static_cast<size_t>(i)] + k * aPrev[static_cast<size_t>(m - i)];
        }

        // Update forward and backward prediction errors in reverse order
        for (size_t i = n - 1; i >= static_cast<size_t>(m); --i) {
            const double efOld = ef[i];
            const double ebOld = eb[i - 1];
            ef[i] = efOld + k * ebOld;
            eb[i] = ebOld + k * efOld;
            if (i == static_cast<size_t>(m)) break;
        }
    }

    return a;
}

// Finds all roots of monic polynomial P(z) = z^p + a[1]z^{p-1} + ... + a[p]
// using Aberth-Ehrlich iteration.
std::vector<std::complex<double>> findPolynomialRoots(const std::vector<double>& a) {
    const int deg = static_cast<int>(a.size()) - 1;
    std::vector<std::complex<double>> roots;
    if (deg <= 0) return roots;

    // Initial guesses distributed on an asymmetric circle inside the unit disk
    roots.resize(static_cast<size_t>(deg));
    const double radius = 0.88;
    for (int i = 0; i < deg; ++i) {
        const double angle = 2.0 * kPi * (static_cast<double>(i) + 0.13) / static_cast<double>(deg);
        roots[static_cast<size_t>(i)] = std::polar(radius + 0.03 * (i % 3), angle);
    }

    constexpr int kMaxIter = 40;
    for (int iter = 0; iter < kMaxIter; ++iter) {
        double maxStep = 0.0;
        for (int i = 0; i < deg; ++i) {
            const auto z = roots[static_cast<size_t>(i)];

            // Horner evaluation of P(z) and P'(z)
            std::complex<double> pVal(a[0], 0.0);
            std::complex<double> pDeriv(0.0, 0.0);
            for (int k = 1; k <= deg; ++k) {
                pDeriv = pDeriv * z + pVal;
                pVal = pVal * z + a[static_cast<size_t>(k)];
            }

            if (std::abs(pVal) < 1e-12) continue;

            std::complex<double> newton =
                (std::abs(pDeriv) > 1e-14) ? (pVal / pDeriv) : std::complex<double>(0.0, 0.0);

            std::complex<double> sum(0.0, 0.0);
            for (int j = 0; j < deg; ++j) {
                if (j == i) continue;
                const auto diff = z - roots[static_cast<size_t>(j)];
                if (std::abs(diff) > 1e-14) {
                    sum += 1.0 / diff;
                }
            }

            const auto denom = std::complex<double>(1.0, 0.0) - newton * sum;
            std::complex<double> step =
                (std::abs(denom) > 1e-14) ? (newton / denom) : newton;

            roots[static_cast<size_t>(i)] -= step;
            maxStep = std::max(maxStep, std::abs(step));
        }
        if (maxStep < 1e-8) {
            break;
        }
    }
    return roots;
}

float computeBandCentroid(const float* samples, size_t count, int sampleRate) {
    size_t fftSize = 512;
    while (fftSize < count && fftSize < 2048) {
        fftSize <<= 1;
    }
    const auto mag = computeMagnitudeSpectrum(samples, count, fftSize);
    const double binHz = static_cast<double>(sampleRate) / static_cast<double>(fftSize);
    const size_t minBin = static_cast<size_t>(std::max(1.0, std::floor(600.0 / binHz)));
    const size_t maxBin = std::min(mag.size() - 1, static_cast<size_t>(std::ceil(5000.0 / binHz)));

    double weighted = 0.0;
    double total = 0.0;
    for (size_t b = minBin; b <= maxBin; ++b) {
        const double f = static_cast<double>(b) * binHz;
        const double power = mag[b] * mag[b];
        weighted += f * power;
        total += power;
    }
    if (total < 1e-12) return 0.0f;
    return static_cast<float>(weighted / total);
}

void medianSmoothTrack(std::vector<float>& values, const std::vector<bool>& voiced) {
    const size_t n = values.size();
    if (n < 5) return;
    std::vector<float> out = values;
    for (size_t i = 0; i < n; ++i) {
        if (!voiced[i] || values[i] <= 0.0f) continue;
        float buf[5];
        int cnt = 0;
        const size_t lo = (i >= 2) ? i - 2 : 0;
        const size_t hi = std::min(n - 1, i + 2);
        for (size_t j = lo; j <= hi; ++j) {
            if (voiced[j] && values[j] > 0.0f) {
                buf[cnt++] = values[j];
            }
        }
        if (cnt >= 3) {
            std::sort(buf, buf + cnt);
            out[i] = buf[cnt / 2];
        }
    }
    values = std::move(out);
}

}  // namespace

FormantEstimate estimateFormantsAndResonance(
    const float* samples,
    size_t count,
    int sampleRate) {
    FormantEstimate out{};
    if (!samples || count < 128 || sampleRate < 8000) {
        return out;
    }

    out.spectralCentroidHz = computeBandCentroid(samples, count, sampleRate);

    // Downsample to 11000 Hz (5500 Hz Nyquist, matching Praat's feminine-voice formant ceiling)
    // so Burg LPC order 12 allocates ~1 pole pair per vocal-tract formant without fitting F0 harmonics.
    constexpr double kLpcRate = 11000.0;
    std::vector<double> lpcSig;
    double effectiveRate = static_cast<double>(sampleRate);

    if (static_cast<double>(sampleRate) > kLpcRate + 100.0) {
        // 15-tap Hamming-windowed sinc anti-alias filter before decimation
        constexpr int kHalf = 7;
        constexpr int kTaps = 2 * kHalf + 1;
        const double fc = 0.46 * kLpcRate / static_cast<double>(sampleRate);
        double kern[kTaps];
        double kSum = 0.0;
        for (int i = 0; i < kTaps; ++i) {
            const int n = i - kHalf;
            const double sinc = (n == 0) ? (2.0 * fc) : (std::sin(2.0 * kPi * fc * n) / (kPi * n));
            const double win = 0.54 - 0.46 * std::cos(2.0 * kPi * i / (kTaps - 1));
            kern[i] = sinc * win;
            kSum += kern[i];
        }
        for (double& k : kern) k /= kSum;

        std::vector<double> filtered(count, 0.0);
        for (size_t i = 0; i < count; ++i) {
            double acc = 0.0;
            for (int t = -kHalf; t <= kHalf; ++t) {
                const ptrdiff_t idx = std::clamp(
                    static_cast<ptrdiff_t>(i) + t,
                    static_cast<ptrdiff_t>(0),
                    static_cast<ptrdiff_t>(count - 1));
                acc += static_cast<double>(samples[idx]) * kern[t + kHalf];
            }
            filtered[i] = acc;
        }

        const double ratio = static_cast<double>(sampleRate) / kLpcRate;
        const size_t outN = static_cast<size_t>(std::floor(static_cast<double>(count) / ratio));
        lpcSig.resize(outN, 0.0);
        for (size_t i = 0; i < outN; ++i) {
            const double pos = static_cast<double>(i) * ratio;
            const size_t idx = static_cast<size_t>(pos);
            const double frac = pos - static_cast<double>(idx);
            const double s0 = filtered[std::min(idx, count - 1)];
            const double s1 = filtered[std::min(idx + 1, count - 1)];
            lpcSig[i] = s0 + (s1 - s0) * frac;
        }
        effectiveRate = kLpcRate;
    } else {
        lpcSig.resize(count);
        for (size_t i = 0; i < count; ++i) lpcSig[i] = static_cast<double>(samples[i]);
    }

    // Stage 1 pre-emphasis (0.97) to remove ~6 dB/oct glottal slope
    const size_t m = lpcSig.size();
    std::vector<double> pre1(m, 0.0);
    pre1[0] = lpcSig[0];
    for (size_t i = 1; i < m; ++i) {
        pre1[i] = lpcSig[i] - 0.97 * lpcSig[i - 1];
    }

    // Stage 2 adaptive pre-emphasis for light/steep-tilt voices (e.g., feminine light weight
    // where glottal slope is -12 to -18 dB/oct and a single pre-emphasis leaves excess low-freq tilt)
    double r0 = 0.0, r1 = 0.0;
    for (size_t i = 1; i < m; ++i) {
        r0 += pre1[i] * pre1[i];
        r1 += pre1[i] * pre1[i - 1];
    }
    const double alpha2 = (r0 > 1e-12 && (r1 / r0) > 0.35) ? std::clamp(r1 / r0, 0.0, 0.90) : 0.0;

    std::vector<double> pre(m, 0.0);
    const double denom = static_cast<double>(std::max<size_t>(1, m - 1));
    pre[0] = pre1[0];
    for (size_t i = 1; i < m; ++i) {
        const double y = pre1[i] - alpha2 * pre1[i - 1];
        const double win = 0.5 * (1.0 - std::cos(2.0 * kPi * static_cast<double>(i) / denom));
        pre[i] = y * win;
    }

    // Order 12 at 11 kHz -> 6 complex pole pairs covering F1..F5 cleanly
    const int order = 12;
    const auto lpc = computeBurgLpc(pre, order);
    const auto roots = findPolynomialRoots(lpc);

    struct Candidate {
        double freq;
        double bw;
    };
    std::vector<Candidate> strictCandidates;
    std::vector<Candidate> relaxedCandidates;

    for (const auto& z : roots) {
        if (z.imag() <= 1e-6) continue;
        const double r = std::abs(z);
        if (r <= 0.1 || r >= 1.02) continue;
        const double freq = std::atan2(z.imag(), z.real()) * effectiveRate / (2.0 * kPi);
        const double bw = (r < 1.0) ? (-effectiveRate / kPi * std::log(r)) : 50.0;
        if (freq >= 250.0 && freq <= 4800.0) {
            if (bw < 650.0) {
                strictCandidates.push_back({freq, bw});
            }
            if (bw < 1100.0) {
                relaxedCandidates.push_back({freq, bw});
            }
        }
    }

    auto& cands = (strictCandidates.size() >= 3) ? strictCandidates : relaxedCandidates;
    std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) {
        return a.freq < b.freq;
    });

    // Assign F1, F2, F3 with physiological speech ranges
    double f1 = 0.0, f2 = 0.0, f3 = 0.0;
    for (const auto& c : cands) {
        if (f1 == 0.0 && c.freq >= 250.0 && c.freq <= 1150.0) {
            f1 = c.freq;
        } else if (f2 == 0.0 && c.freq >= std::max(700.0, f1 + 220.0) && c.freq <= 3200.0) {
            f2 = c.freq;
        } else if (f3 == 0.0 && c.freq >= std::max(1850.0, f2 + 300.0) && c.freq <= 4600.0) {
            f3 = c.freq;
            break;
        }
    }

    out.f1Hz = static_cast<float>(f1);
    out.f2Hz = static_cast<float>(f2);
    out.f3Hz = static_cast<float>(f3);

    // Normalized spectral brightness from 600..5000 Hz centroid (1150 Hz dark -> 2700 Hz bright)
    const double centroidNorm = std::clamp((static_cast<double>(out.spectralCentroidHz) - 1150.0) / 1550.0, 0.0, 1.0);

    // Log-formant scale factor relative to neutral adult vocal tract (F1=500, F2=1500, F3=2500 Hz).
    // Shrinking vocal tract length scales all formants proportionally; F3 carries highest weight
    // because it is less vowel-dependent than F1/F2.
    double logScaleSum = 0.0;
    double weightSum = 0.0;
    if (f1 > 0.0) {
        logScaleSum += std::log2(f1 / 500.0) * 0.20;
        weightSum += 0.20;
    }
    if (f2 > 0.0) {
        logScaleSum += std::log2(f2 / 1500.0) * 0.30;
        weightSum += 0.30;
    }
    if (f3 > 0.0) {
        logScaleSum += std::log2(f3 / 2500.0) * 0.50;
        weightSum += 0.50;
    }

    if (weightSum > 0.3) {
        const double logScale = logScaleSum / weightSum;
        // Map [-0.30 octaves (dark) .. +0.35 octaves (bright)] -> [0.0 .. 1.0]
        const double formantNorm = std::clamp((logScale - (-0.30)) / (0.35 - (-0.30)), 0.0, 1.0);
        out.resonanceIndex = static_cast<float>(std::clamp(0.75 * formantNorm + 0.25 * centroidNorm, 0.0, 1.0));
        out.valid = true;
    } else if (out.spectralCentroidHz > 0.0f) {
        out.resonanceIndex = static_cast<float>(centroidNorm);
        out.valid = true;
    }

    return out;
}

void smoothFormantTracks(
    std::vector<float>& f1Hz,
    std::vector<float>& f2Hz,
    std::vector<float>& f3Hz,
    std::vector<float>& resonanceIndex,
    const std::vector<bool>& voiced) {
    medianSmoothTrack(f1Hz, voiced);
    medianSmoothTrack(f2Hz, voiced);
    medianSmoothTrack(f3Hz, voiced);
    medianSmoothTrack(resonanceIndex, voiced);
}

}  // namespace fem::dsp
