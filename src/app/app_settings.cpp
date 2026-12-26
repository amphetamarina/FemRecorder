#include "app/app_settings.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fem::app {

namespace fs = std::filesystem;

namespace {

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

}  // namespace

std::wstring getDefaultStorageFolder() {
    PWSTR docsPath = nullptr;
    std::wstring base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docsPath)) && docsPath) {
        base = docsPath;
        CoTaskMemFree(docsPath);
    } else {
        base = L".";
    }
    fs::path dir = fs::path(base) / L"FemRecorder";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return dir.wstring();
}

std::wstring getSettingsFilePath() {
    PWSTR appData = nullptr;
    std::wstring base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &appData)) && appData) {
        base = appData;
        CoTaskMemFree(appData);
    } else {
        base = L".";
    }
    fs::path dir = fs::path(base) / L"FemRecorder";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return (dir / L"settings.ini").wstring();
}

AppSettings loadAppSettings() {
    AppSettings s;
    s.storageFolder = getDefaultStorageFolder();

    const fs::path settingsPath(getSettingsFilePath());
    std::ifstream in(settingsPath);
    if (!in) return s;

    std::string line;
    while (std::getline(in, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq);
        const std::string val = line.substr(eq + 1);
        try {
            if (key == "format") {
                const int v = std::stoi(val);
                if (v >= 0 && v <= 2) s.recordingFormat = static_cast<audio::AudioFileFormat>(v);
            } else if (key == "quality") {
                s.preferredQuality = std::clamp(std::stoi(val), 0, 2);
            } else if (key == "theme") {
                const int v = std::stoi(val);
                if (v >= 0 && v <= 2) s.themeMode = static_cast<ThemeMode>(v);
            } else if (key == "language") {
                const int v = std::stoi(val);
                if (v >= 0 && v <= 1) s.language = static_cast<UiLanguage>(v);
            } else if (key == "storageFolder" && !val.empty()) {
                s.storageFolder = utf8ToWide(val);
            } else if (key == "deviceId") {
                s.selectedDeviceId = utf8ToWide(val);
            } else if (key == "pitchMinHz") {
                s.targets.pitchMinHz = std::clamp(std::stof(val), 80.0f, 400.0f);
            } else if (key == "pitchMaxHz") {
                s.targets.pitchMaxHz = std::clamp(std::stof(val), 100.0f, 500.0f);
            } else if (key == "resonanceMin") {
                s.targets.resonanceMin = std::clamp(std::stof(val), 0.0f, 1.0f);
            } else if (key == "resonanceMax") {
                s.targets.resonanceMax = std::clamp(std::stof(val), 0.0f, 1.0f);
            } else if (key == "weightMin") {
                s.targets.weightMin = std::clamp(std::stof(val), 0.0f, 1.0f);
            } else if (key == "weightMax") {
                s.targets.weightMax = std::clamp(std::stof(val), 0.0f, 1.0f);
            } else if (key == "showSummaryScatter") {
                s.showSummaryScatter = (val == "1");
            }
        } catch (...) {
            // Ignore malformed setting line
        }
    }

    if (s.targets.pitchMaxHz <= s.targets.pitchMinHz + 10.0f) {
        s.targets.pitchMaxHz = s.targets.pitchMinHz + 40.0f;
    }
    return s;
}

bool saveAppSettings(const AppSettings& s) {
    const fs::path settingsPath(getSettingsFilePath());
    std::ofstream out(settingsPath, std::ios::trunc);
    if (!out) return false;

    out << "format=" << static_cast<int>(s.recordingFormat) << "\n";
    out << "quality=" << s.preferredQuality << "\n";
    out << "theme=" << static_cast<int>(s.themeMode) << "\n";
    out << "language=" << static_cast<int>(s.language) << "\n";
    out << "storageFolder=" << wideToUtf8(s.storageFolder) << "\n";
    out << "deviceId=" << wideToUtf8(s.selectedDeviceId) << "\n";
    out << "pitchMinHz=" << s.targets.pitchMinHz << "\n";
    out << "pitchMaxHz=" << s.targets.pitchMaxHz << "\n";
    out << "resonanceMin=" << s.targets.resonanceMin << "\n";
    out << "resonanceMax=" << s.targets.resonanceMax << "\n";
    out << "weightMin=" << s.targets.weightMin << "\n";
    out << "weightMax=" << s.targets.weightMax << "\n";
    out << "showSummaryScatter=" << (s.showSummaryScatter ? 1 : 0) << "\n";
    return out.good();
}

}  // namespace fem::app
