# Project notes

This file records project decisions, mistakes, and observations in date order. Append a new timestamped entry for each item.

## Log

- **2026-12-26T11:46:00-03:00**: initialized `FemRecorder` as a nested Git repository on branch `main` under `D:\Workspace\projects\FemRecorder`, following the root workspace layout rule. Chose C++20 with Win32, Direct2D, DirectWrite, Desktop Window Manager (DWM), Windows Audio Session API (WASAPI), and Windows Media Foundation for the native Windows 11 desktop application.
- **2026-12-26T11:51:00-03:00**: installed Ninja `1.13.2`, CMake `4.5.2`, and Visual Studio 2022 Build Tools `17.14.47` (MSVC `14.44.35207` and Windows 11 SDK `10.0.26100.0`) via `winget`. Noted that `cmd.exe` expands `%PATH%` at parse time on single-line commands, so `set PATH=...` must run before `call vcvars64.bat`.
- **2026-12-26T11:58:00-03:00**: caught and fixed two DSP bugs with synthetic ground-truth tests in `tests/dsp_tests.cpp`: (1) inverted denominator sign in YIN parabolic interpolation reduced pitch error from up to 6.7 Hz to 0.00-0.06 Hz across 110-330 Hz; (2) downsampling to 11 kHz (5.5 kHz Nyquist) with Burg LPC order 12 and two-stage adaptive pre-emphasis prevented steep glottal tilt in light feminine voices from creating a spurious low-frequency pole and improved F1/F2/F3 recovery and dark-vs-bright resonance separation (0.15 vs 0.65).
- **2026-12-26T12:03:00-03:00**: inspected live `FemRecorder.exe` Direct2D render via window capture and fixed three visual details: widened the timeline label margin so zoom controls clear `00:00.00`, drew the playhead pentagon cap unclipped above the lane border, and replaced the emoji skip-back glyph with a vector `|<` icon.
- **2026-12-26T12:05:00-03:00**: diagnosed a subtle Windows `pt-BR` Ninja incremental build bug: without `chcp 65001`, CMake captured `msvc_deps_prefix` in OEM CP850 while `/utf-8` made `cl.exe` emit UTF-8 `Observação: incluindo arquivo:`, causing Ninja to skip recompiling `.cpp` files when a header changed. Added `build.ps1` with `chcp 65001` and verified clean incremental tracking, full build, unit tests, and live UI render.
- **2026-12-26T12:12:00-03:00**: generated a Fluent pink microphone icon, cropped and alpha-masked it to transparent rounded corners (`resources/femrecorder.png`, 7-size `resources/femrecorder.ico`), and embedded it with version metadata and a Windows 11 Common Controls v6 / PerMonitorV2 DPI manifest via `resources/femrecorder.rc`. Switched Release builds to static MSVC runtime (`/MT`) so `FemRecorder.exe` runs standalone without external runtime DLLs. Completed 100% EN + PT-BR localization across UI cards, menus, dialogs, and Settings. Added bilingual Inno Setup 6 installer (`installer/FemRecorder.iss`), portable ZIP packaging in `build.ps1`, and GitHub Actions CI + Release workflows (`.github/workflows/ci.yml`, `.github/workflows/release.yml`).
- **2026-12-26T12:20:00-03:00**: added standard MIT `LICENSE` (Copyright 2026 Marina Rosa), wired `LicenseFile=..\LICENSE` into `installer/FemRecorder.iss`, and documented the license in `README.md`.
- **2026-12-26T12:36:00-03:00**: added repository-level `AGENTS.md` covering layout, build/package commands, non-English Windows Ninja UTF-8 gotchas, DSP/WASAPI/UI conventions, cache versioning, and verification steps.





