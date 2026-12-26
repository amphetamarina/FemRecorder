#pragma once

#include "audio/mf_io.h"
#include "dsp/analysis_types.h"

#include <string>

namespace fem::app {

enum class ThemeMode {
    System = 0,
    Light = 1,
    Dark = 2,
};

enum class UiLanguage {
    English = 0,
    Portuguese = 1,
};

struct AppSettings {
    audio::AudioFileFormat recordingFormat = audio::AudioFileFormat::WavPcm16;
    int preferredQuality = 1;  // 0 = Standard (44.1 kHz / 128k), 1 = High (48 kHz / 192k), 2 = Best (48 kHz / 256k)
    ThemeMode themeMode = ThemeMode::System;
    UiLanguage language = UiLanguage::English;
    std::wstring storageFolder;       // Defaults to %USERPROFILE%\Documents\FemRecorder
    std::wstring selectedDeviceId;
    dsp::TargetRanges targets;
    bool showSummaryScatter = false;
};

std::wstring getDefaultStorageFolder();
std::wstring getSettingsFilePath();
AppSettings loadAppSettings();
bool saveAppSettings(const AppSettings& settings);

}  // namespace fem::app
