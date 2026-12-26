#include "dsp/formants_lpc.h"
#include "dsp/pitch_yin.h"
#include "dsp/time_stretch.h"
#include "dsp/vocal_weight.h"
#include "dsp/voice_analyzer.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

// Generates a harmonic glottal pulse train with controllable spectral tilt (dB/octave).
std::vector<float> makeGlottalTrain(
    double f0Hz,
    double tiltDbPerOct,
    int sampleRate,
    double durationSec,
    float noiseStd = 0.0f) {
    const size_t n = static_cast<size_t>(sampleRate * durationSec);
    std::vector<float> out(n, 0.0f);
    const int maxK = static_cast<int>(std::floor((sampleRate * 0.45) / f0Hz));

    for (int k = 1; k <= maxK; ++k) {
        const double amp = std::pow(10.0, (tiltDbPerOct * std::log2(static_cast<double>(k))) / 20.0);
        const double phase = 0.37 * k;
        for (size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(i) / static_cast<double>(sampleRate);
            out[i] += static_cast<float>(amp * std::sin(2.0 * kPi * f0Hz * k * t + phase));
        }
    }

    if (noiseStd > 0.0f) {
        std::mt19937 rng(42);
        std::normal_distribution<float> dist(0.0f, noiseStd);
        for (float& s : out) s += dist(rng);
    }

    // Normalize peak to 0.5
    float peak = 0.0f;
    for (float s : out) peak = std::max(peak, std::abs(s));
    if (peak > 1e-6f) {
        for (float& s : out) s *= (0.5f / peak);
    }
    return out;
}

// Applies a cascade of 2-pole resonators (synthetic vocal tract formants F1, F2, F3).
std::vector<float> applyFormantCascade(
    const std::vector<float>& input,
    int sampleRate,
    const std::vector<std::pair<double, double>>& formantsHzBw) {
    std::vector<float> sig = input;
    for (const auto& [freq, bw] : formantsHzBw) {
        const double r = std::exp(-kPi * bw / static_cast<double>(sampleRate));
        const double omega = 2.0 * kPi * freq / static_cast<double>(sampleRate);
        const double a1 = -2.0 * r * std::cos(omega);
        const double a2 = r * r;
        const double gain = 1.0 + a1 + a2;

        std::vector<float> y(sig.size(), 0.0f);
        double y1 = 0.0, y2 = 0.0;
        for (size_t i = 0; i < sig.size(); ++i) {
            const double out = gain * static_cast<double>(sig[i]) - a1 * y1 - a2 * y2;
            y2 = y1;
            y1 = out;
            y[i] = static_cast<float>(out);
        }
        sig = std::move(y);
    }

    float peak = 0.0f;
    for (float s : sig) peak = std::max(peak, std::abs(s));
    if (peak > 1e-6f) {
        for (float& s : sig) s *= (0.5f / peak);
    }
    return sig;
}

int gFailures = 0;

void expect(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++gFailures;
    } else {
        std::printf("PASS: %s\n", msg);
    }
}

void testPitchAccuracy() {
    constexpr int kSr = 16000;
    const double testFreqs[] = {110.0, 165.0, 220.0, 261.63, 330.0};
    for (double f0 : testFreqs) {
        auto sig = makeGlottalTrain(f0, -10.0, kSr, 0.15);
        auto est = fem::dsp::estimatePitchYin(sig.data() + 400, 640, kSr);
        const double err = std::abs(est.frequencyHz - f0);
        char buf[128];
        std::snprintf(buf, sizeof(buf), "YIN pitch %.2f Hz -> got %.2f Hz (err %.2f Hz)", f0, est.frequencyHz, err);
        expect(est.voiced && err < 1.5, buf);
    }

    // Pure white noise should be rejected as unvoiced
    std::mt19937 rng(123);
    std::normal_distribution<float> dist(0.0f, 0.2f);
    std::vector<float> noise(640);
    for (float& s : noise) s = dist(rng);
    auto noiseEst = fem::dsp::estimatePitchYin(noise.data(), noise.size(), kSr);
    expect(!noiseEst.voiced, "YIN rejects unvoiced white noise");
}

void testFormantsAndResonance() {
    constexpr int kSr = 16000;
    // Larger vocal tract (dark /a/): F1=650, F2=1080, F3=2400
    auto darkSrc = makeGlottalTrain(120.0, -10.0, kSr, 0.25);
    auto darkVowel = applyFormantCascade(darkSrc, kSr, {{650.0, 70.0}, {1080.0, 90.0}, {2400.0, 120.0}});
    auto darkEst = fem::dsp::estimateFormantsAndResonance(darkVowel.data() + 1000, 640, kSr);

    // Smaller vocal tract (bright /a/): F1=820, F2=1420, F3=3050
    auto brightSrc = makeGlottalTrain(210.0, -12.0, kSr, 0.25);
    auto brightVowel = applyFormantCascade(brightSrc, kSr, {{820.0, 80.0}, {1420.0, 100.0}, {3050.0, 140.0}});
    auto brightEst = fem::dsp::estimateFormantsAndResonance(brightVowel.data() + 1000, 640, kSr);

    char buf[200];
    std::snprintf(
        buf, sizeof(buf),
        "Resonance dark (%.2f, F1=%.0f F2=%.0f F3=%.0f) < bright (%.2f, F1=%.0f F2=%.0f F3=%.0f)",
        darkEst.resonanceIndex, darkEst.f1Hz, darkEst.f2Hz, darkEst.f3Hz,
        brightEst.resonanceIndex, brightEst.f1Hz, brightEst.f2Hz, brightEst.f3Hz);
    expect(darkEst.valid && brightEst.valid && brightEst.resonanceIndex > darkEst.resonanceIndex + 0.15f, buf);
}

void testVocalWeightAndHnr() {
    constexpr int kSr = 16000;
    auto heavy = makeGlottalTrain(180.0, -6.0, kSr, 0.2);
    auto mid = makeGlottalTrain(180.0, -12.0, kSr, 0.2);
    auto light = makeGlottalTrain(180.0, -18.0, kSr, 0.2);
    auto breathy = makeGlottalTrain(180.0, -16.0, kSr, 0.2, 0.35f);

    auto wHeavy = fem::dsp::estimateVocalWeight(heavy.data() + 600, 640, kSr, 180.0f);
    auto wMid = fem::dsp::estimateVocalWeight(mid.data() + 600, 640, kSr, 180.0f);
    auto wLight = fem::dsp::estimateVocalWeight(light.data() + 600, 640, kSr, 180.0f);
    auto wBreathy = fem::dsp::estimateVocalWeight(breathy.data() + 600, 640, kSr, 180.0f);

    char buf[200];
    std::snprintf(
        buf, sizeof(buf),
        "Weight ordering: heavy(%.2f) > mid(%.2f) > light(%.2f)",
        wHeavy.vocalWeight, wMid.vocalWeight, wLight.vocalWeight);
    expect(wHeavy.vocalWeight > wMid.vocalWeight && wMid.vocalWeight > wLight.vocalWeight, buf);

    std::snprintf(
        buf, sizeof(buf),
        "HNR separates clear light (%.1f dB) from breathy (%.1f dB)",
        wLight.hnrDb, wBreathy.hnrDb);
    expect(wLight.hnrDb > wBreathy.hnrDb + 5.0f, buf);
}

void testWsolaPitchPreservation() {
    constexpr int kSr = 48000;
    auto sig = makeGlottalTrain(220.0, -12.0, kSr, 0.5);

    auto slow = fem::dsp::timeStretchWsola(sig.data(), sig.size(), kSr, 0.5f);
    auto fast = fem::dsp::timeStretchWsola(sig.data(), sig.size(), kSr, 1.5f);

    const double slowRatio = static_cast<double>(slow.size()) / static_cast<double>(sig.size());
    const double fastRatio = static_cast<double>(fast.size()) / static_cast<double>(sig.size());
    expect(std::abs(slowRatio - 2.0) < 0.12, "WSOLA 0.5x doubles duration");
    expect(std::abs(fastRatio - (1.0 / 1.5)) < 0.12, "WSOLA 1.5x shortens duration");

    // Verify pitch remains ~220 Hz after stretching
    auto slow16k = fem::dsp::resampleMono(slow.data(), slow.size(), kSr, 16000);
    auto fast16k = fem::dsp::resampleMono(fast.data(), fast.size(), kSr, 16000);
    auto pSlow = fem::dsp::estimatePitchYin(slow16k.data() + slow16k.size() / 2, 640, 16000);
    auto pFast = fem::dsp::estimatePitchYin(fast16k.data() + fast16k.size() / 2, 640, 16000);

    char buf[160];
    std::snprintf(buf, sizeof(buf), "WSOLA preserves 220 Hz pitch: slow=%.1f Hz, fast=%.1f Hz",
                  pSlow.frequencyHz, pFast.frequencyHz);
    expect(pSlow.voiced && pFast.voiced &&
           std::abs(pSlow.frequencyHz - 220.0f) < 4.0f &&
           std::abs(pFast.frequencyHz - 220.0f) < 4.0f, buf);
}

void testBatchAndStreamingConsistency() {
    constexpr int kSr = 48000;
    auto sig = makeGlottalTrain(215.0, -14.0, kSr, 0.4);
    auto vowel = applyFormantCascade(sig, kSr, {{780.0, 80.0}, {1380.0, 100.0}, {2950.0, 130.0}});

    auto batch = fem::dsp::analyzeAudioBuffer(vowel.data(), vowel.size(), kSr);
    expect(batch.summary.voicedFrameCount > 15, "Batch analyzer detects voiced frames");
    expect(std::abs(batch.summary.medianPitchHz - 215.0f) < 3.0f, "Batch median pitch matches 215 Hz");

    fem::dsp::StreamingVoiceAnalyzer streamer(kSr);
    std::vector<fem::dsp::AnalysisFrame> streamFrames;
    constexpr size_t kChunk = 480;  // 10 ms chunks
    for (size_t off = 0; off < vowel.size(); off += kChunk) {
        const size_t n = std::min(kChunk, vowel.size() - off);
        streamer.pushSamples(vowel.data() + off, n, streamFrames);
    }
    auto streamSummary = fem::dsp::computeSummary(streamFrames, streamer.hopSec());
    expect(streamSummary.voicedFrameCount > 15, "Streaming analyzer emits voiced frames");
    expect(std::abs(streamSummary.medianPitchHz - 215.0f) < 4.0f, "Streaming median pitch matches 215 Hz");
}

}  // namespace

int main() {
    testPitchAccuracy();
    testFormantsAndResonance();
    testVocalWeightAndHnr();
    testWsolaPitchPreservation();
    testBatchAndStreamingConsistency();

    if (gFailures == 0) {
        std::printf("\nAll DSP tests passed.\n");
        return 0;
    }
    std::fprintf(stderr, "\n%d DSP test(s) failed.\n", gFailures);
    return 1;
}
