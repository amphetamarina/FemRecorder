#pragma once

#include "audio/wav_io.h"
#include "dsp/time_stretch.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fem::audio {

struct AudioDeviceInfo {
    std::wstring id;
    std::wstring name;
    bool isDefault = false;
};

class WasapiEngine {
public:
    using CaptureChunkCallback = std::function<void(const float* mono, size_t count, int sampleRate)>;
    using DevicesChangedCallback = std::function<void()>;
    using PlaybackEndedCallback = std::function<void()>;

    WasapiEngine();
    ~WasapiEngine();

    WasapiEngine(const WasapiEngine&) = delete;
    WasapiEngine& operator=(const WasapiEngine&) = delete;

    // Enumerates active Windows capture devices (microphones and virtual audio cables).
    std::vector<AudioDeviceInfo> enumerateCaptureDevices() const;

    // Registers a callback invoked when audio devices are added, removed, or changed.
    void setDevicesChangedCallback(DevicesChangedCallback cb);

    // Recording controls
    bool startRecording(const std::wstring& deviceId, CaptureChunkCallback onChunk, std::string* errOut = nullptr);
    void setRecordingPaused(bool paused);
    bool isRecording() const { return recording_.load(); }
    bool isRecordingPaused() const { return recordingPaused_.load(); }
    double recordedDurationSec() const;
    int recordingSampleRate() const { return recordSampleRate_.load(); }
    void stopRecording(AudioBuffer& outBuffer);

    // Playback controls (with pitch-preserving WSOLA speed control)
    bool startPlayback(
        std::vector<float> monoSamples,
        int sampleRate,
        double startSec,
        float speed,
        PlaybackEndedCallback onEnded,
        std::string* errOut = nullptr);
    void stopPlayback();
    void seekPlayback(double timeSec);
    void setPlaybackSpeed(float speed);
    bool isPlaying() const { return playing_.load(); }
    double playbackTimeSec() const;

private:
    void captureThreadMain(std::wstring deviceId, CaptureChunkCallback onChunk);
    void playbackThreadMain(PlaybackEndedCallback onEnded);

    // Device notification listener (COM object managed via raw pointer)
    void* notifClient_ = nullptr;
    void* notifEnumerator_ = nullptr;

    // Recording state
    std::atomic<bool> recording_{false};
    std::atomic<bool> recordingPaused_{false};
    std::atomic<bool> stopCaptureReq_{false};
    std::atomic<int> recordSampleRate_{48000};
    std::atomic<uint64_t> recordedSampleCount_{0};
    std::mutex recordMutex_;
    std::vector<float> recordedMono_;
    std::thread captureThread_;

    // Playback state
    std::atomic<bool> playing_{false};
    std::atomic<bool> stopPlaybackReq_{false};
    std::atomic<float> playbackSpeed_{1.0f};
    std::atomic<double> playbackPosSec_{0.0};
    std::atomic<double> pendingSeekSec_{-1.0};
    std::mutex playMutex_;
    std::vector<float> playMono_;
    int playSampleRate_ = 48000;
    std::thread playbackThread_;
};

}  // namespace fem::audio
