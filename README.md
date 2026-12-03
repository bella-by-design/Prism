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

## Key Optimizations

- **OpenGL 4.3 / 4.4 / 4.5 Pipeline Modernization**
  - OpenGL 4.3 `ARB_vertex_attrib_binding` (`glVertexAttribFormat` / `glVertexAttribIFormat` / `glBindVertexBuffer`) with active-bit traversal to reduce per-draw vertex state churn.
  - OpenGL 4.5 Direct State Access (`glBindTextureUnit`) and redundant-bind fast paths in `LLTexUnit::bindFast` / `unbindFast`.
  - Persistently-mapped coherent `GL_DRAW_INDIRECT_BUFFER` (`glMultiDrawElementsIndirect`) ring buffers for batched opaque, untextured, material, and glTF draws.
- **CPU & Render Pipeline Throughput**
  - Parallelized opaque PBR/Material/Bump pass sorting and zero-sort shadow pass coalescing in `LLPipeline::postSort()`.
  - Time-sliced hero reflection probe updates (1 cubemap face per frame with deferred radiance generation) and sub-pixel far-shadow cascade culling.
  - Non-blocking `GL_QUERY_RESULT_NO_WAIT` occlusion query polling with 1-frame GPU latency.
  - Accurate full-VRAM detection via `GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX` (preventing 1 GB fallback caps on modern GPUs).
- **Deferred Shader Optimizations**
  - Streamlined SSAO (`aoUtil.glsl`), bilateral shadow blur (`blurLightF.glsl`), PCF shadow sampling (`shadowUtil.glsl`), DoF (`postDeferredF.glsl`, `dofCombineF.glsl`), and reflection probe prefiltering (`radianceGenF.glsl`).
- **Stability & Built-in Diagnostics**
  - Fixed null-font crash in `LLScrollListText` / `LLFontGL` when opening Avatar Preferences.
  - Built-in click-through **QA Debugger HUD** (`F9` to show/hide) displaying live FPS, frame time, VRAM usage, hang watchdog, and automatic `DbgHelp` stack trace + minidump capture on crash (`%APPDATA%\Firestorm_x64\logs\`).

## Building (Windows x64)

1. Follow the standard Windows prerequisite setup in [doc/building_windows.md](doc/building_windows.md).
2. Configure with Second Life grid mode (`-DOPENSIM:BOOL=OFF`) and build the `firestorm-bin` target using Visual Studio / Ninja:
   ```powershell
   cmake --build build-vc180-64 --target firestorm-bin
   ```

## License & Upstream Attribution

This repository is derived from the open-source [Firestorm Viewer](https://github.com/FirestormViewer/phoenix-firestorm) and the [Second Life Viewer](https://github.com/secondlife/viewer), and is distributed under the **GNU Lesser General Public License v2.1 (LGPL-2.1)**.

This is an unofficial community fork and is not affiliated with or supported by the Firestorm Viewer team or Linden Research, Inc.
