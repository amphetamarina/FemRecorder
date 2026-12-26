#pragma once

#include "app/app_settings.h"

namespace fem::ui {

struct UiStrings {
    const wchar_t* appTitle;
    const wchar_t* defaultRecordingBase;
    const wchar_t* importFile;
    const wchar_t* noRecordingsHint;
    const wchar_t* mark;
    const wchar_t* markerPrefix;
    const wchar_t* settings;
    const wchar_t* back;
    const wchar_t* exportAudio;
    const wchar_t* map2d;
    const wchar_t* timeline;
    const wchar_t* rename;
    const wchar_t* okBtn;
    const wchar_t* cancelBtn;
    const wchar_t* revealInExplorer;
    const wchar_t* deleteItem;
    const wchar_t* noMarkers;
    const wchar_t* clearMarkers;
    const wchar_t* analyzing;
    const wchar_t* liveRecording;
    const wchar_t* paused;
    const wchar_t* defaultMic;
    const wchar_t* noMicsDetected;

    // Graph lanes & metric readouts
    const wchar_t* laneAmplitude;
    const wchar_t* lanePitch;
    const wchar_t* laneResonance;
    const wchar_t* laneWeight;
    const wchar_t* dark;
    const wchar_t* balanced;
    const wchar_t* bright;
    const wchar_t* heavy;
    const wchar_t* medium;
    const wchar_t* light;
    const wchar_t* clarity;
    const wchar_t* clearPhonation;
    const wchar_t* breathy;
    const wchar_t* targetZone;
    const wchar_t* rangeLabel;
    const wchar_t* badgeResShort;
    const wchar_t* badgeLightShort;
    const wchar_t* mapLegend;
    const wchar_t* fit;

    // Settings page
    const wchar_t* sectionRecording;
    const wchar_t* recordingFormat;
    const wchar_t* formatWav16;
    const wchar_t* formatWav32;
    const wchar_t* formatM4a;
    const wchar_t* audioQuality;
    const wchar_t* storageFolder;
    const wchar_t* change;
    const wchar_t* sectionVoiceAnalysis;
    const wchar_t* pitchTargetHz;
    const wchar_t* resonanceTarget;
    const wchar_t* weightTarget;
    const wchar_t* presetFeminine;
    const wchar_t* presetAndrogynous;
    const wchar_t* sectionAppearance;
    const wchar_t* appTheme;
    const wchar_t* themeSystem;
    const wchar_t* themeLight;
    const wchar_t* themeDark;
    const wchar_t* uiLanguage;
    const wchar_t* qualityStandard;
    const wchar_t* qualityHigh;
    const wchar_t* qualityBest;
};

const UiStrings& getUiStrings(app::UiLanguage lang);

}  // namespace fem::ui
