<p align="center">
  <img width="160" src="doc/tlt_logo.png" alt="Bella Firestorm Logo"/>
</p>

<h1 align="center">Bella Firestorm</h1>

<p align="center">
  A performance-focused Windows x64 fork of the Firestorm Second Life viewer, engineered for high frame rates at maximum graphics settings.
</p>

---

## Overview

**Bella Firestorm** is an independent, experimental fork of [phoenix-firestorm](https://github.com/FirestormViewer/phoenix-firestorm) focused on modernizing the OpenGL rendering pipeline, eliminating CPU/driver bottlenecks, and improving stability on modern desktop hardware (Second Life grid only, `-DOPENSIM:BOOL=OFF`).

## Benchmarks & Test Hardware

All benchmarks were captured in a heavy Second Life stress scene with **all graphics and rendering options maxed** (Ultra preset, Sun/Moon + Projector Shadows, SSAO, Reflection Probes, SMAA, Depth of Field, Glow, Transparent Water).

### Test System

| Component | Specification |
| --- | --- |
| **CPU** | AMD Ryzen 9 5900X (12-Core / 24-Thread) |
| **GPU** | NVIDIA GeForce RTX 4060 (8 GB VRAM, OpenGL 4.6) |
| **Memory** | 64 GB RAM |
| **OS** | Windows 11 Pro (x64) |

### Measured Results (Stock Baseline → Bella Firestorm, 70-Avatar Sim)

Captured via **NVIDIA Nsight Systems**, **AMD uProf**, and **`nvidia-smi`** with **all graphics and rendering options maxed** (newest run in a live **70-avatar** Second Life region: `69` other avatars + `self`):

| Metric | Original Stock Baseline | Bella Firestorm (70 Avatars) | Improvement |
| --- | --- | --- | --- |
| **Average Frame Rate** | 9–12 FPS (`~91–111 ms`) | **56.5–60.0 FPS** (`16.7–17.7 ms`) | **~5×–6× faster** |
| **Median / Peak FPS (70 Avatars)** | ~11 FPS | **57.8–60.2 FPS** median / **78.3–107.4 FPS** peak | Smooth 60 FPS target |
| **Detected VRAM** | 1,024 MB (fallback cap) | **8,188 MB** (`gpu_class: 4`) | Full 8 GB VRAM unlocked |
| **Active VRAM Usage (8 GB RTX 4060)** | ~7,450 MiB (oversubscribed) | **2,755–4,210 MiB** avg (`2,959–4,318 MiB` peak) | **-3.1 to -4.7 GB** saved (GPU Compute BC7) |
| **NVIDIA Driver CPU (`nvoglv64.dll`, 15s uProf)** | 26.37 s | **3.10 s** | **-88%** driver CPU overhead |
| **`glBindFramebuffer` / frame** | 368 / frame | **26.8 / frame** (`1.98 ms/F`) | **-92.7%** FBO churn |
| **`glDrawBuffers` / frame** | 76.5 / frame | **1.0 / frame** (`0.01 ms/F`) | **-98.7%** draw-buffer churn |
| **`glCopyTexSubImage3D` / frame** | 77.6 / frame | **0.7 / frame** (`0.01 ms/F`) | **-99.1%** cubemap copy churn |
| **`glClear` / frame** | 80.2 / frame | **11.2 / frame** (`0.05 ms/F`) | **-86.0%** redundant clears |

## Key Optimizations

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
  - Isolated settings/cache directories under `%APPDATA%\BellaFirestorm_x64\` with automatic `DbgHelp` stack trace + minidump capture on crash (`%APPDATA%\BellaFirestorm_x64\logs\`).

## Building (Windows x64)

1. Follow the standard Windows prerequisite setup in [doc/building_windows.md](doc/building_windows.md).
2. Configure with Second Life grid mode (`-DOPENSIM:BOOL=OFF`) and build the `firestorm-bin` target using Visual Studio / Ninja:
   ```powershell
   cmake --build build-vc180-64 --target firestorm-bin
   ```

## License & Upstream Attribution

This repository is derived from the open-source [Firestorm Viewer](https://github.com/FirestormViewer/phoenix-firestorm) and the [Second Life Viewer](https://github.com/secondlife/viewer), and is distributed under the **GNU Lesser General Public License v2.1 (LGPL-2.1)**.

This is an unofficial community fork and is not affiliated with or supported by the Firestorm Viewer team or Linden Research, Inc.
