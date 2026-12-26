#include "audio/wav_io.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>

namespace fem::audio {

namespace {

template <typename T>
void writeLE(std::ofstream& out, T value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(T));
}

template <typename T>
bool readLE(std::ifstream& in, T& value) {
    return static_cast<bool>(in.read(reinterpret_cast<char*>(&value), sizeof(T)));
}

}  // namespace

bool saveWavPcm16(const std::wstring& path, const std::vector<float>& mono, int sampleRate, std::string* errOut) {
    if (sampleRate <= 0) {
        if (errOut) *errOut = "Invalid sample rate";
        return false;
    }

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        if (errOut) *errOut = "Failed to open WAV output file";
        return false;
    }

    const uint16_t channels = 1;
    const uint16_t bitsPerSample = 16;
    const uint16_t blockAlign = channels * (bitsPerSample / 8);
    const uint32_t byteRate = static_cast<uint32_t>(sampleRate) * blockAlign;
    const uint32_t dataSize = static_cast<uint32_t>(mono.size() * sizeof(int16_t));
    const uint32_t riffSize = 36 + dataSize;

    out.write("RIFF", 4);
    writeLE<uint32_t>(out, riffSize);
    out.write("WAVE", 4);

    out.write("fmt ", 4);
    writeLE<uint32_t>(out, 16);
    writeLE<uint16_t>(out, 1);  // PCM
    writeLE<uint16_t>(out, channels);
    writeLE<uint32_t>(out, static_cast<uint32_t>(sampleRate));
    writeLE<uint32_t>(out, byteRate);
    writeLE<uint16_t>(out, blockAlign);
    writeLE<uint16_t>(out, bitsPerSample);

    out.write("data", 4);
    writeLE<uint32_t>(out, dataSize);

    std::vector<int16_t> pcm(mono.size());
    for (size_t i = 0; i < mono.size(); ++i) {
        const float clamped = std::clamp(mono[i], -1.0f, 1.0f);
        pcm[i] = static_cast<int16_t>(std::lround(clamped * 32767.0f));
    }
    if (!pcm.empty()) {
        out.write(reinterpret_cast<const char*>(pcm.data()), static_cast<std::streamsize>(dataSize));
    }

    if (!out.good()) {
        if (errOut) *errOut = "Failed while writing WAV data";
        return false;
    }
    return true;
}

bool saveWavFloat32(const std::wstring& path, const std::vector<float>& mono, int sampleRate, std::string* errOut) {
    if (sampleRate <= 0) {
        if (errOut) *errOut = "Invalid sample rate";
        return false;
    }

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        if (errOut) *errOut = "Failed to open WAV output file";
        return false;
    }

    const uint16_t channels = 1;
    const uint16_t bitsPerSample = 32;
    const uint16_t blockAlign = channels * (bitsPerSample / 8);
    const uint32_t byteRate = static_cast<uint32_t>(sampleRate) * blockAlign;
    const uint32_t dataSize = static_cast<uint32_t>(mono.size() * sizeof(float));
    const uint32_t riffSize = 36 + dataSize;

    out.write("RIFF", 4);
    writeLE<uint32_t>(out, riffSize);
    out.write("WAVE", 4);

    out.write("fmt ", 4);
    writeLE<uint32_t>(out, 16);
    writeLE<uint16_t>(out, 3);  // IEEE float
    writeLE<uint16_t>(out, channels);
    writeLE<uint32_t>(out, static_cast<uint32_t>(sampleRate));
    writeLE<uint32_t>(out, byteRate);
    writeLE<uint16_t>(out, blockAlign);
    writeLE<uint16_t>(out, bitsPerSample);

    out.write("data", 4);
    writeLE<uint32_t>(out, dataSize);

    if (!mono.empty()) {
        out.write(reinterpret_cast<const char*>(mono.data()), static_cast<std::streamsize>(dataSize));
    }

    if (!out.good()) {
        if (errOut) *errOut = "Failed while writing float WAV data";
        return false;
    }
    return true;
}

bool loadWavMono(const std::wstring& path, AudioBuffer& outBuffer, std::string* errOut) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (errOut) *errOut = "Failed to open WAV file";
        return false;
    }

    char riff[4]{}, wave[4]{};
    uint32_t riffSize = 0;
    if (!in.read(riff, 4) || !readLE(in, riffSize) || !in.read(wave, 4) ||
        std::memcmp(riff, "RIFF", 4) != 0 || std::memcmp(wave, "WAVE", 4) != 0) {
        if (errOut) *errOut = "Not a valid RIFF/WAVE file";
        return false;
    }

    uint16_t audioFormat = 0;
    uint16_t channels = 0;
    uint32_t sampleRate = 0;
    uint16_t bitsPerSample = 0;
    bool hasFmt = false;
    bool hasData = false;
    std::vector<uint8_t> rawData;

    while (in.good() && !in.eof()) {
        char chunkId[4]{};
        uint32_t chunkSize = 0;
        if (!in.read(chunkId, 4) || !readLE(in, chunkSize)) {
            break;
        }

        if (std::memcmp(chunkId, "fmt ", 4) == 0 && chunkSize >= 16) {
            uint32_t byteRate = 0;
            uint16_t blockAlign = 0;
            readLE(in, audioFormat);
            readLE(in, channels);
            readLE(in, sampleRate);
            readLE(in, byteRate);
            readLE(in, blockAlign);
            readLE(in, bitsPerSample);

            if (audioFormat == 0xFFFE && chunkSize >= 40) {
                // WAVE_FORMAT_EXTENSIBLE: skip cbSize (2), validBits (2), channelMask (4), read subformat GUID first 2 bytes
                in.seekg(8, std::ios::cur);
                uint16_t subFormat = 0;
                readLE(in, subFormat);
                audioFormat = subFormat;
                in.seekg(static_cast<std::streamoff>(chunkSize - 26), std::ios::cur);
            } else if (chunkSize > 16) {
                in.seekg(static_cast<std::streamoff>(chunkSize - 16), std::ios::cur);
            }
            hasFmt = true;
        } else if (std::memcmp(chunkId, "data", 4) == 0) {
            rawData.resize(chunkSize);
            if (chunkSize > 0 && !in.read(reinterpret_cast<char*>(rawData.data()), chunkSize)) {
                if (errOut) *errOut = "Unexpected EOF while reading WAV data";
                return false;
            }
            hasData = true;
            break;
        } else {
            in.seekg(static_cast<std::streamoff>(chunkSize), std::ios::cur);
        }

        // RIFF chunks are 2-byte aligned
        if (chunkSize & 1) {
            in.seekg(1, std::ios::cur);
        }
    }

    if (!hasFmt || !hasData || channels == 0 || sampleRate == 0) {
        if (errOut) *errOut = "Incomplete WAV header or missing data chunk";
        return false;
    }

    const size_t bytesPerSample = bitsPerSample / 8;
    const size_t frameBytes = bytesPerSample * channels;
    if (frameBytes == 0) {
        if (errOut) *errOut = "Invalid WAV bitsPerSample";
        return false;
    }

    const size_t numFrames = rawData.size() / frameBytes;
    outBuffer.sampleRate = static_cast<int>(sampleRate);
    outBuffer.mono.assign(numFrames, 0.0f);

    const uint8_t* ptr = rawData.data();
    const float invCh = 1.0f / static_cast<float>(channels);

    for (size_t i = 0; i < numFrames; ++i) {
        float sum = 0.0f;
        for (uint16_t ch = 0; ch < channels; ++ch) {
            const uint8_t* sPtr = ptr + i * frameBytes + ch * bytesPerSample;
            if (audioFormat == 1 && bitsPerSample == 16) {
                int16_t v = 0;
                std::memcpy(&v, sPtr, 2);
                sum += static_cast<float>(v) / 32768.0f;
            } else if (audioFormat == 1 && bitsPerSample == 24) {
                int32_t v = (static_cast<int32_t>(sPtr[0])) |
                            (static_cast<int32_t>(sPtr[1]) << 8) |
                            (static_cast<int32_t>(static_cast<int8_t>(sPtr[2])) << 16);
                sum += static_cast<float>(v) / 8388608.0f;
            } else if (audioFormat == 1 && bitsPerSample == 32) {
                int32_t v = 0;
                std::memcpy(&v, sPtr, 4);
                sum += static_cast<float>(v) / 2147483648.0f;
            } else if (audioFormat == 3 && bitsPerSample == 32) {
                float v = 0.0f;
                std::memcpy(&v, sPtr, 4);
                sum += v;
            } else {
                if (errOut) *errOut = "Unsupported WAV sample format";
                return false;
            }
        }
        outBuffer.mono[i] = std::clamp(sum * invCh, -1.0f, 1.0f);
    }

    return true;
}

}  // namespace fem::audio
