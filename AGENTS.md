# Agent instructions

Repository-specific guide for coding agents working in `FemRecorder`. Global workspace rules for writing style, evidence, Git hygiene, and reporting still apply.

## Project overview

`FemRecorder` is a native Windows 11 C++20 voice recorder modeled after Windows 11 Sound Recorder for voice feminization practice. It records and plays audio through native Windows libraries and renders synchronized waveform, pitch, resonance, and vocal weight tracks alongside a 2D resonance and vocal weight map in real time and during playback.

## Repository layout

- `src/dsp/` builds the `fem_dsp` static library for platform-independent C++20 digital signal processing:
  - `pitch_yin.*` runs fundamental frequency tracking with parabolic refinement and offline octave-jump smoothing.
  - `formants_lpc.*` converts audio to 11 kHz, runs order-12 Burg linear predictive coding with two-stage adaptive pre-emphasis, extracts vocal tract formant frequencies with Aberth-Ehrlich root finding, and computes the resonance index.
  - `vocal_weight.*` computes formant-corrected first-to-second harmonic balance, harmonic spectral tilt in decibels per octave, and autocorrelation harmonics-to-noise ratio.
  - `voice_analyzer.*` runs real-time streaming analysis and full-context offline analysis.
  - `time_stretch.*` provides pitch-preserving playback speed from `0.5x` to `2x` using waveform similarity overlap-add.
- `src/audio/` and `src/app/` build the `fem_core` static library:
  - `wasapi_engine.*` handles Windows Audio Session API capture, playback, and `IMMNotificationClient` device hot-plugging.
  - `wav_io.*` and `mf_io.*` handle uncompressed wave audio and Windows Media Foundation decoding and encoding.
  - `recording_library.*` and `app_settings.*` manage recording discovery, rename, delete, import, `.markers` sidecars, binary `.femcache` files, and settings under `%LOCALAPPDATA%\FemRecorder\settings.ini`.
- `src/ui/` and `src/main.cpp` build the `FemRecorder` desktop executable:
  - `d2d_renderer.*` renders the Direct2D and DirectWrite interface with unified layout and pointer hit-testing.
  - `main_window.*` manages the Win32 message loop, audio and analysis worker threads, and native menus and dialogs.
  - `theme.*` manages Desktop Window Manager light, dark, and system palettes and title bar attributes.
  - `strings.*` holds English and Brazilian Portuguese UI string tables.
- `resources/` holds `femrecorder.ico`, `femrecorder.png`, `femrecorder.rc`, and the `PerMonitorV2` and Common Controls v6 `femrecorder.manifest`.
- `installer/` holds the bilingual `FemRecorder.iss` installer script for `ISCC.exe`.
- `.github/workflows/` holds `ci.yml` for continuous integration and `release.yml` for tag-driven GitHub Releases.
- `tests/` holds synthetic ground-truth tests in `dsp_tests.cpp` and audio and library round-trip tests in `io_tests.cpp`.

## Build, test, and package

Use `build.ps1` from the repository root so it configures Visual Studio Build Tools, CMake, Ninja, and UTF-8 console output consistently:

```powershell
# Incremental Release build and unit tests
.\build.ps1 -Test

# Clean build, tests, and dist\ artifacts (Setup-x64.exe and Portable-x64.zip)
.\build.ps1 -Clean -Test -Package -Version 0.1.0
```

### Windows build pitfalls

- **UTF-8 console code page for Ninja**: on non-English Windows locales such as `pt-BR`, run `chcp 65001 >nul` before both `cmake` configure and `cmake --build`. Without it, `cl.exe /utf-8 /showIncludes` emits UTF-8 prefixes that don't match the legacy `msvc_deps_prefix` in `rules.ninja`, so Ninja skips recompiling source files after header edits.
- **Command prompt `PATH` expansion**: in single-line `cmd.exe /c` chains, set extra `PATH` entries before calling `vcvars64.bat` so `%PATH%` expansion doesn't overwrite the compiler environment.
- **Static runtime linking**: `CMakeLists.txt` links Release binaries with `/MT` intentionally so `FemRecorder.exe` runs standalone on Windows 11 without external Visual C++ runtime libraries.

## Engineering conventions

- **Keep `src/dsp/` platform-independent**: don't include Windows headers in `src/dsp/`. Every acoustic change must pass `fem_dsp_tests` and add synthetic ground-truth coverage for new metrics or bug fixes.
- **Preserve feminine-voice formant stability**: keep the 11 kHz formant ceiling and two-stage adaptive pre-emphasis in `src/dsp/formants_lpc.cpp` so steep glottal slopes in light feminine voices don't create spurious low-frequency poles.
- **Windows header order and threading**: in Windows Audio Session API code, include `<initguid.h>`, `<mmdeviceapi.h>`, `<propsys.h>`, and `<functiondiscoverykeys_devpkey.h>` in that order. Keep the UI thread initialized with `COINIT_APARTMENTTHREADED` for Shell dialogs and audio worker threads initialized with `COINIT_MULTITHREADED`.
- **Keep the UI bilingual**: never hardcode user-visible prose in `d2d_renderer.cpp` or `main_window.cpp`. Add every new label to both `kEnglish` and `kPortuguese` in `src/ui/strings.h` and `src/ui/strings.cpp`.
- **Unified Direct2D layout and hit-testing**: register interactive hit regions with `addHit` in the same `D2DRenderer` pass that draws each control so visuals and pointer hit-testing stay aligned across scales and resizes.
- **Binary cache versioning**: increment `kCacheVersion` in `src/app/recording_library.cpp` whenever the binary layout of `dsp::AnalysisFrame` or `dsp::AnalysisSummary` changes so stale `.femcache` files invalidate cleanly.
- **Version synchronization**: when bumping a release version, update `CMakeLists.txt`, `resources/femrecorder.rc`, `resources/femrecorder.manifest`, the default `MyAppVersion` in `installer/FemRecorder.iss`, and the `v*` Git tag.

## Verification and logging

- Run `.\build.ps1 -Test` after code changes and confirm zero compiler warnings at `/W4` and a 100% `ctest` pass rate.
- After Direct2D layout, icon, or theme changes, launch `build\FemRecorder.exe` and visually inspect the rendered window to catch clipping, alignment, or scaling regressions.
- Append every non-trivial decision, bug discovery, or environment finding with a local timestamp to `NOTES.md`.
