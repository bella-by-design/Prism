# Contributing to Prism

Thank you for your interest in contributing to **Prism**!

## Scope & Boundaries

Prism is a focused performance fork of [phoenix-firestorm](https://github.com/FirestormViewer/phoenix-firestorm):

- **Windows x64 & Second Life Grid Only:** Builds target Windows x64 with `-DOPENSIM:BOOL=OFF`. Pull requests adding OpenSim, macOS, or Linux support are out of scope.
- **General Firestorm / Second Life Bugs:** If an issue reproduces identically on stock Firestorm, please report it upstream to [Firestorm Jira](https://jira.firestormviewer.org/) rather than here.

## Performance Pull Requests

Any PR targeting rendering, CPU, or memory performance **must** include before/after measurements:

- **Frame time / GPU / Driver:** NVIDIA Nsight Systems, AMD uProf, or RenderDoc captures.
- **Memory / VRAM:** Measured VRAM delta (e.g., with `RenderCompressTexturesBC7` enabled vs. disabled).
- **Test Scene:** Note avatar count, graphics preset, and hardware (GPU, driver version, CPU).

## Build Verification

Before opening a PR, verify that your changes compile cleanly on Windows x64 with `-DOPENSIM:BOOL=OFF` and test both with `RenderCompressTexturesBC7` enabled and disabled.
