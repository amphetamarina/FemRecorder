#pragma once

#include <string>
#include <vector>

namespace fem::audio {

struct AudioBuffer {
    int sampleRate = 48000;
    std::vector<float> mono;

    double durationSec() const {
        return (sampleRate > 0) ? (static_cast<double>(mono.size()) / static_cast<double>(sampleRate)) : 0.0;
    }
};

bool saveWavPcm16(const std::wstring& path, const std::vector<float>& mono, int sampleRate, std::string* errOut = nullptr);
bool saveWavFloat32(const std::wstring& path, const std::vector<float>& mono, int sampleRate, std::string* errOut = nullptr);
bool loadWavMono(const std::wstring& path, AudioBuffer& outBuffer, std::string* errOut = nullptr);

}  // namespace fem::audio
