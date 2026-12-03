<p align="center">
  <img src="doc/prism_banner.svg" alt="Prism — High-FPS OpenGL 4.3+ Firestorm Fork"/>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-Windows%20x64-0A7285?style=for-the-badge&logo=windows&logoColor=white" alt="Windows x64"/>
  <img src="https://img.shields.io/badge/OpenGL-4.3%2B%20Compute-0E8FA3?style=for-the-badge&logo=opengl&logoColor=white" alt="OpenGL 4.3+"/>
  <img src="https://img.shields.io/badge/C%2B%2B20-AVX2-155E75?style=for-the-badge&logo=cplusplus&logoColor=white" alt="C++20 AVX2"/>
  <a href="https://github.com/bella-by-design/prism/releases"><img src="https://img.shields.io/github/v/release/bella-by-design/prism?style=for-the-badge&color=0A7285&label=Release" alt="Latest Release"/></a>
  <img src="https://img.shields.io/badge/License-LGPL--2.1-334155?style=for-the-badge" alt="LGPL-2.1"/>
</p>

<p align="center">
  <a href="#what-to-expect">What to Expect</a> •
  <a href="#download--quick-start">Download</a> •
  <a href="#benchmarks--test-hardware">Benchmarks</a> •
  <a href="#key-optimizations">Optimizations</a> •
  <a href="#building-windows-x64">Build</a> •
  <a href="#maintainer">Maintainer</a>
</p>

---

## Overview

**Prism** is an independent, performance-focused fork of [phoenix-firestorm](https://github.com/FirestormViewer/phoenix-firestorm) for Windows x64 (Second Life grid only, `-DOPENSIM:BOOL=OFF`). It modernizes the OpenGL 4.3–4.5 pipeline, eliminates main-thread CPU and driver bottlenecks, and compresses textures in real time on the GPU so you can run **maxed-out Ultra graphics in crowded regions without sacrificing frame rate**.

## What to Expect

- **5×–6× Higher FPS in Crowded Regions at Max Settings:** Tested in a live **70-avatar** sim with Ultra graphics (Sun/Moon + Projector Shadows, SSAO, Reflection Probes, SMAA, DoF, Glow, Transparent Water), Prism averages **56.5–60.0 FPS** (up from **9–12 FPS** on stock) with zero visual compromises.
- **3.1–4.7 GB Lower VRAM Usage (No Blurry Texture Thrashing):** Real-time OpenGL 4.3 **GPU Compute BC7** compression (`RenderCompressTexturesBC7`, enabled by default) cuts texture VRAM by up to 4× so 8 GB GPUs stay well below their VRAM ceiling. Toggleable live under **Preferences → Graphics → Rendering → Texture Rendering**.
- **Consistent 16.7 ms Frame Pacing:** Eliminates main-thread stalls from texture uploads, avatar animations/physics, UI layout walks, and OpenGL driver/FBO churn.
- **Safe Side-by-Side Install:** Uses isolated settings, cache, and crash logs under `%APPDATA%\PrismViewer_x64\`, leaving your existing Firestorm installation untouched.
- **Requirements:** Windows x64 and an OpenGL 4.3+ capable GPU (Second Life grid only; OpenSim support is disabled).

## Download & Quick Start

1. Grab the latest **Installer (`Prism-Setup.exe`)** or **Portable (`Prism-Portable.zip`)** from [**GitHub Releases**](https://github.com/bella-by-design/prism/releases).
2. Launch **Prism** — it runs side-by-side with stock Firestorm using its own `%APPDATA%\PrismViewer_x64\` directory.
3. **GPU Compute BC7** (`RenderCompressTexturesBC7`) is enabled by default and can be toggled live in **Preferences → Graphics → Rendering → Texture Rendering**.

## Benchmarks & Test Hardware

> [!NOTE]
> **Results May Vary:** Your exact FPS and VRAM numbers depend on your CPU, GPU, region density, and avatar complexity — however, across hardware configurations, Prism delivers substantial improvements in frame rate, frame pacing, and VRAM headroom over stock Firestorm.

All benchmarks were captured with **all graphics and rendering options maxed** (Ultra preset, Sun/Moon + Projector Shadows, SSAO, Reflection Probes, SMAA, Depth of Field, Glow, Transparent Water). Final crowded-sim numbers were measured in a live **70-avatar** Second Life region (`69` other avatars + `self`).

### Test System

| Component | Specification |
| --- | --- |
| **CPU** | AMD Ryzen 9 5900X (12-Core / 24-Thread) |
| **GPU** | NVIDIA GeForce RTX 4060 (8 GB VRAM, OpenGL 4.6) |
| **Memory** | 64 GB RAM |
| **OS** | Windows 11 Pro (x64) |

### Benchmark & Optimization Progression (Stock Baseline → 70-Avatar Sim)

<p align="center">
  <img src="doc/benchmark_chart.svg" alt="Prism 70-Avatar Sim FPS and VRAM Comparison"/>
</p>

<p align="center">
  <img src="doc/gl_churn_chart.svg" alt="Prism OpenGL Driver CPU and State Churn Reduction"/>
</p>

Captured via **NVIDIA Nsight Systems**, **AMD uProf**, and **`nvidia-smi`**:

| Stage / Build | Avg FPS | Median / Peak FPS | Frame Time | VRAM (Detected / Active) | Driver CPU (`nvoglv64.dll`) | GL Churn (`FBO` / `DrawBuf` / `CubeCopy` / `Clear` per F) | Key Changes |
| --- | ---: | ---: | ---: | --- | ---: | --- | --- |
| **Original Stock Baseline** | 9–12 | ~11 / — | ~91–111 ms | 1,024 MB cap / ~7,450 MiB | 26.37 s | 368 / 76.5 / 77.6 / 80.2 | Unmodified baseline |
| **Portable Baseline (70 Avatars)** | ~11.00 | ~11.0 / — | ~90.9 ms | 8,188 MB / ~7,450 MiB | — | 76.5 / 76.5 / 17.5 / 24.2 | Initial 70-avatar crowded sim |
| **Phases 0–4 (GL State & MDI)** | 22.00 | — | 45.5 ms | 8,188 MB / ~6,850–7,450 MiB | — | 39.6 / 2.6 / — / — | Lazy FBO 0, cached `glDrawBuffers`, rigged MDI & shadow coalescing, `RotationCurve` `-73%` |
| **CPU uProf Fixes (Part 1)** | 22.62 | — | 44.2 ms | 8,188 MB / ~6,850–7,450 MiB | — | — | `LLPoseBlender` `-63%`, `updateVisualParams` `-75%+`, `calcPixelArea` `-39%` |
| **GPU Compute BC7 (Part 2)** | 31.04 | — | 32.2 ms | 8,188 MB / 4,792 avg (`5,347` peak) | 5.54 s | 39.8 / 1.8 / 5.5 / 15.2 | OpenGL 4.3 GPU Compute BC7 Mode-6 compression (`RenderCompressTexturesBC7`) |
| **60 FPS Wave 1–2 (Top-10 uProf)** | 37.16 | 38.8 / 71.2 | 26.9 ms | 8,188 MB / 5,320 avg (`5,452` peak) | — | 33.3 / 1.3 / 3.2 / 12.7 | `O(N)` `updateMovedList`, branchless `updatePickMask`, `mUUIDHashMap`, `mActiveJoints`, `O(1)` `drawChildren`, BC7 ring buffer |
| **60 FPS Wave 3 (`uprof_v2`)** | 47.77 | 51.5 / 74.2 | 20.9 ms | 8,188 MB / 4,781 avg (`4,964` peak) | 3.10 s | 29.0 / 1.1 / 1.4 / 11.9 | Inline `analyzeAlpha`, size-keyed `glTexStorage2D` + PBO BC7 staging, `LLPhysicsMotion` deadzone, crowd avatar cadence |
| **60 FPS Wave 4 (16-Frame Schedule)** | 55.45 | 57.1 / 77.9 | 18.0 ms | 8,188 MB / 4,282 avg (`4,535` peak) | — | 26.8 / 1.1 / 0.7 / 11.3 | World-space-locked 16-frame shadow/probe schedule, motion-aware SSR copy, alternating fetch/create |
| **Final (`Prism`, 70 Avatars)** | **56.47–59.97** | **57.8–60.2 / 78.3–107.4** | **16.68–17.71 ms** | **8,188 MB / 2,755–4,210 avg (`2,959–4,318` peak)** | **3.10 s (`-88%`)** | **26.8 / 1.0 / 0.7 / 11.2** | Per-camera temporal occlusion throttle (**~5.1×–5.5× FPS**, **-3.1 to -4.7 GB VRAM**, **-86% to -99% GL churn**) |

## Key Optimizations

<p align="center">
  <img src="doc/pipeline_diagram.svg" alt="Prism GPU Compute BC7 and Rendering Pipeline"/>
</p>

<p align="center">
  <img src="doc/frame_schedule.svg" alt="Prism 16-Frame Temporal Scheduler"/>
</p>

- **Real-Time OpenGL 4.3 GPU Compute BC7 Texture Compression** — Up to 4× lower texture VRAM (`0.07 ms/frame` CPU cost).
- **Modernized OpenGL 4.3–4.5 Pipeline** — `ARB_vertex_attrib_binding`, DSA texture binds, lazy `FBO 0` + cached `glDrawBuffers`, and persistent MDI ring buffers.
- **Crowded-Avatar CPU Throughput** — `O(1)` pose blending & keyframe lookup, dirty-only visual params, compact rigging extents, crowd-aware avatar/particle cadences, and `O(1)` UI layout propagation.
- **Temporal Shadow, Probe & Occlusion Scheduling** — World-space-locked 16-frame shadow/probe schedule and per-camera temporal occlusion query throttling.
- **Stability & Isolated Diagnostics** — Null-font crash fix, isolated `%APPDATA%\PrismViewer_x64\` directories, and automatic `DbgHelp` crash minidumps.

<details>
<summary><strong>Technical Deep Dive (C++, OpenGL, and Shader Details)</strong></summary>

- **Real-Time OpenGL 4.3 GPU Compute BC7 Texture Compression**
  - Compresses fetched world and avatar textures (`>= 128×128`) into `GL_COMPRESSED_RGBA_BPTC_UNORM` on the GPU using a size-keyed immutable `glTexStorage2D` ping-pong pool, orphaned PBO staging, and `glCopyImageSubData` block copies (`0.07 ms/frame` total CPU overhead), cutting texture VRAM usage by up to **4×** (`RenderCompressTexturesBC7`, toggleable in **Preferences → Graphics → Rendering → Texture Rendering**).
- **OpenGL 4.3 / 4.4 / 4.5 Pipeline Modernization**
  - OpenGL 4.3 `ARB_vertex_attrib_binding` (`glVertexAttribFormat` / `glVertexAttribIFormat` / `glBindVertexBuffer`) with active-bit traversal to reduce per-draw vertex state churn.
  - OpenGL 4.5 Direct State Access (`glBindTextureUnit`) and redundant-bind fast paths in `LLTexUnit::bindFast` / `unbindFast`.
  - Safe lazy backbuffer (`FBO 0`) binding and per-FBO `glDrawBuffers` caching.
  - Persistently-mapped coherent `GL_DRAW_INDIRECT_BUFFER` (`glMultiDrawElementsIndirect`) ring buffers for batched opaque, untextured, rigged, material, and glTF draws, plus coalesced rigged opaque shadow passes.
- **Crowded-Avatar CPU & Render Pipeline Throughput**
  - `O(1)` `LLPoseBlender` hash/vector active-joint blending, `O(1)` sequential cursor caching in `LLKeyframeMotion`, `LLCharacter` dirty-only visual param updates, `LLJoint` equality guards, `LLJointRiggingInfoTab::mActiveJoints` compact iteration, `LLPhysicsMotion` jitter deadzone, and crowd-aware avatar/particle LOD & update cadences.
  - `O(N)` `LLPipeline::updateMovedList` compaction, `O(1)` `LLViewerTextureList` hash lookup, branchless `updatePickMask`, zero-copy inline `analyzeAlpha`, zero-branch `LLTimer`, and `O(1)` `LLView::drawChildren` screen-rect propagation.
  - World-space-locked 16-frame shadow cascade & reflection probe schedule, motion-aware SSR updates, and per-camera temporal `GL_QUERY_RESULT_NO_WAIT` occlusion query throttling.
  - Accurate full-VRAM detection via `GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX` with Windows DWM/FBO headroom reservation.
- **Deferred Shader Optimizations**
  - Streamlined SSAO (`aoUtil.glsl`), bilateral shadow blur (`blurLightF.glsl`), PCF shadow sampling (`shadowUtil.glsl`), DoF (`postDeferredF.glsl`, `dofCombineF.glsl`), and reflection probe prefiltering (`radianceGenF.glsl`).
- **Stability & Isolated Diagnostics**
  - Fixed null-font crash in `LLScrollListText` / `LLFontGL` when opening Avatar Preferences.
  - Isolated settings/cache directories under `%APPDATA%\PrismViewer_x64\` with automatic `DbgHelp` stack trace + minidump capture on crash (`%APPDATA%\PrismViewer_x64\logs\`).

</details>

## Building (Windows x64)

1. Follow the standard Windows prerequisite setup in [doc/building_windows.md](doc/building_windows.md).
2. Configure with Second Life grid mode (`-DOPENSIM:BOOL=OFF`) and build the viewer target using Visual Studio / Ninja:
   ```powershell
   cmake --build build-vc180-64 --target firestorm-bin
   ```

## Maintainer

<a href="https://my.secondlife.com/sincerelybella">
  <img src="https://img.shields.io/badge/Second%20Life-sincerelybella.resident-0A7285?style=for-the-badge" alt="Second Life Profile"/>
</a>

Created and maintained by **sincerelybella** (`sincerelybella.resident`) — [my.secondlife.com/sincerelybella](https://my.secondlife.com/sincerelybella).

## License & Upstream Attribution

This repository is derived from the open-source [Firestorm Viewer](https://github.com/FirestormViewer/phoenix-firestorm) and the [Second Life Viewer](https://github.com/secondlife/viewer), and is distributed under the **GNU Lesser General Public License v2.1 (LGPL-2.1)**.

This is an unofficial community fork and is not affiliated with or supported by the Firestorm Viewer team or Linden Research, Inc.
