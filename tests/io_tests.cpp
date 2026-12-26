#include "app/recording_library.h"
#include "audio/mf_io.h"
#include "audio/wav_io.h"
#include "dsp/voice_analyzer.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace {

int gFailures = 0;

void expect(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++gFailures;
    } else {
        std::printf("PASS: %s\n", msg);
    }
}

}  // namespace

int main() {
    const fs::path tempDir = fs::temp_directory_path() / L"FemRecorder_io_tests";
    std::error_code ec;
    fs::remove_all(tempDir, ec);
    fs::create_directories(tempDir, ec);

    // 1. WAV PCM16 round-trip
    constexpr int kSr = 48000;
    std::vector<float> sine(kSr / 2);
    for (size_t i = 0; i < sine.size(); ++i) {
        sine[i] = 0.5f * std::sin(2.0f * 3.14159265f * 220.0f * static_cast<float>(i) / kSr);
    }

    const std::wstring wavPath = (tempDir / L"test_pcm16.wav").wstring();
    std::string err;
    expect(fem::audio::saveWavPcm16(wavPath, sine, kSr, &err), "Save WAV PCM16");

    fem::audio::AudioBuffer loaded;
    expect(fem::audio::loadWavMono(wavPath, loaded, &err), "Load WAV PCM16");
    expect(loaded.sampleRate == kSr && loaded.mono.size() == sine.size(), "WAV sample rate and length match");

    float maxDiff = 0.0f;
    for (size_t i = 0; i < sine.size(); ++i) {
        maxDiff = std::max(maxDiff, std::abs(sine[i] - loaded.mono[i]));
    }
    expect(maxDiff < 0.001f, "WAV PCM16 waveform accuracy within 16-bit quantization");

    // 2. Analysis cache round-trip
    auto analysis = fem::dsp::analyzeAudioBuffer(loaded.mono.data(), loaded.mono.size(), loaded.sampleRate);
    expect(fem::app::RecordingLibrary::saveAnalysisCache(wavPath, analysis), "Save .femcache");

    fem::dsp::AnalysisResult loadedAnalysis;
    expect(fem::app::RecordingLibrary::loadAnalysisCache(wavPath, loadedAnalysis), "Load .femcache");
    expect(loadedAnalysis.frames.size() == analysis.frames.size() &&
           std::abs(loadedAnalysis.summary.medianPitchHz - analysis.summary.medianPitchHz) < 0.01f,
           "Analysis cache matches original frames and summary");

    // 3. Markers & library operations
    std::vector<fem::app::Marker> markers = {{0.12, L"Good resonance"}, {0.35, L"Weight dropped"}};
    expect(fem::app::RecordingLibrary::saveMarkers(wavPath, markers), "Save markers");
    auto loadedMarkers = fem::app::RecordingLibrary::loadMarkers(wavPath);
    expect(loadedMarkers.size() == 2 && loadedMarkers[0].label == L"Good resonance", "Load markers round-trip");

    fem::app::RecordingLibrary lib(tempDir.wstring());
    auto items = lib.scanRecordings();
    expect(items.size() == 1 && items[0].markers.size() == 2, "Library scan finds recording and markers");

    std::wstring renamedPath;
    expect(lib.renameRecording(wavPath, L"Morning Practice", renamedPath, &err), "Rename recording + sidecars");
    auto afterRename = lib.scanRecordings();
    expect(afterRename.size() == 1 && afterRename[0].title == L"Morning Practice" && afterRename[0].markers.size() == 2,
           "Renamed recording retains markers");

    expect(lib.deleteRecording(renamedPath), "Delete recording + sidecars");
    expect(lib.scanRecordings().empty(), "Library empty after deletion");

    fs::remove_all(tempDir, ec);

    if (gFailures == 0) {
        std::printf("\nAll I/O tests passed.\n");
        return 0;
    }
    std::fprintf(stderr, "\n%d I/O test(s) failed.\n", gFailures);
    return 1;
}
