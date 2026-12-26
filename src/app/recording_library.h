#pragma once

#include "audio/mf_io.h"
#include "dsp/analysis_types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fem::app {

struct Marker {
    double timeSec = 0.0;
    std::wstring label;
};

struct RecordingItem {
    std::wstring filePath;
    std::wstring title;          // File stem (e.g., "Recording (7)")
    std::wstring createdDisplay; // Formatted timestamp (e.g., "26/12/2026 11:36")
    int64_t createdEpochSec = 0;
    double durationSec = 0.0;
    std::vector<Marker> markers;

    // Optional quick summary cached on load
    bool hasSummary = false;
    dsp::AnalysisSummary summary;
};

class RecordingLibrary {
public:
    explicit RecordingLibrary(std::wstring storageFolder);

    void setStorageFolder(std::wstring storageFolder);
    const std::wstring& storageFolder() const { return storageFolder_; }

    // Scans storageFolder for supported audio files (newest first).
    std::vector<RecordingItem> scanRecordings() const;

    // Generates the next unique recording file path (e.g., Recording.wav, Recording (2).wav, ...).
    std::wstring nextRecordingPath(audio::AudioFileFormat format, const std::wstring& baseName) const;

    // Imports an external audio file by copying it into the storage folder.
    bool importFile(const std::wstring& sourcePath, std::wstring& outImportedPath, std::string* errOut = nullptr) const;

    // Renames a recording (plus its markers and analysis cache sidecars).
    bool renameRecording(const std::wstring& oldPath, const std::wstring& newTitle, std::wstring& outNewPath, std::string* errOut = nullptr) const;

    // Deletes a recording and its sidecar files.
    bool deleteRecording(const std::wstring& filePath) const;

    // Sidecar marker persistence (<audio>.markers)
    static std::vector<Marker> loadMarkers(const std::wstring& audioPath);
    static bool saveMarkers(const std::wstring& audioPath, const std::vector<Marker>& markers);

    // Sidecar binary analysis cache (<audio>.femcache)
    static bool loadAnalysisCache(const std::wstring& audioPath, dsp::AnalysisResult& outResult);
    static bool saveAnalysisCache(const std::wstring& audioPath, const dsp::AnalysisResult& result);

private:
    std::wstring storageFolder_;
};

}  // namespace fem::app
