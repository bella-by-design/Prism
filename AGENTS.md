# AGENTS.md — Bella Firestorm Engineering Guide

This file provides repository-specific context, build/packaging workflows, architectural invariants, and hard-won gotchas for AI coding agents working on **Bella Firestorm** (`bella-by-design/bella-firestorm`).

---

## 1. Project Scope & Target Environment

- **Codebase**: Windows x64 fork of `phoenix-firestorm` (`7.4.0`, Second Life grid only, `-DOPENSIM:BOOL=OFF`, Havok `hvk`, OpenAL, AVX2).
- **Primary Goal**: Maximum frame rate and stability at **all graphics & rendering options maxed** (Ultra, Shadows, SSAO, Reflection Probes, SMAA, DoF, Glow, Transparent Water) without reducing visual quality.
- **Settings & Cache Isolation**: `LLAppViewer` initializes `%APPDATA%\BellaFirestorm_x64` and `%LOCALAPPDATA%\BellaFirestorm_x64` ([llappviewer.cpp](indra/newview/llappviewer.cpp)), keeping user profiles and shader caches isolated from stock `Firestorm_x64`.
- **Viewer Channel**: `Bella Firestorm` (`-DVIEWER_CHANNEL="Bella Firestorm"`).

---

## 2. Build & Packaging Commands (Windows x64)

Always initialize the Visual Studio x64 environment (`vcvars64.bat`) before running CMake/Ninja.

### Incremental Build (`firestorm-bin.exe`)
```powershell
cmd /c "call `"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat`" >nul && cmake --build build-vc180-64 --target firestorm-bin"
```

### Release Configure (with NSIS Packaging)
```powershell
$nsisDir = (Resolve-Path "tools\nsis\nsis-3.10").Path
cmd /c "call `"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat`" >nul && set `"PATH=$nsisDir;%PATH%`" && cmake -S indra -B build-vc180-64 -DVIEWER_CHANNEL=`"Bella Firestorm`" -DOPENSIM:BOOL=OFF -DPACKAGE:BOOL=ON"
```

### Build Windows NSIS Installer (`Setup.exe`)
1. Run `cmake --build build-vc180-64 --target llpackage` to stage assets and generate `build-vc180-64\newview\firestorm_setup_tmp.nsi`.
2. If `viewer_manifest.py` looks for NSIS at `C:\Program Files (x86)\NSIS\Unicode\makensis.exe`, invoke portable `makensis.exe` directly:
   ```powershell
   & "tools\nsis\nsis-3.10\makensis.exe" /V2 "build-vc180-64\newview\firestorm_setup_tmp.nsi"
   ```

> **Note**: Never auto-launch `firestorm-bin.exe` after building unless explicitly asked. Close any running `firestorm-bin.exe` before linking to avoid `LNK1104`.

---

## 3. Core Performance Architecture

| Area | Files | Implementation |
| --- | --- | --- |
| **Vertex Binding (GL 4.3)** | `indra/llrender/llvertexbuffer.cpp` | `ARB_vertex_attrib_binding` (`glVertexAttribFormat` / `glVertexAttribIFormat` / `glBindVertexBuffer`) with active-bit `_BitScanForward` loop. |
| **Texture Binding (GL 4.5)** | `indra/llrender/llrender.cpp` | `LLTexUnit::bindFast` pointer/name fast-path, OpenGL 4.5 DSA `glBindTextureUnit`, and `unbindFast` guard (`mCurrTexture != 0`). |
| **Multi-Draw Indirect (GL 4.4)** | `indra/newview/lldrawpool.cpp`, `lldrawpoolmaterials.cpp` | 4 MB persistently-mapped coherent `GL_DRAW_INDIRECT_BUFFER` ring (`glMultiDrawElementsIndirect`) with fallback to `glMultiDrawElements` and 2-ahead `_mm_prefetch`. |
| **Pipeline & Shadows** | `indra/newview/pipeline.cpp` | Parallel sorting of opaque PBR/Material/Bump passes, zero-sort shadow pass coalescing into `PASS_SIMPLE`, sub-pixel far-shadow group culling (`< 0.75m` cascade 2, `< 2.0m` cascade 3), HUD cull scoped to agent region, empty octree partition skip. |
| **Hero Reflection Probe** | `indra/newview/llheroprobemanager.cpp` | Time-sliced to 1 cubemap face per frame; deferred `generateRadiance()` until `face == 5`. |
| **Occlusion Queries (GL 4.4)** | `indra/newview/llvieweroctree.cpp` | Non-blocking `GL_QUERY_RESULT_NO_WAIT` with 1-frame GPU pipeline latency (`check_count == 0` skips first poll). |
| **VRAM Detection** | `indra/llrender/llgl.cpp` | Always queries `GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX` when supported and takes `max(mVRAM, nvx_mb)` to avoid 1,024 MB fallback caps on NVIDIA GPUs (safely skipped on AMD/Intel). |
| **Deferred Shaders** | `indra/newview/app_settings/shaders/` | Streamlined `aoUtil.glsl`, `blurLightF.glsl`, `shadowUtil.glsl`, `postDeferredF.glsl`, `dofCombineF.glsl`, `radianceGenF.glsl`, `sunLightSSAOF.glsl`. |
| **Stability & Diagnostics** | `indra/llrender/llfontgl.cpp`, `indra/llui/llscrolllistcell.cpp`, `indra/newview/llappviewerwin32.cpp` | Null-font crash guards for Avatar Preferences (`LLScrollListText` / `LLFontGL`); silent `DbgHelp` crash stack + minidump handler (`%APPDATA%\BellaFirestorm_x64\logs\`); `F9` QA HUD gated behind `#ifdef ENABLE_QA_DEBUGGER` (OFF in Release). |

---

## 4. Critical Invariants & Gotchas (Do Not Break)

1. **Shader Binary Cache Does NOT Hash `.glsl` Contents**
   - `LLGLSLShader::hash()` (`indra/llrender/llglslshader.cpp`) hashes filenames, defines, and GPU info — **not** GLSL source text.
   - Whenever you modify any `.glsl` shader:
     1. Bump the salt string (`"bella-firestorm-r1"` → `r2`, etc.) in `LLGLSLShader::hash()` so users automatically recompile cached binaries.
     2. Copy modified shaders from `indra/newview/app_settings/shaders/` to `build-vc180-64/newview/app_settings/shaders/` (incremental Ninja builds do not always re-copy shaders).
   - If `class3/environment/waterF.glsl` ever fails to compile, Firestorm silently falls back to `class1/environment/waterF.glsl` (`frag_color = vec4(1,0,1,1)` — bright pink glowing water) and caches that fallback binary.
2. **SMAA Targets MUST Be Cleared**
   - `SMAA.glsl` executes `discard;` on non-edge pixels. Never remove `dest.clear(GL_COLOR_BUFFER_BIT)` before `gSMAAEdgeDetectProgram` or `gSMAABlendWeightsProgram` in `pipeline.cpp` (removing them causes full-screen edge ghosting/flickering).
3. **FBO `0` & MRT `glDrawBuffers` State**
   - `LLRenderTarget::flush()` must restore `glBindFramebuffer(GL_FRAMEBUFFER, 0)`, `glViewport(...)`, `glReadBuffer(GL_BACK)`, and `glDrawBuffer(GL_BACK)`. Deferring FBO `0` unbind breaks backbuffer blits/clears.
   - Do not cache `glDrawBuffers` per-FBO in `LLRenderTarget::bindTarget()` without invalidating on raw `glDrawBuffers(1, &buff)` calls (e.g., avatar impostor pass in `pipeline.cpp`).
4. **Immediate-Mode UI Buffer Uploads & Flushes**
   - Keep `glBindBuffer(GL_ARRAY_BUFFER, mGLBuffer)` in `LLVertexBuffer::setBuffer()` (skipping it breaks UI quad vertex/color uploads).
   - Keep `gGL.flush()` in `LLGLSLShader::bind()` before any shader/uniform early-outs.
5. **Octree Partition Traversal**
   - Always check `(!part->mOctree->isEmpty() || part->mOctree->getChildCount() > 0)` — checking `!isEmpty()` alone skips non-leaf spatial partitions.
6. **Custom Icons for Non-Release Channel Names**
   - Because `VIEWER_CHANNEL="Bella Firestorm"` does not contain `"release"`, CMake selects `indra/newview/icons/private/firestorm_icon.ico`. Keep `icons/private/`, `icons/release/`, `res/`, and `installers/windows/` icons in sync.

---

## 5. Git & Repository Rules

- **Remote**: `bella` (`git@github.com:bella-by-design/bella-firestorm.git`), branch `master`.
- **Author Identity**: Repo-local Git config is set to `bella-by-design <bella-by-design@users.noreply.github.com>`.
- **Never commit build/distribution artifacts**: Keep `build-vc180-64/`, `release-dist/`, and `tools/` untracked.
- **No identifying watermarks**: Do not embed studio/author attribution strings inside engine source files, shaders, or UI outputs.
