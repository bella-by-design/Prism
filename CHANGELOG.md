# Changelog

All notable changes to **Prism** will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Added
- Repository documentation, issue/PR templates, release notes configuration, and security policy.

## [Prism Initial Release]

### Performance
- **Real-Time OpenGL 4.3 GPU Compute BC7 Texture Compression** (`RenderCompressTexturesBC7`) — Up to 4× lower texture VRAM at `0.07 ms/frame` CPU cost.
- **OpenGL 4.3–4.5 Driver & State Churn Reduction** — Eliminates redundant state/binding overhead on the main thread.
- **16-Frame Temporal Scheduler & 60 FPS Pacing** — Smooth frame delivery in crowded **70-avatar** regions at Ultra graphics (`56.5–60.0 FPS` average).
- **C++20 AVX2** build optimizations for Windows x64 (`-DOPENSIM:BOOL=OFF`).
