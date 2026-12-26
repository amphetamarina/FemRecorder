#pragma once

#include <complex>
#include <cstddef>
#include <vector>

namespace fem::dsp {

// In-place radix-2 Cooley-Tukey FFT. Size must be a power of 2.
void fftInPlace(std::vector<std::complex<double>>& data, bool inverse = false);

// Computes one-sided magnitude spectrum (size = fftSize/2 + 1) from real samples.
// Applies a Hann window and zero-pads to fftSize (power of 2).
std::vector<double> computeMagnitudeSpectrum(const float* samples, size_t count, size_t fftSize);

// Computes Hann window coefficients of length n.
std::vector<float> makeHannWindow(size_t n);

}  // namespace fem::dsp
