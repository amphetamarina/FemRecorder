#include "dsp/time_stretch.h"
#include "dsp/fft.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fem::dsp {

namespace {

int findBestWsolaOffset(
    const float* src,
    size_t srcCount,
    int targetStart,
    int refStart,
    int winLen,
    int searchRadius) {
    if (refStart < 0 || static_cast<size_t>(refStart + winLen) > srcCount) {
        return std::clamp(targetStart, 0, static_cast<int>(srcCount) - winLen);
    }

    const int lo = std::max(0, targetStart - searchRadius);
    const int hi = std::min(static_cast<int>(srcCount) - winLen, targetStart + searchRadius);
    if (hi <= lo) return std::clamp(targetStart, 0, std::max(0, static_cast<int>(srcCount) - winLen));

    // Downsample correlation check by step=2 for speed with negligible accuracy loss
    constexpr int kStep = 2;
    double bestCorr = -1e30;
    int bestPos = std::clamp(targetStart, lo, hi);

    // Precompute reference energy
    double refEnergy = 0.0;
    for (int i = 0; i < winLen; i += kStep) {
        const double r = static_cast<double>(src[refStart + i]);
        refEnergy += r * r;
    }
    if (refEnergy < 1e-10) {
        return bestPos;
    }

    for (int cand = lo; cand <= hi; cand += 2) {
        double dot = 0.0;
        double candEnergy = 0.0;
        for (int i = 0; i < winLen; i += kStep) {
            const double r = static_cast<double>(src[refStart + i]);
            const double c = static_cast<double>(src[cand + i]);
            dot += r * c;
            candEnergy += c * c;
        }
        const double norm = dot / std::sqrt(refEnergy * candEnergy + 1e-12);
        if (norm > bestCorr) {
            bestCorr = norm;
            bestPos = cand;
        }
    }
    return bestPos;
}

}  // namespace

void WsolaStream::configure(int sampleRate, float speed) {
    sampleRate_ = std::max(8000, sampleRate);
    speed_ = std::clamp(speed, 0.25f, 3.0f);

    // ~25 ms Hann window (even length so 50% overlap sums to 1.0)
    winLen_ = std::max(128, (static_cast<int>(sampleRate_ * 0.025) / 2) * 2);
    synHop_ = winLen_ / 2;
    searchRadius_ = std::max(32, static_cast<int>(sampleRate_ * 0.008));

    hann_ = makeHannWindow(static_cast<size_t>(winLen_));
    overlapTail_.assign(static_cast<size_t>(synHop_), 0.0f);
    readyQueue_.clear();
    readyOffset_ = 0;
    initialized_ = false;
}

void WsolaStream::setSource(const float* monoSamples, size_t count, size_t startSample) {
    source_ = monoSamples;
    sourceCount_ = count;
    seek(startSample);
}

void WsolaStream::seek(size_t sampleIndex) {
    anaPos_ = static_cast<double>(std::min(sampleIndex, sourceCount_));
    prevNaturalPos_ = static_cast<int>(anaPos_);
    std::fill(overlapTail_.begin(), overlapTail_.end(), 0.0f);
    readyQueue_.clear();
    readyOffset_ = 0;
    initialized_ = false;
}

void WsolaStream::setSpeed(float speed) {
    speed_ = std::clamp(speed, 0.25f, 3.0f);
}

bool WsolaStream::eof() const {
    if (!source_ || sourceCount_ == 0) return true;
    const bool queueEmpty = readyOffset_ >= readyQueue_.size();
    return queueEmpty && static_cast<size_t>(anaPos_) >= sourceCount_;
}

void WsolaStream::synthesizeNextHop() {
    if (!source_ || sourceCount_ == 0) return;

    // Reset queue buffer if fully consumed
    if (readyOffset_ >= readyQueue_.size()) {
        readyQueue_.clear();
        readyOffset_ = 0;
    }

    // Fast bit-exact path at 1.0x speed
    if (std::abs(speed_ - 1.0f) < 1e-3f) {
        const size_t pos = static_cast<size_t>(anaPos_);
        if (pos >= sourceCount_) return;
        const size_t avail = std::min(static_cast<size_t>(synHop_), sourceCount_ - pos);
        const size_t oldSize = readyQueue_.size();
        readyQueue_.resize(oldSize + avail);
        std::memcpy(readyQueue_.data() + oldSize, source_ + pos, avail * sizeof(float));
        anaPos_ += static_cast<double>(avail);
        prevNaturalPos_ = static_cast<int>(anaPos_);
        initialized_ = false;
        return;
    }

    if (static_cast<int>(sourceCount_) < winLen_) {
        // Very short clip fallback: pass through
        const size_t pos = static_cast<size_t>(anaPos_);
        if (pos >= sourceCount_) return;
        const size_t avail = sourceCount_ - pos;
        const size_t oldSize = readyQueue_.size();
        readyQueue_.resize(oldSize + avail);
        std::memcpy(readyQueue_.data() + oldSize, source_ + pos, avail * sizeof(float));
        anaPos_ = static_cast<double>(sourceCount_);
        return;
    }

    const int nominalStart = static_cast<int>(std::lround(anaPos_));
    if (nominalStart >= static_cast<int>(sourceCount_)) {
        return;
    }

    int chosenStart = std::clamp(nominalStart, 0, static_cast<int>(sourceCount_) - winLen_);
    if (initialized_) {
        chosenStart = findBestWsolaOffset(
            source_, sourceCount_, nominalStart, prevNaturalPos_, winLen_, searchRadius_);
    }

    const size_t oldSize = readyQueue_.size();
    readyQueue_.resize(oldSize + static_cast<size_t>(synHop_));

    if (!initialized_) {
        // First frame: fade in or copy first half directly and prime overlap tail
        for (int i = 0; i < synHop_; ++i) {
            readyQueue_[oldSize + static_cast<size_t>(i)] = source_[chosenStart + i];
            overlapTail_[static_cast<size_t>(i)] =
                source_[chosenStart + synHop_ + i] * hann_[static_cast<size_t>(synHop_ + i)];
        }
        initialized_ = true;
    } else {
        for (int i = 0; i < synHop_; ++i) {
            const float outSample =
                overlapTail_[static_cast<size_t>(i)] +
                source_[chosenStart + i] * hann_[static_cast<size_t>(i)];
            readyQueue_[oldSize + static_cast<size_t>(i)] = std::clamp(outSample, -1.0f, 1.0f);
            overlapTail_[static_cast<size_t>(i)] =
                source_[chosenStart + synHop_ + i] * hann_[static_cast<size_t>(synHop_ + i)];
        }
    }

    prevNaturalPos_ = chosenStart + synHop_;
    anaPos_ += static_cast<double>(synHop_) * static_cast<double>(speed_);
}

size_t WsolaStream::read(float* outBuffer, size_t outCount) {
    if (!outBuffer || outCount == 0 || !source_ || sourceCount_ == 0) {
        return 0;
    }

    size_t written = 0;
    while (written < outCount) {
        if (readyOffset_ >= readyQueue_.size()) {
            if (static_cast<size_t>(anaPos_) >= sourceCount_) {
                break;
            }
            synthesizeNextHop();
            if (readyOffset_ >= readyQueue_.size()) {
                break;
            }
        }
        const size_t avail = readyQueue_.size() - readyOffset_;
        const size_t take = std::min(avail, outCount - written);
        std::memcpy(outBuffer + written, readyQueue_.data() + readyOffset_, take * sizeof(float));
        readyOffset_ += take;
        written += take;
    }
    return written;
}

std::vector<float> timeStretchWsola(
    const float* monoSamples,
    size_t count,
    int sampleRate,
    float speed) {
    if (!monoSamples || count == 0 || sampleRate <= 0) return {};
    WsolaStream stream;
    stream.configure(sampleRate, speed);
    stream.setSource(monoSamples, count, 0);

    const size_t estLen = static_cast<size_t>(static_cast<double>(count) / std::clamp(speed, 0.25f, 3.0f)) + 4096;
    std::vector<float> out;
    out.reserve(estLen);

    float chunk[1024];
    while (true) {
        const size_t n = stream.read(chunk, 1024);
        if (n == 0) break;
        out.insert(out.end(), chunk, chunk + n);
    }
    return out;
}

}  // namespace fem::dsp
