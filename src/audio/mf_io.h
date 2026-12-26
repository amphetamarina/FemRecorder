#pragma once

#include "audio/wav_io.h"

#include <string>

namespace fem::audio {

enum class AudioFileFormat {
    WavPcm16,
    WavFloat32,
    M4aAac,
};

// Loads WAV natively or MP3/M4A/FLAC/WMA via Windows Media Foundation as mono float audio.
bool loadAudioFileMono(const std::wstring& path, AudioBuffer& outBuffer, std::string* errOut = nullptr);

// Saves mono float audio as WAV (PCM16/Float32) or M4A/AAC via Windows Media Foundation.
bool saveAudioFile(
    const std::wstring& path,
    const std::vector<float>& mono,
    int sampleRate,
    AudioFileFormat format,
    int aacBitrate = 192000,
    std::string* errOut = nullptr);

}  // namespace fem::audio
