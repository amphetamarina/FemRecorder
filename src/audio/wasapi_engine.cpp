#include "audio/wasapi_engine.h"

#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <propsys.h>
#include <functiondiscoverykeys_devpkey.h>
#include <audioclient.h>
#include <avrt.h>
#include <mmreg.h>
#include <ksmedia.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fem::audio {

namespace {

using Microsoft::WRL::ComPtr;

class DeviceNotificationClient final : public IMMNotificationClient {
public:
    explicit DeviceNotificationClient(WasapiEngine::DevicesChangedCallback cb)
        : callback_(std::move(cb)) {}

    ULONG STDMETHODCALLTYPE AddRef() override { return ++refCount_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = --refCount_;
        if (n == 0) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, VOID** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == __uuidof(IMMNotificationClient)) {
            *ppv = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override {
        notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override {
        notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override {
        notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole, LPCWSTR) override {
        if (flow == eCapture || flow == eRender) notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override {
        return S_OK;
    }

private:
    void notify() {
        if (callback_) callback_();
    }

    std::atomic<ULONG> refCount_{1};
    WasapiEngine::DevicesChangedCallback callback_;
};

bool isFloatFormat(const WAVEFORMATEX* wf) {
    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        return IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) != 0;
    }
    return false;
}

bool isPcmFormat(const WAVEFORMATEX* wf) {
    if (wf->wFormatTag == WAVE_FORMAT_PCM) return true;
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        return IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM) != 0;
    }
    return false;
}

void convertCapturedFramesToMono(
    const BYTE* data,
    UINT32 numFrames,
    const WAVEFORMATEX* wf,
    bool silent,
    std::vector<float>& outMono) {
    outMono.resize(numFrames);
    if (silent || !data) {
        std::fill(outMono.begin(), outMono.end(), 0.0f);
        return;
    }

    const UINT16 ch = std::max<UINT16>(1, wf->nChannels);
    const float invCh = 1.0f / static_cast<float>(ch);
    const bool isFloat = isFloatFormat(wf);
    const bool isPcm = isPcmFormat(wf);
    const UINT16 bits = wf->wBitsPerSample;

    for (UINT32 i = 0; i < numFrames; ++i) {
        float sum = 0.0f;
        for (UINT16 c = 0; c < ch; ++c) {
            const size_t idx = static_cast<size_t>(i) * ch + c;
            if (isFloat && bits == 32) {
                const auto* p = reinterpret_cast<const float*>(data);
                sum += p[idx];
            } else if (isPcm && bits == 16) {
                const auto* p = reinterpret_cast<const int16_t*>(data);
                sum += static_cast<float>(p[idx]) / 32768.0f;
            } else if (isPcm && bits == 24) {
                const BYTE* p = data + idx * 3;
                const int32_t v = (static_cast<int32_t>(p[0])) |
                                  (static_cast<int32_t>(p[1]) << 8) |
                                  (static_cast<int32_t>(static_cast<int8_t>(p[2])) << 16);
                sum += static_cast<float>(v) / 8388608.0f;
            } else if (isPcm && bits == 32) {
                const auto* p = reinterpret_cast<const int32_t*>(data);
                sum += static_cast<float>(p[idx]) / 2147483648.0f;
            }
        }
        outMono[i] = std::clamp(sum * invCh, -1.0f, 1.0f);
    }
}

}  // namespace

WasapiEngine::WasapiEngine() = default;

WasapiEngine::~WasapiEngine() {
    AudioBuffer dummy;
    stopRecording(dummy);
    stopPlayback();

    if (notifEnumerator_ && notifClient_) {
        auto* enumerator = static_cast<IMMDeviceEnumerator*>(notifEnumerator_);
        auto* client = static_cast<DeviceNotificationClient*>(notifClient_);
        enumerator->UnregisterEndpointNotificationCallback(client);
        client->Release();
        enumerator->Release();
        notifClient_ = nullptr;
        notifEnumerator_ = nullptr;
    }
}

void WasapiEngine::setDevicesChangedCallback(DevicesChangedCallback cb) {
    if (notifEnumerator_ && notifClient_) {
        auto* enumerator = static_cast<IMMDeviceEnumerator*>(notifEnumerator_);
        auto* client = static_cast<DeviceNotificationClient*>(notifClient_);
        enumerator->UnregisterEndpointNotificationCallback(client);
        client->Release();
        enumerator->Release();
        notifClient_ = nullptr;
        notifEnumerator_ = nullptr;
    }
    if (!cb) return;

    IMMDeviceEnumerator* enumerator = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator)))) {
        auto* client = new DeviceNotificationClient(std::move(cb));
        if (SUCCEEDED(enumerator->RegisterEndpointNotificationCallback(client))) {
            notifEnumerator_ = enumerator;
            notifClient_ = client;
        } else {
            client->Release();
            enumerator->Release();
        }
    }
}

std::vector<AudioDeviceInfo> WasapiEngine::enumerateCaptureDevices() const {
    std::vector<AudioDeviceInfo> list;

    ComPtr<IMMDeviceEnumerator> enumerator;
    HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
    if (FAILED(hr)) return list;

    std::wstring defaultId;
    ComPtr<IMMDevice> defaultDev;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &defaultDev))) {
        LPWSTR rawId = nullptr;
        if (SUCCEEDED(defaultDev->GetId(&rawId)) && rawId) {
            defaultId = rawId;
            CoTaskMemFree(rawId);
        }
    }

    ComPtr<IMMDeviceCollection> collection;
    hr = enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &collection);
    if (FAILED(hr)) return list;

    UINT count = 0;
    collection->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> dev;
        if (FAILED(collection->Item(i, &dev))) continue;

        LPWSTR rawId = nullptr;
        if (FAILED(dev->GetId(&rawId)) || !rawId) continue;
        std::wstring id(rawId);
        CoTaskMemFree(rawId);

        std::wstring name = L"Microphone";
        ComPtr<IPropertyStore> props;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props))) {
            PROPVARIANT varName;
            PropVariantInit(&varName);
            if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &varName)) &&
                varName.vt == VT_LPWSTR && varName.pwszVal) {
                name = varName.pwszVal;
            }
            PropVariantClear(&varName);
        }

        AudioDeviceInfo info;
        info.id = std::move(id);
        info.name = std::move(name);
        info.isDefault = (!defaultId.empty() && info.id == defaultId);
        list.push_back(std::move(info));
    }

    // Place default device first for convenience
    std::stable_sort(list.begin(), list.end(), [](const AudioDeviceInfo& a, const AudioDeviceInfo& b) {
        return a.isDefault && !b.isDefault;
    });
    return list;
}

bool WasapiEngine::startRecording(
    const std::wstring& deviceId,
    CaptureChunkCallback onChunk,
    std::string* errOut) {
    if (recording_.load()) {
        if (errOut) *errOut = "Already recording";
        return false;
    }
    stopPlayback();

    {
        std::lock_guard<std::mutex> lock(recordMutex_);
        recordedMono_.clear();
        recordedMono_.reserve(48000 * 60);
    }
    recordedSampleCount_.store(0);
    recordingPaused_.store(false);
    stopCaptureReq_.store(false);
    recording_.store(true);

    if (captureThread_.joinable()) {
        captureThread_.join();
    }
    captureThread_ = std::thread(&WasapiEngine::captureThreadMain, this, deviceId, std::move(onChunk));
    return true;
}

void WasapiEngine::setRecordingPaused(bool paused) {
    recordingPaused_.store(paused);
}

double WasapiEngine::recordedDurationSec() const {
    const int sr = recordSampleRate_.load();
    if (sr <= 0) return 0.0;
    return static_cast<double>(recordedSampleCount_.load()) / static_cast<double>(sr);
}

void WasapiEngine::stopRecording(AudioBuffer& outBuffer) {
    stopCaptureReq_.store(true);
    if (captureThread_.joinable()) {
        captureThread_.join();
    }
    recording_.store(false);
    recordingPaused_.store(false);

    std::lock_guard<std::mutex> lock(recordMutex_);
    outBuffer.sampleRate = recordSampleRate_.load();
    outBuffer.mono = std::move(recordedMono_);
    recordedMono_.clear();
}

void WasapiEngine::captureThreadMain(std::wstring deviceId, CaptureChunkCallback onChunk) {
    HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInit = SUCCEEDED(comHr);

    DWORD taskIdx = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);

    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
        if (!deviceId.empty()) {
            enumerator->GetDevice(deviceId.c_str(), &device);
        }
        if (!device) {
            enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &device);
        }
    }

    ComPtr<IAudioClient> client;
    WAVEFORMATEX* mixFormat = nullptr;
    HANDLE readyEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    if (device && readyEvent &&
        SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf()))) &&
        SUCCEEDED(client->GetMixFormat(&mixFormat)) && mixFormat) {
        recordSampleRate_.store(static_cast<int>(mixFormat->nSamplesPerSec));

        // 50 ms shared-mode buffer with event-driven capture
        const REFERENCE_TIME bufDuration = 500000;
        HRESULT hr = client->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
            bufDuration, 0, mixFormat, nullptr);

        ComPtr<IAudioCaptureClient> captureClient;
        if (SUCCEEDED(hr) &&
            SUCCEEDED(client->SetEventHandle(readyEvent)) &&
            SUCCEEDED(client->GetService(IID_PPV_ARGS(&captureClient))) &&
            SUCCEEDED(client->Start())) {
            std::vector<float> chunkMono;
            while (!stopCaptureReq_.load()) {
                const DWORD waitRes = WaitForSingleObject(readyEvent, 50);
                if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_TIMEOUT) break;

                UINT32 packetLength = 0;
                while (SUCCEEDED(captureClient->GetNextPacketSize(&packetLength)) && packetLength > 0) {
                    BYTE* data = nullptr;
                    UINT32 numFrames = 0;
                    DWORD flags = 0;
                    if (FAILED(captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr))) {
                        break;
                    }

                    if (!recordingPaused_.load() && numFrames > 0) {
                        const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
                        convertCapturedFramesToMono(data, numFrames, mixFormat, silent, chunkMono);

                        {
                            std::lock_guard<std::mutex> lock(recordMutex_);
                            recordedMono_.insert(recordedMono_.end(), chunkMono.begin(), chunkMono.end());
                        }
                        recordedSampleCount_.fetch_add(numFrames);

                        if (onChunk) {
                            onChunk(chunkMono.data(), chunkMono.size(), static_cast<int>(mixFormat->nSamplesPerSec));
                        }
                    }

                    captureClient->ReleaseBuffer(numFrames);
                }
            }
            client->Stop();
        }
    }

    if (mixFormat) CoTaskMemFree(mixFormat);
    if (readyEvent) CloseHandle(readyEvent);
    if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
    recording_.store(false);
    if (comInit) CoUninitialize();
}

bool WasapiEngine::startPlayback(
    std::vector<float> monoSamples,
    int sampleRate,
    double startSec,
    float speed,
    PlaybackEndedCallback onEnded,
    std::string* errOut) {
    if (monoSamples.empty() || sampleRate <= 0) {
        if (errOut) *errOut = "No audio loaded to play";
        return false;
    }
    if (recording_.load()) {
        if (errOut) *errOut = "Cannot play while recording";
        return false;
    }

    stopPlayback();

    {
        std::lock_guard<std::mutex> lock(playMutex_);
        playMono_ = std::move(monoSamples);
        playSampleRate_ = sampleRate;
    }

    const double clampedStart = std::clamp(
        startSec, 0.0,
        static_cast<double>(playMono_.size()) / static_cast<double>(sampleRate));
    playbackPosSec_.store(clampedStart);
    playbackSpeed_.store(std::clamp(speed, 0.25f, 3.0f));
    pendingSeekSec_.store(-1.0);
    stopPlaybackReq_.store(false);
    playing_.store(true);

    playbackThread_ = std::thread(&WasapiEngine::playbackThreadMain, this, std::move(onEnded));
    return true;
}

void WasapiEngine::stopPlayback() {
    stopPlaybackReq_.store(true);
    if (playbackThread_.joinable()) {
        playbackThread_.join();
    }
    playing_.store(false);
}

void WasapiEngine::seekPlayback(double timeSec) {
    pendingSeekSec_.store(std::max(0.0, timeSec));
    playbackPosSec_.store(std::max(0.0, timeSec));
}

void WasapiEngine::setPlaybackSpeed(float speed) {
    playbackSpeed_.store(std::clamp(speed, 0.25f, 3.0f));
}

double WasapiEngine::playbackTimeSec() const {
    return playbackPosSec_.load();
}

void WasapiEngine::playbackThreadMain(PlaybackEndedCallback onEnded) {
    HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInit = SUCCEEDED(comHr);

    DWORD taskIdx = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);

    bool reachedEndNaturally = false;

    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
        enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    }

    ComPtr<IAudioClient> client;
    WAVEFORMATEX* mixFormat = nullptr;
    HANDLE readyEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    if (device && readyEvent &&
        SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf()))) &&
        SUCCEEDED(client->GetMixFormat(&mixFormat)) && mixFormat) {
        const REFERENCE_TIME bufDuration = 500000;  // 50 ms
        HRESULT hr = client->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
            bufDuration, 0, mixFormat, nullptr);

        UINT32 bufferFrames = 0;
        ComPtr<IAudioRenderClient> renderClient;
        if (SUCCEEDED(hr) &&
            SUCCEEDED(client->GetBufferSize(&bufferFrames)) &&
            SUCCEEDED(client->SetEventHandle(readyEvent)) &&
            SUCCEEDED(client->GetService(IID_PPV_ARGS(&renderClient)))) {
            const int outRate = static_cast<int>(mixFormat->nSamplesPerSec);
            const UINT16 outChannels = std::max<UINT16>(1, mixFormat->nChannels);
            const bool outFloat = isFloatFormat(mixFormat);
            const bool outPcm16 = isPcmFormat(mixFormat) && mixFormat->wBitsPerSample == 16;

            // Prepare resampled copy at render rate if needed so WSOLA runs at render sample rate
            std::vector<float> renderMono;
            {
                std::lock_guard<std::mutex> lock(playMutex_);
                if (playSampleRate_ == outRate) {
                    renderMono = playMono_;
                } else {
                    const double ratio = static_cast<double>(playSampleRate_) / static_cast<double>(outRate);
                    const size_t newLen = static_cast<size_t>(std::floor(static_cast<double>(playMono_.size()) / ratio));
                    renderMono.resize(newLen);
                    for (size_t i = 0; i < newLen; ++i) {
                        const double pos = static_cast<double>(i) * ratio;
                        const size_t idx = static_cast<size_t>(pos);
                        const double frac = pos - static_cast<double>(idx);
                        const float s0 = playMono_[std::min(idx, playMono_.size() - 1)];
                        const float s1 = playMono_[std::min(idx + 1, playMono_.size() - 1)];
                        renderMono[i] = static_cast<float>(s0 + (s1 - s0) * frac);
                    }
                }
            }

            fem::dsp::WsolaStream stretcher;
            stretcher.configure(outRate, playbackSpeed_.load());
            const size_t initialSample = static_cast<size_t>(playbackPosSec_.load() * outRate);
            stretcher.setSource(renderMono.data(), renderMono.size(), std::min(initialSample, renderMono.size()));

            if (SUCCEEDED(client->Start())) {
                std::vector<float> monoOut;
                while (!stopPlaybackReq_.load()) {
                    const DWORD waitRes = WaitForSingleObject(readyEvent, 40);
                    if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_TIMEOUT) break;

                    const double seekTarget = pendingSeekSec_.exchange(-1.0);
                    if (seekTarget >= 0.0) {
                        const size_t targetSample = std::min(
                            static_cast<size_t>(seekTarget * outRate), renderMono.size());
                        stretcher.seek(targetSample);
                    }
                    stretcher.setSpeed(playbackSpeed_.load());

                    UINT32 padding = 0;
                    if (FAILED(client->GetCurrentPadding(&padding))) break;
                    const UINT32 availFrames = (bufferFrames > padding) ? (bufferFrames - padding) : 0;
                    if (availFrames == 0) continue;

                    BYTE* dst = nullptr;
                    if (FAILED(renderClient->GetBuffer(availFrames, &dst))) break;

                    monoOut.assign(availFrames, 0.0f);
                    const size_t got = stretcher.read(monoOut.data(), availFrames);

                    if (outFloat) {
                        auto* fDst = reinterpret_cast<float*>(dst);
                        for (UINT32 i = 0; i < availFrames; ++i) {
                            const float s = (i < got) ? monoOut[i] : 0.0f;
                            for (UINT16 c = 0; c < outChannels; ++c) {
                                fDst[i * outChannels + c] = s;
                            }
                        }
                    } else if (outPcm16) {
                        auto* iDst = reinterpret_cast<int16_t*>(dst);
                        for (UINT32 i = 0; i < availFrames; ++i) {
                            const float s = (i < got) ? std::clamp(monoOut[i], -1.0f, 1.0f) : 0.0f;
                            const int16_t v = static_cast<int16_t>(std::lround(s * 32767.0f));
                            for (UINT16 c = 0; c < outChannels; ++c) {
                                iDst[i * outChannels + c] = v;
                            }
                        }
                    } else {
                        std::memset(dst, 0, availFrames * mixFormat->nBlockAlign);
                    }

                    renderClient->ReleaseBuffer(availFrames, (got == 0) ? AUDCLNT_BUFFERFLAGS_SILENT : 0);

                    const double curPosSec = static_cast<double>(stretcher.sourcePosition()) / static_cast<double>(outRate);
                    playbackPosSec_.store(curPosSec);

                    if (got == 0 || stretcher.eof()) {
                        reachedEndNaturally = true;
                        Sleep(40);  // Drain tail buffer smoothly
                        break;
                    }
                }
                client->Stop();
            }
        }
    }

    if (mixFormat) CoTaskMemFree(mixFormat);
    if (readyEvent) CloseHandle(readyEvent);
    if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
    playing_.store(false);
    if (comInit) CoUninitialize();

    if (reachedEndNaturally && !stopPlaybackReq_.load() && onEnded) {
        onEnded();
    }
}

}  // namespace fem::audio
