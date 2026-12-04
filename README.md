<p align="center">
  <img src="doc/prism_banner.svg" alt="Prism — High-Performance Second Life Viewer" width="100%" />
</p>

<p align="center">
  <a href="https://github.com/bella-by-design/Prism/releases">
    <img src="https://img.shields.io/github/v/release/bella-by-design/Prism?include_prereleases&style=flat-square&color=7c3aed" alt="Latest Release" />
  </a>
  <img src="https://img.shields.io/badge/Platform-Windows%20x64-0ea5e9?style=flat-square" alt="Windows x64" />
  <img src="https://img.shields.io/badge/OpenGL-4.3%E2%80%934.5%20Core-10b981?style=flat-square" alt="OpenGL 4.3-4.5" />
  <img src="https://img.shields.io/badge/License-LGPL--2.1-f59e0b?style=flat-square" alt="LGPL-2.1" />
  <a href="https://my.secondlife.com/sincerelybella">
    <img src="https://img.shields.io/badge/Second%20Life-sincerelybella.resident-0A7285?style=flat-square" alt="Second Life Profile" />
  </a>
</p>

**Prism** is a performance-focused Windows x64 fork of the Firestorm Second Life viewer, engineered to eliminate legacy OpenGL and CPU bottlenecks in crowded, high-detail sims.

- **[User Guide (Quick Start & Downloads)](#user-guide)** — Simple 1-minute install for Second Life residents.
- **[Developer Deep Dive (Architecture, Benchmarks & Build)](#developer-deep-dive)** — Full OpenGL 4.3–4.5, MDI, BC7, and CPU pipeline breakdown.

---

<a id="user-guide"></a>
## User Guide

### Why Prism?
- **Smoother Frame Rates in Crowded Sims:** Rebuilt rendering and animation pipelines keep your GPU fed instead of stalling on the CPU.
- **Sharper Textures, Lower VRAM Overhead:** Real-time GPU Compute BC7 compression reduces texture memory pressure without sacrificing visual quality.
- **Full Firestorm Compatibility:** Keeps your familiar Firestorm UI, RLVa, PBR materials, and settings—just faster.

### Quick-Start Download & Install
Download the latest build from the **[Releases page](https://github.com/bella-by-design/Prism/releases)**:

| Package | Best For | How to Use |
| :--- | :--- | :--- |
| **`Prism-7.4.0-x64-Setup.exe`** | Most users | Run the installer and launch **Prism** from your Start Menu or Desktop. |
| **`Prism-7.4.0-x64-Portable.zip`** | USB / multi-install / no-admin | Extract anywhere and run `FirestormPrism.exe`. |

> [!TIP]
> Verify your download against `SHA256SUMS.txt` included on every release.

### System Requirements
- **OS:** Windows 10 / 11 (64-bit)
- **CPU:** x86_64 with AVX2 support
- **GPU:** OpenGL 4.5 capable GPU (NVIDIA, AMD, or Intel) with up-to-date drivers

---

<a id="developer-deep-dive"></a>
## Developer Deep Dive

Prism modernizes the Firestorm rendering and character-animation hot paths for modern desktop GPUs while preserving full Second Life PBR, EEP, RLVa, and legacy content compatibility.

### 1. OpenGL 4.3–4.5 Modernization & Draw Call Reduction

<p align="center">
  <img src="doc/gl_churn_chart.svg" alt="OpenGL API Call Reduction Chart" width="100%" />
</p>

- **GL 4.3 `ARB_vertex_attrib_binding` (`indra/llrender/llvertexbuffer.cpp`):** One-time `glVertexAttribFormat` / `glVertexAttribIFormat` / `glVertexAttribBinding` setup paired with a `_BitScanForward` active-attribute loop using `glBindVertexBuffer`, eliminating redundant `glVertexAttribPointer` state churn.
- **GL 4.4 `glMultiDrawElementsIndirect` (`indra/newview/lldrawpool.cpp`, `lldrawpoolmaterials.cpp`):** 4 MB persistently-mapped coherent `GL_DRAW_INDIRECT_BUFFER` ring (`GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT`) coalescing adjacent compatible draws across `pushBatches`, `pushUntexturedBatches`, `pushGLTFBatches`, `pushRiggedGLTFBatches`, `pushRiggedMaskBatches`, and `pushMaterialBatches`, with automatic `glMultiDrawElements` fallback and 2-ahead `_mm_prefetch`.
- **GL 4.5 DSA Texture Binding (`indra/llrender/llrender.cpp`):** `LLTexUnit::bindFast()` fast-path skips `texture->setActive()` virtual dispatch on cache hits and binds via `glBindTextureUnit()` without mutating `glActiveTexture()`.
- **GL 4.4 Non-Blocking Occlusion Queries (`indra/newview/llvieweroctree.cpp`):** Polls `GL_QUERY_RESULT_NO_WAIT` with 1-frame GPU pipeline latency (`check_count == 0` skips initial poll) to prevent driver pipeline stalls.

### 2. Render Pipeline & Frame Schedule

<p align="center">
  <img src="doc/pipeline_diagram.svg" alt="Prism Render Pipeline Architecture" width="100%" />
</p>

<p align="center">
  <img src="doc/frame_schedule.svg" alt="Prism Frame Scheduling" width="100%" />
</p>

- **Parallel `postSort` (`indra/newview/pipeline.cpp`):** Worker pool (`PostSortPool`) sorts opaque, PBR, material, and rigged passes in parallel across threads.
- **Shadow Coalescing & Sub-Pixel Culling (`indra/newview/pipeline.cpp`):** O(N) zero-sort coalescing of untextured opaque shadow passes into `PASS_SIMPLE` per spatial group, plus sub-pixel far-shadow culling (`< 0.75 m` cascade 2, `< 2.0 m` cascade 3).
- **Hero Reflection Probe Time-Slicing (`indra/newview/llheroprobemanager.cpp`):** Renders 1 cubemap face per frame (`gFrameCount % 6`) and defers `generateRadiance()` until `face == 5` (`-83.3%` probe FBO/copy churn).
- **Full Dedicated VRAM Detection (`indra/llrender/llgl.cpp`):** Queries `GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX` when available and takes `max(mVRAM, nvx_mb)` instead of capping at `1,024 MB`.

### 3. Real-Time GPU Compute BC7 Compression
- **`LLBC7Compressor` (`indra/llrender/llbc7compressor.cpp`):** Compresses eligible 2D textures and mip chains on the GPU via compute shaders, with two-pass `downscaleBC7()` mip allocation + `glCopyImageSubData` (`>= 4×4` blocks) and pooled/3-frame deferred texture deletion (`LLImageGL::generateTextures()` / `deleteTextures()`).

### 4. CPU & Avatar Animation Pipeline
- **Flat Visual Params (`indra/llcharacter/llcharacter.cpp`):** Replaced `std::map` traversal in `LLCharacter::updateVisualParams()` with a contiguous `std::vector<LLVisualParam*> mFlatVisualParams` cache.
- **O(1) Pose Blending (`indra/llcharacter/llpose.cpp`, `llpose.h`):** Added `LLPose::mFlatJointStates`, `LLPose::setWeight()` early-out, and `LLPoseBlender::mJointBlenderByNum[256]` indexed by `LLJoint::getJointNum()`.
- **Single-Pass Skinning Palette (`indra/newview/llskinningutil.cpp`):** Eliminated the 10 KB stack `world[]` buffer in `initSkinningMatrixPalette()`, multiplying `mInvBindMatrix[j]` directly with `joint->getWorldMatrix4a()`.
- **Crowded-Sim Avatar Pacing (`indra/newview/llvoavatar.cpp`):** Distance-based update pacing for non-impostored avatars in crowded sims (`sNumVisibleAvatars > 15`) and `isImpostor()`-guarded max-time updates.

### 5. Verified Benchmarks
Measured on **AMD Ryzen 9 5900X, NVIDIA RTX 4060 8 GB, 64 GB RAM, Windows 11 x64** with **all graphics & rendering options maxed** in a crowded 7 GB VRAM sim:

| Metric | Baseline | Prism (`ba74bf2e4e`) | Improvement |
| :--- | :--- | :--- | :--- |
| **GPU Utilization (RTX 4060)** | CPU-bound | **94–97% (GPU-bound)** | **CPU bottleneck eliminated** |
| **Nsight Total 15s GPU Workload** | 11,933 ms | **9,202 ms** | **-22.9%** |
| **`glBindFramebuffer` / frame** | 368 / frame | **28.5 / frame** | **-92.3%** |
| **OpenGL Errors (`Firestorm.log`)** | — | **0** | **Clean** |

### 6. Building from Source (Windows x64)
1. **Prerequisites:** Visual Studio 2022/2026 (v180 / x64 C++ toolset), CMake, Ninja, Python 3.12+, and NSIS 3.10 (for installer packaging).
2. **Build `firestorm-bin.exe`:**
   ```bat
   call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
   cmake --build phoenix-firestorm\build-vc180-64 --target firestorm-bin
   ```
3. **Documentation & Contributing:** See [CONTRIBUTING.md](CONTRIBUTING.md), [CHANGELOG.md](CHANGELOG.md), [SECURITY.md](SECURITY.md), [PRIVACY.md](PRIVACY.md), and [AGENTS.md](AGENTS.md).

---

Created and maintained by **sincerelybella** (`sincerelybella.resident`) — [my.secondlife.com/sincerelybella](https://my.secondlife.com/sincerelybella).
