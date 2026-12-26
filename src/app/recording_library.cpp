#include "app/recording_library.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fem::app {

namespace fs = std::filesystem;

namespace {

constexpr uint32_t kCacheMagic = 0x46454D43u;  // "FEMC"
constexpr uint32_t kCacheVersion = 1u;

bool isSupportedAudioExt(const fs::path& p) {
    auto ext = p.extension().wstring();
    for (wchar_t& c : ext) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return ext == L".wav" || ext == L".m4a" || ext == L".mp3" || ext == L".flac" || ext == L".wma";
}

std::wstring markersSidecarPath(const std::wstring& audioPath) {
    return audioPath + L".markers";
}

std::wstring cacheSidecarPath(const std::wstring& audioPath) {
    return audioPath + L".femcache";
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::pair<int64_t, std::wstring> getFileTimestamp(const fs::path& p) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &data)) {
        return {0, L""};
    }
    FILETIME localFt{};
    SYSTEMTIME st{};
    FileTimeToLocalFileTime(&data.ftLastWriteTime, &localFt);
    FileTimeToSystemTime(&localFt, &st);

    ULARGE_INTEGER ui{};
    ui.LowPart = data.ftLastWriteTime.dwLowDateTime;
    ui.HighPart = data.ftLastWriteTime.dwHighDateTime;
    // Windows FILETIME (100ns since 1601) -> Unix epoch seconds
    const int64_t epochSec = static_cast<int64_t>((ui.QuadPart / 10000000ULL) - 11644473600ULL);

    wchar_t buf[64];
    std::swprintf(buf, 64, L"%02u/%02u/%04u %02u:%02u",
                  st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute);
    return {epochSec, std::wstring(buf)};
}

// Fast WAV header-only duration reader so scanning a large library stays instant.
double probeWavDurationFast(const fs::path& p) {
    auto ext = p.extension().wstring();
    for (wchar_t& c : ext) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    if (ext != L".wav") return 0.0;

    std::ifstream in(p, std::ios::binary);
    if (!in) return 0.0;

    char header[12]{};
    if (!in.read(header, 12) || std::memcmp(header, "RIFF", 4) != 0 || std::memcmp(header + 8, "WAVE", 4) != 0) {
        return 0.0;
    }

    uint32_t byteRate = 0;
    while (in.good() && !in.eof()) {
        char id[4]{};
        uint32_t sz = 0;
        if (!in.read(id, 4) || !in.read(reinterpret_cast<char*>(&sz), 4)) break;
        if (std::memcmp(id, "fmt ", 4) == 0 && sz >= 16) {
            uint16_t fmtTag = 0, ch = 0;
            uint32_t sr = 0;
            in.read(reinterpret_cast<char*>(&fmtTag), 2);
            in.read(reinterpret_cast<char*>(&ch), 2);
            in.read(reinterpret_cast<char*>(&sr), 4);
            in.read(reinterpret_cast<char*>(&byteRate), 4);
            in.seekg(static_cast<std::streamoff>(sz - 12), std::ios::cur);
        } else if (std::memcmp(id, "data", 4) == 0) {
            if (byteRate > 0) {
                return static_cast<double>(sz) / static_cast<double>(byteRate);
            }
            break;
        } else {
            in.seekg(static_cast<std::streamoff>(sz), std::ios::cur);
        }
        if (sz & 1) in.seekg(1, std::ios::cur);
    }
    return 0.0;
}

std::wstring sanitizeTitle(const std::wstring& title) {
    std::wstring out;
    out.reserve(title.size());
    for (wchar_t c : title) {
        if (c == L'\\' || c == L'/' || c == L':' || c == L'*' ||
            c == L'?' || c == L'"' || c == L'<' || c == L'>' || c == L'|') {
            continue;
        }
        out.push_back(c);
    }
    while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) {
        out.pop_back();
    }
    while (!out.empty() && out.front() == L' ') {
        out.erase(out.begin());
    }
    return out;
}

}  // namespace

RecordingLibrary::RecordingLibrary(std::wstring storageFolder)
    : storageFolder_(std::move(storageFolder)) {
    std::error_code ec;
    fs::create_directories(fs::path(storageFolder_), ec);
}

void RecordingLibrary::setStorageFolder(std::wstring storageFolder) {
    storageFolder_ = std::move(storageFolder);
    std::error_code ec;
    fs::create_directories(fs::path(storageFolder_), ec);
}

std::vector<RecordingItem> RecordingLibrary::scanRecordings() const {
    std::vector<RecordingItem> items;
    std::error_code ec;
    const fs::path dir(storageFolder_);
    if (!fs::exists(dir, ec)) return items;

    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const auto& p = entry.path();
        if (!isSupportedAudioExt(p)) continue;

        RecordingItem item;
        item.filePath = p.wstring();
        item.title = p.stem().wstring();
        const auto [epoch, disp] = getFileTimestamp(p);
        item.createdEpochSec = epoch;
        item.createdDisplay = disp;
        item.markers = loadMarkers(item.filePath);

        dsp::AnalysisResult cached;
        if (loadAnalysisCache(item.filePath, cached)) {
            item.hasSummary = true;
            item.summary = cached.summary;
            item.durationSec = cached.summary.durationSec;
        }
        if (item.durationSec <= 0.0) {
            item.durationSec = probeWavDurationFast(p);
        }

        items.push_back(std::move(item));
    }

    std::sort(items.begin(), items.end(), [](const RecordingItem& a, const RecordingItem& b) {
        if (a.createdEpochSec != b.createdEpochSec) {
            return a.createdEpochSec > b.createdEpochSec;
        }
        return a.title > b.title;
    });
    return items;
}

std::wstring RecordingLibrary::nextRecordingPath(audio::AudioFileFormat format, const std::wstring& baseName) const {
    const std::wstring ext = (format == audio::AudioFileFormat::M4aAac) ? L".m4a" : L".wav";
    const fs::path dir(storageFolder_);
    std::error_code ec;
    fs::create_directories(dir, ec);

    fs::path candidate = dir / (baseName + ext);
    if (!fs::exists(candidate, ec)) {
        return candidate.wstring();
    }
    for (int i = 2; i < 10000; ++i) {
        candidate = dir / (baseName + L" (" + std::to_wstring(i) + L")" + ext);
        if (!fs::exists(candidate, ec)) {
            return candidate.wstring();
        }
    }
    return (dir / (baseName + L"_new" + ext)).wstring();
}

bool RecordingLibrary::importFile(const std::wstring& sourcePath, std::wstring& outImportedPath, std::string* errOut) const {
    std::error_code ec;
    const fs::path src(sourcePath);
    if (!fs::exists(src, ec)) {
        if (errOut) *errOut = "Source file does not exist";
        return false;
    }

    const fs::path dir(storageFolder_);
    fs::create_directories(dir, ec);

    const std::wstring stem = src.stem().wstring();
    const std::wstring ext = src.extension().wstring();
    fs::path dst = dir / (stem + ext);
    for (int i = 2; fs::exists(dst, ec) && i < 10000; ++i) {
        dst = dir / (stem + L" (" + std::to_wstring(i) + L")" + ext);
    }

    fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        if (errOut) *errOut = ec.message();
        return false;
    }
    outImportedPath = dst.wstring();
    return true;
}

bool RecordingLibrary::renameRecording(
    const std::wstring& oldPath,
    const std::wstring& newTitle,
    std::wstring& outNewPath,
    std::string* errOut) const {
    const std::wstring clean = sanitizeTitle(newTitle);
    if (clean.empty()) {
        if (errOut) *errOut = "Recording name cannot be empty";
        return false;
    }

    const fs::path oldP(oldPath);
    const fs::path newP = oldP.parent_path() / (clean + oldP.extension().wstring());
    if (oldP == newP) {
        outNewPath = oldPath;
        return true;
    }

    std::error_code ec;
    if (fs::exists(newP, ec)) {
        if (errOut) *errOut = "A recording with that name already exists";
        return false;
    }

    fs::rename(oldP, newP, ec);
    if (ec) {
        if (errOut) *errOut = ec.message();
        return false;
    }

    // Move sidecar files if present
    const fs::path oldMarkers(markersSidecarPath(oldPath));
    if (fs::exists(oldMarkers, ec)) {
        fs::rename(oldMarkers, fs::path(markersSidecarPath(newP.wstring())), ec);
    }
    const fs::path oldCache(cacheSidecarPath(oldPath));
    if (fs::exists(oldCache, ec)) {
        fs::rename(oldCache, fs::path(cacheSidecarPath(newP.wstring())), ec);
    }

    outNewPath = newP.wstring();
    return true;
}

bool RecordingLibrary::deleteRecording(const std::wstring& filePath) const {
    std::error_code ec;
    const bool removed = fs::remove(fs::path(filePath), ec);
    fs::remove(fs::path(markersSidecarPath(filePath)), ec);
    fs::remove(fs::path(cacheSidecarPath(filePath)), ec);
    return removed;
}

std::vector<Marker> RecordingLibrary::loadMarkers(const std::wstring& audioPath) {
    std::vector<Marker> markers;
    std::ifstream in(fs::path(markersSidecarPath(audioPath)));
    if (!in) return markers;

    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        const size_t tab = line.find('\t');
        try {
            Marker m;
            if (tab == std::string::npos) {
                m.timeSec = std::stod(line);
            } else {
                m.timeSec = std::stod(line.substr(0, tab));
                m.label = utf8ToWide(line.substr(tab + 1));
            }
            if (m.timeSec >= 0.0) {
                markers.push_back(std::move(m));
            }
        } catch (...) {
        }
    }

    std::sort(markers.begin(), markers.end(), [](const Marker& a, const Marker& b) {
        return a.timeSec < b.timeSec;
    });
    return markers;
}

bool RecordingLibrary::saveMarkers(const std::wstring& audioPath, const std::vector<Marker>& markers) {
    const fs::path p(markersSidecarPath(audioPath));
    if (markers.empty()) {
        std::error_code ec;
        fs::remove(p, ec);
        return true;
    }

    std::ofstream out(p, std::ios::trunc);
    if (!out) return false;

    for (const auto& m : markers) {
        out << m.timeSec << "\t" << wideToUtf8(m.label) << "\n";
    }
    return out.good();
}

namespace {

struct CacheHeader {
    uint32_t magic = kCacheMagic;
    uint32_t version = kCacheVersion;
    int32_t analysisSampleRate = 16000;
    uint32_t frameCount = 0;
    double hopSec = 0.01;
    uint64_t audioFileSize = 0;
    dsp::AnalysisSummary summary{};
};

uint64_t getAudioFileSize(const std::wstring& audioPath) {
    std::error_code ec;
    return fs::file_size(fs::path(audioPath), ec);
}

}  // namespace

bool RecordingLibrary::loadAnalysisCache(const std::wstring& audioPath, dsp::AnalysisResult& outResult) {
    std::ifstream in(fs::path(cacheSidecarPath(audioPath)), std::ios::binary);
    if (!in) return false;

    CacheHeader hdr{};
    if (!in.read(reinterpret_cast<char*>(&hdr), sizeof(hdr))) return false;
    if (hdr.magic != kCacheMagic || hdr.version != kCacheVersion) return false;
    if (hdr.audioFileSize != getAudioFileSize(audioPath)) return false;
    if (hdr.frameCount > 3600000u) return false;  // Sanity cap (10 hours at 100 Hz)

    outResult.analysisSampleRate = hdr.analysisSampleRate;
    outResult.hopSec = hdr.hopSec;
    outResult.summary = hdr.summary;
    outResult.frames.resize(hdr.frameCount);
    if (hdr.frameCount > 0) {
        if (!in.read(reinterpret_cast<char*>(outResult.frames.data()),
                     static_cast<std::streamsize>(hdr.frameCount * sizeof(dsp::AnalysisFrame)))) {
            outResult.frames.clear();
            return false;
        }
    }
    return true;
}

bool RecordingLibrary::saveAnalysisCache(const std::wstring& audioPath, const dsp::AnalysisResult& result) {
    std::ofstream out(fs::path(cacheSidecarPath(audioPath)), std::ios::binary | std::ios::trunc);
    if (!out) return false;

    CacheHeader hdr{};
    hdr.magic = kCacheMagic;
    hdr.version = kCacheVersion;
    hdr.analysisSampleRate = result.analysisSampleRate;
    hdr.frameCount = static_cast<uint32_t>(result.frames.size());
    hdr.hopSec = result.hopSec;
    hdr.audioFileSize = getAudioFileSize(audioPath);
    hdr.summary = result.summary;

    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    if (!result.frames.empty()) {
        out.write(reinterpret_cast<const char*>(result.frames.data()),
                  static_cast<std::streamsize>(result.frames.size() * sizeof(dsp::AnalysisFrame)));
    }
    return out.good();
}

}  // namespace fem::app
