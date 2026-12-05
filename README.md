<p align="center">
  <img src="doc/prism_banner.svg" alt="Prism â€” High-Performance Second Life Viewer" width="100%" />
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

- **[User Guide (Quick Start & Downloads)](#user-guide)** â€” Simple 1-minute install for Second Life residents.
- **[Developer Deep Dive (Architecture, Benchmarks & Build)](#developer-deep-dive)** â€” Full OpenGL 4.3â€“4.5, MDI, BC7, and CPU pipeline breakdown.

---

<a id="user-guide"></a>
## User Guide

### Why Prism?
- **Smoother Frame Rates Everywhere:** Rebuilt OpenGL 4.3â€“4.5 rendering, single-pass planar mirrors, optimized SSR, and staggered shadow cascades keep frame pacing locked and eliminate walking microstutters.
- **Faster Login & Teleports:** A two-stage burst loader prioritizes your own avatar (`10Ã—` mesh score + worn attachment textures) behind the teleport overlay and steps down smoothly once the world is visible.
- **Sharper Textures, Lower VRAM Overhead:** Real-time GPU Compute BC7 compression and smarter mirror/probe memory management reduce VRAM pressure on 8 GB GPUs.
- **Full Firestorm Compatibility + Inventory QoL:** Keeps your familiar Firestorm UI, RLVa, PBR materials, and settingsâ€”plus folder-rooted **Open in New Tab** in Inventory.

### Quick-Start Download & Install
Download the latest build from the **[Releases page](https://github.com/bella-by-design/Prism/releases)**:

| Package | Best For | How to Use |
| :--- | :--- | :--- |
| **`Prism-1.0.2-x64-Setup.exe`** | Most users | Run the installer and launch **Prism** from your Start Menu or Desktop. |
| **`Prism-1.0.2-x64-Portable.zip`** | USB / multi-install / no-admin | Extract anywhere and run `Prism.exe` (or `firestorm-bin.exe`). |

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

### 1. OpenGL 4.3â€“4.5 Modernization & Draw Call Reduction

<p align="center">
  <img src="doc/gl_churn_chart.svg" alt="OpenGL API Call Reduction Chart" width="100%" />
</p>

- **GL 4.3/4.4 `ARB_vertex_attrib_binding` & `glBindVertexBuffers` (`indra/llrender/llvertexbuffer.cpp`):** One-time `glVertexAttribFormat` / `glVertexAttribIFormat` / `glVertexAttribBinding` setup paired with OpenGL 4.4 `glBindVertexBuffers` multi-bind and cached GL feature pointers.
- **GL 4.4 `glMultiDrawElementsIndirect` & Schwartzian Batch Sorting (`indra/newview/lldrawpool.cpp`, `lldrawpoolmaterials.cpp`, `lldrawpoolalpha.cpp`):** 4 MB persistently-mapped coherent `GL_DRAW_INDIRECT_BUFFER` ring coalescing adjacent compatible draws across `pushBatches`, `pushUntexturedBatchesMulti`, `pushMaskBatches`, `pushGLTFBatches`, `pushRiggedGLTFBatches`, `pushRiggedMaskBatches`, and `pushMaterialBatches`, plus per-pass diffuse/specular/cull state caching (`sAlphaLastDiffuse`).
- **GL 4.5 DSA Texture Binding (`indra/llrender/llrender.cpp`):** `LLTexUnit::bindFast()` fast-path skips `texture->setActive()` virtual dispatch on cache hits and binds via cached `glBindTextureUnit()` without mutating `glActiveTexture()`.
- **GL 4.4 Non-Blocking Occlusion Queries (`indra/newview/llvieweroctree.cpp`):** Polls `GL_QUERY_RESULT_NO_WAIT` with 1-frame GPU pipeline latency (`check_count == 0` skips initial poll) to prevent driver pipeline stalls.

### 2. Render Pipeline, Mirrors, SSR & Microstutter Elimination

<p align="center">
  <img src="doc/pipeline_diagram.svg" alt="Prism Render Pipeline Architecture" width="100%" />
</p>

<p align="center">
  <img src="doc/frame_schedule.svg" alt="Prism Frame Scheduling" width="100%" />
</p>

- **Single-Pass Planar Mirrors (`indra/newview/llheroprobemanager.cpp`, `pipeline.cpp`):** Replaced the 6-face cubemap hero probe with a single-pass planar reflection, enforced `RenderHeroProbeDistance` + occlusion visibility (`isRecentlyVisible()`), capped mirror width to `2/3` viewport width (`~2.25Ã—` fewer mirror pixels), set `GL_TEXTURE_MAX_LEVEL = 4` (`-90.2%` `glGenerateMipmap` time), reused main sun shadow cascades (`< 64 m`), and paced Ultra mirrors with smoothed frame-time hysteresis.
- **SSR & Reflection Probe Optimization (`class3/deferred/screenSpaceReflUtil.glsl`, `reflectionProbeF.glsl`):** Fixed the `totalSamples` bug that forced 4Ã— 25-step raymarches even on mirror-smooth surfaces, replaced per-step 4Ã—4 `inv_proj` matrix multiplies with direct perspective Z/W depth reconstruction, hoisted `inv_modelview_delta` out of the ray loop, added behind-camera early-out, and gated legacy matte surfaces out of SSR and unused `tapHeroProbe()` calls.
- **Deferred Local Light Culling (`indra/newview/pipeline.cpp`):** Capped mirror/probe local lights to 64 priority-sorted lights and enclosing fullscreen lights to 64 (main) / 16 (mirror), added far-clip & sub-pixel distance culling for distant non-spotlights, and hoisted matrix syncs out of per-light loops.
- **Collision-Free Shadow Cascades & Walking Microstutter Elimination (`indra/newview/pipeline.cpp`, `llreflectionmapmanager.cpp`):** Parallel `postSort` (`PostSortPool`), sub-texel shadow caster pruning (`0.5 m / 1.5 m / 3.5 m` cascades, `0.25 m` projectors), per-cascade world-space distance thresholds (`4 m / 12 m / 30 m`) capped to at most 1 far cascade per frame while walking, and background cubemap probe refreshes deferred off mirror and slow frames.
- **Full Dedicated VRAM Detection (`indra/llrender/llgl.cpp`):** Queries `GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX` when available and takes `max(mVRAM, nvx_mb)` instead of capping at `1,024 MB`.

### 3. Real-Time GPU Compute BC7 Compression
- **`LLBC7Compressor` (`indra/llrender/llbc7compressor.cpp`):** Compresses eligible 2D textures and mip chains on the GPU via compute shaders, with two-pass `downscaleBC7()` mip allocation + `glCopyImageSubData` (`>= 4Ã—4` blocks) and pooled/3-frame deferred texture deletion (`LLImageGL::generateTextures()` / `deleteTextures()`).

### 4. CPU & Avatar Animation Pipeline
- **Flat Visual Params (`indra/llcharacter/llcharacter.cpp`):** Replaced `std::map` traversal in `LLCharacter::updateVisualParams()` with a contiguous `std::vector<LLVisualParam*> mFlatVisualParams` cache.
- **O(1) Pose Blending (`indra/llcharacter/llpose.cpp`, `llpose.h`):** Added `LLPose::mFlatJointStates`, `LLPose::setWeight()` early-out, and `LLPoseBlender::mJointBlenderByNum[256]` indexed by `LLJoint::getJointNum()`.
- **Single-Pass Skinning Palette (`indra/newview/llskinningutil.cpp`):** Eliminated the 10 KB stack `world[]` buffer in `initSkinningMatrixPalette()`, multiplying `mInvBindMatrix[j]` directly with `joint->getWorldMatrix4a()`.
- **Crowded-Sim Avatar Pacing (`indra/newview/llvoavatar.cpp`, `lljoint.cpp`, `xform.cpp`):** Distance-based update pacing for non-impostored avatars (`sNumVisibleAvatars > 15`), `LLJoint::touch()` dirty-mask early-out + leaf inline, `fabsf()` in `xform.cpp`, and 16-frame stationary `updateDistance()` cadence in `stateSort()`.

### 5. Streaming, Stability & Inventory QoL
- **Two-Stage Login & Teleport Burst Loader (`llviewerdisplay.cpp`, `llappviewer.cpp`, `llmeshrepository.cpp`, `llviewertexturelist.cpp`):** Full burst (`10â€“16 ms` image / `6â€“12 ms` geom) behind the teleport/login overlay, stepping down to smooth `4â€“7 ms` / `2â€“4 ms` once the world is visible; raised image decode threads (`8 â†’ 16`), mesh2 concurrency (`32 â†’ 64`), and loaded-texture callbacks (`1 â†’ 16/frame`).
- **Local Avatar Load Priority:** Prioritizes your own avatar's meshes (`10Ã—` score) and worn attachment textures (`BOOST_AVATAR_SELF`) on login and teleport.
- **Exit Crash Fix (`indra/llrender/llrendertarget.cpp`):** Heap-allocated `get_fbo_drawbuf_cache()` to eliminate a static destruction order crash in `LLRenderTarget::invalidateDrawBuffers()` on viewer exit.
- **Folder-Rooted `Open in New Tab` (`fsinventorycustomtabs.cpp`, `llinventorybridge.cpp`):** Right-click any inventory folder to open a dedicated, persisted tab showing only that folder's contents.

### 6. Verified Benchmarks
Measured on **AMD Ryzen 9 5900X, NVIDIA RTX 4060 8 GB, 64 GB RAM, Windows 11 x64** with **all graphics & rendering options maxed** (Ultra, Shadows, SSR, SMAA Ultra, Planar Mirrors):

| Workload / Metric | Baseline | Prism (`0.1.0`) | Improvement |
| :--- | :--- | :--- | :--- |
| **Ultra + SSR + Planar Mirror (Steady FPS)** | `44â€“47 FPS` | **`62.4â€“62.7 FPS`** | **+33% to +42%** |
| **Ultra + SSR + Planar Mirror (RTX 4060 GPU Util)** | `100%` (pinned) | **`70â€“79%`** | **25â€“30% GPU headroom** |
| **Ultra + SSR + Planar Mirror (VRAM Used)** | `3,845 MB` | **`3,366â€“3,381 MB`** | **-464 MB** |
| **Crowded Club (Nsight Trace FPS)** | `13.67 FPS` | **`20.40 FPS`** | **+49.2%** |
| **Crowded Club (`glDrawRangeElements` / frame)** | `38,730 / frame` | **`22,328 / frame`** | **-42.3%** |
| **OpenGL Errors (`Firestorm.log`)** | â€” | **`0`** | **Clean** |

### 7. Building from Source (Windows x64)
1. **Prerequisites:** Visual Studio 2022/2026 (v180 / x64 C++ toolset), CMake, Ninja, Python 3.12+, and NSIS 3.10 (for installer packaging).
2. **Build `firestorm-bin.exe`:**
   ```bat
   call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
   cmake --build phoenix-firestorm\build-vc180-64 --target firestorm-bin
   ```
3. **Documentation & Contributing:** See [CONTRIBUTING.md](CONTRIBUTING.md), [CHANGELOG.md](CHANGELOG.md), [SECURITY.md](SECURITY.md), [PRIVACY.md](PRIVACY.md), and [AGENTS.md](AGENTS.md).

---

Created and maintained by **sincerelybella** (`sincerelybella.resident`) â€” [my.secondlife.com/sincerelybella](https://my.secondlife.com/sincerelybella).
