#pragma once

#include <cstddef>
#include <vector>

namespace fem::dsp {

// Pitch-preserving WSOLA (Waveform Similarity Overlap-Add) time-stretching.
// speed = 0.5 plays at half speed (2x duration) without changing pitch;
// speed = 2.0 plays at double speed (0.5x duration) without changing pitch.
std::vector<float> timeStretchWsola(
    const float* monoSamples,
    size_t count,
    int sampleRate,
    float speed);

// Seekable streaming WSOLA player for real-time audio playback at arbitrary speed.
class WsolaStream {
public:
    void configure(int sampleRate, float speed);
    void setSource(const float* monoSamples, size_t count, size_t startSample = 0);
    void seek(size_t sampleIndex);
    void setSpeed(float speed);

    // Produces up to outCount stretched mono samples into outBuffer.
    // Returns the number of samples produced (0 when end of source is reached).
    size_t read(float* outBuffer, size_t outCount);

    size_t sourcePosition() const { return static_cast<size_t>(anaPos_); }
    bool eof() const;

private:
    void synthesizeNextHop();

    int sampleRate_ = 48000;
    float speed_ = 1.0f;
    const float* source_ = nullptr;
    size_t sourceCount_ = 0;

    int winLen_ = 1200;     // ~25 ms, even
    int synHop_ = 600;      // winLen / 2
    int searchRadius_ = 384; // ~8 ms

    double anaPos_ = 0.0;
    int prevNaturalPos_ = 0;
    bool initialized_ = false;

    std::vector<float> hann_;
    std::vector<float> overlapTail_;
    std::vector<float> readyQueue_;
    size_t readyOffset_ = 0;
};

}  // namespace fem::dsp
