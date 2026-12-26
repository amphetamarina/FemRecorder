# FemRecorder

<p align="center">
  <img src="resources/femrecorder.png" alt="FemRecorder pink microphone icon" width="128" />
</p>

Native Windows 11 C++20 voice recorder modeled after Windows 11 Sound Recorder, built for voice feminization practice. It replaces the basic amplitude-only waveform with synchronized pitch, resonance, and vocal weight tracks in real time and during playback.

## Features

- **Native Windows 11 stack**: C++20, Win32, Direct2D, DirectWrite, Desktop Window Manager (DWM) light and dark theme integration, Windows Audio Session API (WASAPI), and Windows Media Foundation.
- **Voice feminization graphs**:
  - **Waveform**: compact amplitude strip for phrasing and pause visibility.
  - **Pitch ($F_0$)**: YIN fundamental frequency tracking on a logarithmic Hz scale with configurable target bands, musical note readout, and intonation range in semitones.
  - **Resonance**: Burg Linear Predictive Coding (LPC) formant estimation ($F_1$, $F_2$, $F_3$) and spectral brightness mapped from Dark to Bright.
  - **Vocal weight**: formant-corrected $H_1^* - H_2^*$ and harmonic spectral tilt mapped from Heavy to Light, paired with Harmonics-to-Noise Ratio (HNR) breathiness detection.
  - **2D voice map**: toggleable Resonance-vs-Weight distribution colored by pitch with a target zone overlay and median marker.
- **Recorder workflow**:
  - Live microphone hot-plugging and device selection (including virtual audio devices such as VB-Cable).
  - Record, pause/resume, stop, playback scrubbing, zoom/pan, and markers (`Mark`).
  - Pitch-preserving playback speed (`0.5x` to `2x`) using Waveform Similarity Overlap-Add (WSOLA).
  - WAV (16-bit PCM, 32-bit float) and M4A (AAC) recording and export, plus WAV/M4A/MP3/FLAC/WMA import.
  - Settings page for format, audio quality, storage folder, customizable voice targets, Light/Dark/System theme, and English/Portuguese UI.

## Keyboard shortcuts

- `Space`: Play or pause playback.
- `R`: Start or stop recording.
- `P`: Pause or resume an active recording.
- `M`: Add a marker at the current time.
- `Left` / `Right`: Seek backward or forward by 2 seconds.
- `Mouse wheel` on timeline: Zoom in or out around the cursor (`Shift + Wheel` to pan).
- `Esc`: Close Settings.

## Build, test, and package

Requires Visual Studio 2022 Build Tools (Desktop development with C++ and Windows 11 SDK), CMake, and Ninja. Installing [Inno Setup 6](https://jrsoftware.org/isinfo.php) enables local `.exe` installer builds.

```powershell
# Configure, build Release, and run all unit tests:
.\build.ps1 -Test

# Build Release, run tests, and package Setup-x64.exe + Portable-x64.zip under dist\:
.\build.ps1 -Test -Package -Version 0.1.0
```

The standalone executable (statically linked MSVC runtime, embedded pink microphone icon, and Windows 11 manifest) is written to `build\FemRecorder.exe`. `build.ps1` automatically sets `chcp 65001` so MSVC `/showIncludes` matches Ninja's UTF-8 dependency tracking on non-English Windows locales.

## Releases

Pushing a tag matching `v*` (for example, `v0.1.0`) triggers `.github/workflows/release.yml` on GitHub Actions (`windows-latest`) to build `FemRecorder.exe`, run unit tests, compile the bilingual (EN + PT-BR) Inno Setup installer, package a portable ZIP, compute `SHA256SUMS.txt`, and publish a GitHub Release automatically.

## License

FemRecorder is licensed under the [MIT License](LICENSE).
