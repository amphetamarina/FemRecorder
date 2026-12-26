#include "dsp/fft.h"

#include <algorithm>
#include <cmath>

namespace fem::dsp {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

void fftInPlace(std::vector<std::complex<double>>& data, bool inverse) {
    const size_t n = data.size();
    if (n <= 1) return;

    // Bit-reversal permutation
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(data[i], data[j]);
        }
    }

    // Iterative radix-2 butterflies
    for (size_t len = 2; len <= n; len <<= 1) {
        const double angle = 2.0 * kPi / static_cast<double>(len) * (inverse ? 1.0 : -1.0);
        const std::complex<double> wlen(std::cos(angle), std::sin(angle));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0, 0.0);
            const size_t half = len >> 1;
            for (size_t j = 0; j < half; ++j) {
                const auto u = data[i + j];
                const auto v = data[i + j + half] * w;
                data[i + j] = u + v;
                data[i + j + half] = u - v;
                w *= wlen;
            }
        }
    }

    if (inverse) {
        const double invN = 1.0 / static_cast<double>(n);
        for (auto& x : data) {
            x *= invN;
        }
    }
}

std::vector<float> makeHannWindow(size_t n) {
    std::vector<float> w(n, 1.0f);
    if (n <= 1) return w;
    const double denom = static_cast<double>(n - 1);
    for (size_t i = 0; i < n; ++i) {
        w[i] = static_cast<float>(0.5 * (1.0 - std::cos(2.0 * kPi * static_cast<double>(i) / denom)));
    }
    return w;
}

std::vector<double> computeMagnitudeSpectrum(const float* samples, size_t count, size_t fftSize) {
    std::vector<std::complex<double>> buf(fftSize, {0.0, 0.0});
    const size_t n = std::min(count, fftSize);
    if (n > 1) {
        const double denom = static_cast<double>(n - 1);
        for (size_t i = 0; i < n; ++i) {
            const double win = 0.5 * (1.0 - std::cos(2.0 * kPi * static_cast<double>(i) / denom));
            buf[i] = {static_cast<double>(samples[i]) * win, 0.0};
        }
    } else if (n == 1) {
        buf[0] = {static_cast<double>(samples[0]), 0.0};
    }

    fftInPlace(buf, false);

    const size_t numBins = fftSize / 2 + 1;
    std::vector<double> mag(numBins, 0.0);
    for (size_t i = 0; i < numBins; ++i) {
        mag[i] = std::abs(buf[i]);
    }
    return mag;
}

}  // namespace fem::dsp
