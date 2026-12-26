#include "audio/mf_io.h"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace fem::audio {

namespace {

using Microsoft::WRL::ComPtr;

bool hasExtension(const std::wstring& path, const wchar_t* ext) {
    const size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring suffix = path.substr(dot);
    for (wchar_t& c : suffix) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return suffix == ext;
}

struct ScopedMfStartup {
    bool ok = false;
    ScopedMfStartup() {
        ok = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    }
    ~ScopedMfStartup() {
        if (ok) MFShutdown();
    }
};

}  // namespace

bool loadAudioFileMono(const std::wstring& path, AudioBuffer& outBuffer, std::string* errOut) {
    // Fast native path for WAV files
    if (hasExtension(path, L".wav")) {
        if (loadWavMono(path, outBuffer, errOut)) {
            return true;
        }
    }

    ScopedMfStartup mf;
    if (!mf.ok) {
        if (errOut) *errOut = "MFStartup failed";
        return false;
    }

    ComPtr<IMFSourceReader> reader;
    HRESULT hr = MFCreateSourceReaderFromURL(path.c_str(), nullptr, &reader);
    if (FAILED(hr)) {
        if (errOut) *errOut = "Media Foundation failed to open audio file";
        return false;
    }

    // Request uncompressed IEEE float PCM
    ComPtr<IMFMediaType> partialType;
    hr = MFCreateMediaType(&partialType);
    if (FAILED(hr)) return false;
    partialType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    partialType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);

    hr = reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, partialType.Get());
    if (FAILED(hr)) {
        if (errOut) *errOut = "Failed to configure Media Foundation float decoder";
        return false;
    }

    ComPtr<IMFMediaType> actualType;
    hr = reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), &actualType);
    if (FAILED(hr)) return false;

    UINT32 channels = 1;
    UINT32 sampleRate = 48000;
    actualType->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels);
    actualType->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sampleRate);
    if (channels == 0) channels = 1;

    outBuffer.sampleRate = static_cast<int>(sampleRate);
    outBuffer.mono.clear();

    const float invCh = 1.0f / static_cast<float>(channels);

    while (true) {
        DWORD streamFlags = 0;
        ComPtr<IMFSample> sample;
        hr = reader->ReadSample(
            static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM),
            0, nullptr, &streamFlags, nullptr, &sample);
        if (FAILED(hr)) {
            if (errOut) *errOut = "Media Foundation ReadSample failed";
            return false;
        }
        if (streamFlags & MF_SOURCE_READERF_ENDOFSTREAM) {
            break;
        }
        if (!sample) continue;

        ComPtr<IMFMediaBuffer> buffer;
        hr = sample->ConvertToContiguousBuffer(&buffer);
        if (FAILED(hr)) continue;

        BYTE* data = nullptr;
        DWORD currentLen = 0;
        hr = buffer->Lock(&data, nullptr, &currentLen);
        if (SUCCEEDED(hr) && data && currentLen > 0) {
            const size_t totalFloats = currentLen / sizeof(float);
            const size_t frames = totalFloats / channels;
            const auto* fData = reinterpret_cast<const float*>(data);
            const size_t oldSize = outBuffer.mono.size();
            outBuffer.mono.resize(oldSize + frames);
            for (size_t i = 0; i < frames; ++i) {
                float sum = 0.0f;
                for (UINT32 ch = 0; ch < channels; ++ch) {
                    sum += fData[i * channels + ch];
                }
                outBuffer.mono[oldSize + i] = std::clamp(sum * invCh, -1.0f, 1.0f);
            }
            buffer->Unlock();
        }
    }

    if (outBuffer.mono.empty()) {
        if (errOut) *errOut = "Decoded audio file contains no samples";
        return false;
    }
    return true;
}

bool saveAudioFile(
    const std::wstring& path,
    const std::vector<float>& mono,
    int sampleRate,
    AudioFileFormat format,
    int aacBitrate,
    std::string* errOut) {
    if (format == AudioFileFormat::WavPcm16) {
        return saveWavPcm16(path, mono, sampleRate, errOut);
    }
    if (format == AudioFileFormat::WavFloat32) {
        return saveWavFloat32(path, mono, sampleRate, errOut);
    }

    // M4A / AAC encoding via Windows Media Foundation Sink Writer
    ScopedMfStartup mf;
    if (!mf.ok) {
        if (errOut) *errOut = "MFStartup failed";
        return false;
    }

    // AAC encoder in Windows Media Foundation supports 44100 or 48000 Hz cleanly
    const UINT32 encodeRate = (sampleRate == 44100) ? 44100u : 48000u;

    ComPtr<IMFSinkWriter> writer;
    HRESULT hr = MFCreateSinkWriterFromURL(path.c_str(), nullptr, nullptr, &writer);
    if (FAILED(hr)) {
        if (errOut) *errOut = "Failed to create Media Foundation sink writer";
        return false;
    }

    ComPtr<IMFMediaType> outType;
    MFCreateMediaType(&outType);
    outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    outType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
    outType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    outType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, encodeRate);
    outType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 1);
    outType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, static_cast<UINT32>(aacBitrate / 8));

    DWORD streamIndex = 0;
    hr = writer->AddStream(outType.Get(), &streamIndex);
    if (FAILED(hr)) {
        if (errOut) *errOut = "Failed to add AAC output stream";
        return false;
    }

    ComPtr<IMFMediaType> inType;
    MFCreateMediaType(&inType);
    inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    inType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    inType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    inType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, encodeRate);
    inType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 1);
    inType->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 2);
    inType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, encodeRate * 2);

    hr = writer->SetInputMediaType(streamIndex, inType.Get(), nullptr);
    if (FAILED(hr)) {
        if (errOut) *errOut = "Failed to set PCM input type for AAC writer";
        return false;
    }

    hr = writer->BeginWriting();
    if (FAILED(hr)) {
        if (errOut) *errOut = "SinkWriter BeginWriting failed";
        return false;
    }

    // Write in 1024-sample PCM16 chunks
    constexpr size_t kChunkSamples = 1024;
    size_t offset = 0;
    while (offset < mono.size()) {
        const size_t count = std::min(kChunkSamples, mono.size() - offset);
        const DWORD byteCount = static_cast<DWORD>(count * sizeof(int16_t));

        ComPtr<IMFMediaBuffer> buf;
        hr = MFCreateMemoryBuffer(byteCount, &buf);
        if (FAILED(hr)) return false;

        BYTE* dst = nullptr;
        hr = buf->Lock(&dst, nullptr, nullptr);
        if (FAILED(hr)) return false;

        auto* pcm = reinterpret_cast<int16_t*>(dst);
        for (size_t i = 0; i < count; ++i) {
            const float c = std::clamp(mono[offset + i], -1.0f, 1.0f);
            pcm[i] = static_cast<int16_t>(std::lround(c * 32767.0f));
        }
        buf->Unlock();
        buf->SetCurrentLength(byteCount);

        ComPtr<IMFSample> sample;
        MFCreateSample(&sample);
        sample->AddBuffer(buf.Get());
        const LONGLONG startHns = static_cast<LONGLONG>((static_cast<double>(offset) / encodeRate) * 10000000.0);
        const LONGLONG durHns = static_cast<LONGLONG>((static_cast<double>(count) / encodeRate) * 10000000.0);
        sample->SetSampleTime(startHns);
        sample->SetSampleDuration(durHns);

        hr = writer->WriteSample(streamIndex, sample.Get());
        if (FAILED(hr)) {
            if (errOut) *errOut = "SinkWriter WriteSample failed";
            return false;
        }
        offset += count;
    }

    hr = writer->Finalize();
    if (FAILED(hr)) {
        if (errOut) *errOut = "SinkWriter Finalize failed";
        return false;
    }
    return true;
}

}  // namespace fem::audio
