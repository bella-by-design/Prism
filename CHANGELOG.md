# Changelog

All notable changes to **Prism** are documented in this file.

## [1.1.3] - 2026-12-26

### Added
- **Built-in Prism MCP Server & Local Named Pipe Bridge** (`indra/prism_mcp/`, `indra/newview/prismmcpbridge.*`, `prismmcplisteners.*`, `panel_preferences_prism.xml`): Opt-in local MCP server (`prism-mcp.exe`) and Windows Named Pipe bridge gated by `PrismMCPEnabled` in Prism Preferences with RLVa restriction enforcement and permanent L$ payment / credential blocks. Includes `PrismProfiler`, `PrismCamera`, `PrismScene`, `PrismLSL`, `PrismChat` (with live + saved disk transcript history), `PrismSocial` (smart name resolution with ambiguity guards, friends, grid-wide profiles, direct teleports/friendships), `PrismGroups`, `PrismWorld` (procedural prim creation, inventory rez, transforms, face materials, linking, contents transfer, Trash-only derez), `PrismNav` (blocking `walkTo`/`flyTo`/`moveToAvatar`/`faceAvatar`, friend map tracking, `getRlvStatus`), and `PrismInventory` (folders, notecards, rename/move/Trash-only delete, give inventory).

### Performance
- **Packed 10-10-10-2 Mega-Arena Normals/Tangents & Expanded Multi-Region Capacities** (`llvertexbuffer.cpp`, `lldrawpoolalpha.cpp`): Packed Mega-Arena `TYPE_NORMAL` and `TYPE_TANGENT` into 4-byte `GL_INT_2_10_10_10_REV` (normalized with finite/zero-length guards), cutting vertex footprint by 24 B/vert (-25% rigged / -30% static) and expanding on-demand 8 GB tier caps to 24.0M rigged / 20.0M static verts (92.0M static indices) with zero spilled VBOs in dense and multi-region sims. Added empty `draw_info` skipping before flushing Bindless MDI alpha batches.
- **Parallelized Animesh (`LLControlAvatar`) & Crowd Skeleton Cadencing** (`llviewerobjectlist.cpp`, `llvoavatar.cpp`, `llmotioncontroller.cpp`): Routed standalone world Animesh onto the 8-thread `sParallelAvatars` worker pool with true drawable visibility checks instead of always-visible `mIsDummy`, added off-screen (12x) and distance (2x/3x/6x) cadencing, and added 2x/3x cadence for stationary distant (>13m/>22m) crowd avatars reusing cached Bone SSBO palettes.
- **Far Shadow Cascade Pruning & Texture Trim Fix** (`pipeline.cpp`, `llviewertexture.cpp`, `llviewertexturelist.cpp`): Pruned `POOL_AVATAR` / `POOL_CONTROL_AV` from far Sun Shadow Cascades 2 & 3 and `POOL_TREE` / `PASS_GRASS` / `PASS_FULLBRIGHT_ALPHA_MASK` from ultra-far Cascade 3 (>120m) while keeping Cascades 0 & 1 (0–24m) untouched every frame. Removed the synchronous 15,000-texture trim stall in `LLViewerTexture::updateClass()` and gated stationary `discard == 0` decode skips on `sDesiredDiscardBias <= 1.05f`.
- **Shader, Reflection Probe, HUD & VOCache Optimizations**: Updated deferred lighting/material/alpha/reflection-probe GLSL passes, `LLHUDNameTag` / `LLHUDText` / `LLHUDObject`, `LLVOCache`, `LLViewerRegion`, and `LLDrawPool` / `LLDrawPoolMaterials` / `LLDrawPoolPBROpaque` to reduce CPU/GPU overhead and frame-time spikes.

### Fixed
- **Jagged Rigged Avatar LODs & Weight-Aware Fallback Synthesis** (`llvovolume.cpp`, `llmeshrepository.cpp`): Replaced attachment prim-scale LOD radius with unified avatar-scale `radius = 1.0m` and camera-rotation-invariant 36m crowd counting (0–8m `LOD 3`, 8–18m `LOD 2`, 18m+ `LOD 1`, never `LOD 0` on rigged attachments). Rejected low-ratio creator lower LODs and upgraded `synthesizeRiggedFallbackLOD` (`meshopt_simplifyWithAttributes`) to preserve normals, UVs, and a 6D permutation-invariant bone-weight basis with border locking and divergent-weight seam locks.
- **Chat Link & Username Hover Blinking** (`llviewerwindow.cpp`): Restored every-frame `dispatchMouseHoverAndToolTip()` in `LLViewerWindow::updateUI()` so `LLOnHoverChangeableTextSegment` hover underlines and `UI_CURSOR_HAND` no longer strobe on stationary cursors.
- **MCP Startup `DupPumpName` Crash** (`prismmcpbridge.cpp`, `prismmcplisteners.cpp`): Removed duplicate `"LLChatBar"` `LLEventPump` creation during `initListeners()` and routed `"LLChatBar"` calls directly to `"PrismChat"` with a startup `try/catch` guard.

## [1.1.2] - 2026-12-24

### Added
- **SDL3 Gamepad & Controller Overhaul** (`indra/llwindow/llgamecontrol.*`, `indra/newview/llagent.*`, `llpanelpreferencegamecontrol.*`): Full 32-char SDL3 controller GUID handling and hotplug lifecycle management, 2D elliptical-radial deadzone rescaling, configurable precision response curves (`1.00–2.50`), SDL3 tactile rumble preview, 3-tier analog movement (Fine Nudge / Walk / Run with automatic vehicle-safe bypass), and updated seated/vehicle driving defaults (`RT`/`LT` throttle/brake, `Left Stick` steer, `LB` drift modifier, `B`/`A` shift up/down, `Right Stick` independent camera orbit).
- **Persistent BC7/BC1 Disk Cache & Runtime A/B Debug Settings** (`llbc7compressor.*`, `llimagegl.*`, `settings.xml`): Added `<cache>/bcn_cache/` with 8-slot async `GL_PIXEL_PACK_BUFFER` + `glClientWaitSync` readback, SSSE3 RGB24-to-RGBA32 expansion, SSE2 mipchain generation, immutable `glTexStorage2D` texture storage, and runtime Debug Settings (`PrismFastDepthCopy`, `PrismStaticPBRMDI`, `PrismSkipImpostorPreSkin`, `PrismUIScissorCull`, `PrismEarlyZSky`, `PrismBCNCacheEnabled`, `PrismBCNCacheMaxSizeMB`, `PrismFarCascadeShadowPrune`, `PrismGLDebugGroups`).

### Performance
- **Hardware Early-Z on Opaque Materials (`Material Shader 12` 5x Faster, +36.9% Live Ultra FPS)**: Moved planar mirror clipping on opaque non-masked material passes (`materialV.glsl` / `materialF.glsl`, `lldrawpoolmaterials.*`) to vertex-stage `gl_ClipDistance[0]` and enabled `layout(early_fragment_tests) in;` so occluded fragments behind `RenderMegaDepthPrePass` are rejected before fragment execution (`sShaderCacheSalt` bumped to `bella-firestorm-r34`).
- **Fused Single-Pass Reflection Probe Sampling & Bounded Depth Buckets (`softenLightF` -38.1%)**: Merged `sampleProbeAmbient` and `sampleProbes` into `sampleProbesFused` (`reflectionProbeF.glsl`) so UBO metadata and parallax/weights evaluate once per probe, lowered `REF_SAMPLE_COUNT` from `32` to `8`, bounded depth-bucket scans with `refBucket.y` (`llreflectionmapmanager.cpp`), early-outed HDRI/WL sky pixels in `softenLightF.glsl`, and skipped inactive/out-of-frustum spotlight `sampler2DShadow` fetches while reusing depth in `sunLightSSAOF.glsl` / `shadowUtil.glsl`.
- **Batched `GL_QUERY_BUFFER` Occlusion Readbacks & Early-Z Sky Pass**: Issued all occlusion cubes in `LLPipeline::doOcclusion()` back-to-back before flushing `glGetQueryBufferObjectuiv` in one batch (-44.8% GPU idle time in Nsight Systems), deferred `POOL_WL_SKY` to the end of `renderGeomDeferred` at `glDepthRange(1.0, 1.0)` + `GL_EQUAL` without clearing prepass depth, and pruned sub-texel geometry strictly in far Sun Shadow Cascades 2 & 3.
- **Event-Driven HTTP Transport, CCD CPU Sets & 6-Wave Engine Modernization**: Replaced the 1,000 Hz `HttpService::threadRun` spin with `curl_multi_fdset` + `select()` + loopback UDP wakeup socket (25x lower HTTP/libcurl CPU time), added Windows `GetSystemCpuSetInformation` / `SetThreadSelectedCpuSets` CCD topology partitioning, OpenGL 4.5 `glCopyImageSubData` depth copies, static PBR MultiDrawIndirect, work-stealing `PostSortPool`, Core Profile `GL_RG8` sub-rect font atlas uploads, scissor-aware UI culling, throttled stationary `LLToolPie::handleHover` raycasts, SSE-vectorized `LLJoint::updateWorldMatrix` / `LLMatrix4`, pooled `LLViewerPart` slabs and `LLCoros` fiber stacks, single-syscall `.slc` `LLVOCache` reads, and a reusable 64 KB UDP payload arena.

### Fixed
- **Thread-Safety & Render State Fixes**: Fixed `LLMeshRepository::notifyLoadedMeshes` `mSkinMap` wipe and refcount leak, `LLTextureCache` `mFastCachePadBuffer` race, deferred `LLBumpImageList` mid-GBuffer FBO-0 hijack, and `LLWatchdogTimeout::ping` lock contention.

## [1.1.1] - 2026-12-22

### Added
- **Headless Microsoft Edge WebView2 GPU MOAP Engine** (`indra/media_plugins/webview2_moap/`): Replaced offscreen CEF CPU pixel readbacks for in-world Shared Media (MOAP) with a hardware-accelerated WebView2 + D3D11 + `WGL_NV_DX_interop2` GPU-to-GPU blit pipeline (`Direct3D11CaptureFramePool`). Includes 1:1 raw-pixel DPI scaling, white-flash elimination (`mAllowDownsample = false`), full `0%–100%` Media/Master volume slider scaling across HTML5 `<video>`/`<audio>`, detached `new Audio()`, cross-origin `<iframe>`s, and Web Audio API `AudioContext` gain nodes.
- **Prism Media Settings & Instance Budget**: Added Media settings category under Prism settings and honored `PluginInstancesTotal` for 5+ simultaneous active MOAP screens.

### Performance
- **Driver Sync Stall Elimination & Uniform Caching (`nvoglv64.dll` -9.8%, +30% Live FPS)**: Removed synchronous `glGetIntegerv` / `glIsEnabled` / `glCheckFramebufferStatus` queries in `WebView2MoapHost`, ring-buffered pre-skin task uploads in `llvertexbuffer.cpp`, cached `LLGLSLShader` uniform lookups (`uniform1f` -81%), and throttled `LLReflectionMap::doOcclusion` polling.
- **BC7 GPU Upload Async PBOs & Per-Frame Budget**: Removed synchronous `glGetIntegerv` state queries and `glGetError` queue drains (gated behind `gDebugGL`) in `LLBC7Compressor::compress2D()` / `downscaleBC7()`, orphaned upload PBOs with `glBufferData(nullptr) + glBufferSubData`, doubled scratch/source rings, and added a 1M-texel/frame upload budget in `LLViewerTextureList::updateImagesCreateTextures()` to eliminate `17.5 ms` streaming mipmap spikes.
- **Zero-Cost Empty FBO Pass Skipping**: Made `LLViewerDynamicTexture::updateAllInstances()` lazily bind/clear/flush `mPreviewScreen` and `mBakeMap` only when at least one dynamic texture returns `needsRender() == true`, and skipped empty above-water `LLDrawPoolWater` and `LLPipeline::doWaterHaze()` FBO copies when `mDrawFace.empty()`.
- **UI Hover Throttling**: Throttled `LLToast::updateClass()` hover checks to 120 ms (`0.466s` -> `0.000s` CPU).

## [1.0.9] - 2026-12-12

### Fixed
- **AMD Radeon Login-Screen Crash (`atio6axx.dll` `0xc0000005`)**: Disabled `GL_ARB_bindless_texture` and `GL_ARB_shader_ballot` on AMD Windows OpenGL (`!mIsAMD` in `llgl.cpp`), where AMD's parallel shader compiler crashed lowering `readFirstInvocationARB` + `sampler2D(uvec2)` waterfall loops under `#version 420` during deferred shader warmup on the login screen. AMD GPUs retain Rigged Bone SSBO, Rigged & Static Mega-Arenas, non-bindless MDI batching, GPU Compute BC7 compression, and all lighting/shadow optimizations.
- **GLSL `#extension` Preamble & Non-Bindless SSBO Support (AMD & Intel)**: Moved `#extension GL_ARB_shader_storage_buffer_object` and `#extension GL_ARB_shader_draw_parameters` under `gGLManager.mHasRiggedSSBO` in `llshadermgr.cpp` (independent of `mHasBindlessTexture`), removed the illegal post-declaration `#extension` directives from `objectSkinV.glsl`, guarded `sampleBindless2D` injection against HUD/avatar-skin/impostor shader variants, bumped `sShaderCacheSalt` to `bella-firestorm-r29`, and added per-stage deferred shader load logging in `llviewershadermgr.cpp`.

## [1.0.8] - 2026-12-12

### Fixed
- **Emergency Packaging Hotfix (`settings_files.xml not found` / Missing Files on Launch)**: Updated `scripts/package_inno.ps1` to sync all core runtime asset directories (`app_settings/`, `skins/`, `character/`, `fonts/`, `fs_resources/`, `LICENSES/luau.txt`, `contributors.txt`, `packages-info.txt`, `settings_install.xml`, `build_data.json`, and root viewer metadata) that `viewer_manifest.py --actions=copy` omits on clean CI builds, added a mandatory 36-file pre-packaging completeness check plus ZIP archive verification, and excluded stale local build artifacts from both `Setup.exe` and `Portable.zip`.
- **Release Pipeline Hardening**: Fixed GitHub Actions tag triggers (`X.Y.Z`), SignPath secret gating (`SIGNPATH_ENABLED` job env), Node 24 action versions, and artifact size/manifest verification in `.github/workflows/prism-release.yml`.

## [1.0.7] - 2026-12-07

### Fixed
- **Hybrid Alpha Hair Lighting Blotches & 1-Frame Popping**: Expanded forward local light units from 6 to 16 (`LL_NUM_LIGHT_UNITS = 18` across `llrender.h`, `pipeline.h`, `pipeline.cpp`, and all 9 forward-lighting GLSL shaders with uniform early-exit loops) and replaced blind pointer-address-sorted top-6 selection in `LLPipeline::setupHWLights()` with view-frustum culling (`AABBInFrustumNoFarClip`) and deterministic physical luminance × attenuation scoring centered on camera focus, midpoint, and camera origin (`sShaderCacheSalt` bumped to `bella-firestorm-r28`).
- **Night & Indoor Reflection Probe Starvation**: Removed 1-face-per-16-frames throttling on unbaked local reflection probes in `LLReflectionMapManager` so `mDefaultProbe` no longer preempts and permanently starves indoor probes under frame-rate caps, restoring full indoor/night ambient and reflection parity.
- **Alpha Pass Reflections, Bindless Sampling & Texture Parity**:
  - Restored `SCENE_DEPTH` binding and all 7 SSR uniforms in `LLPipeline::bindDeferredShaderAlphaPass()`.
  - Added warp-safe `GL_ARB_shader_ballot` waterfall sampling (`sampleBindless2D`) for non-uniform `GL_ARB_bindless_texture` draws (`llgl.h/.cpp`, `llshadermgr.cpp`, and all 7 bindless fragment shaders).
  - Disabled BC1 fallback in `llbc7compressor.cpp` (BC7 Mode 6 only for higher-fidelity 3-channel textures), restored exact `step = 2` alpha analysis in `llimagegl.cpp`, restored `GL_LESS` depth test on non-prepassed G-buffer pools, reverted the `0.06` alpha lighting cliff in `alphaF.glsl`, and guarded TexUnit 0 state across `getBindlessHandle()` in `lldrawpoolalpha.cpp` (with live Debug Setting `RenderUseAlphaMDI`).
  - Updated `scripts/package_inno.ps1` to sync all shader classes and `settings.xml` into release packages.

## [1.0.6] - 2026-12-07

### Performance & Rendering
- **GPU Compute Pre-Skinning & Mega-VBO/IBO Arenas**: Added persistent Bone UBO ring (`AvatarMatrixPalette`), rigged and static Mega-VBO/IBO arenas with order-preserving bindless `glMultiDrawElementsIndirect` (MDI), multithreaded avatar updates, and faster mesh loading.
- **OpenGL Driver & Shadow Optimizations**: Eliminated per-VBO `glBindVertexArray` NVIDIA threaded-driver sync stalls, removed unconditional `PerfBreakdown` GPU timer overhead, fixed Cascade 2 & 3 static shadow caching, and restored full 32-bit `GL_FLOAT` normals and tangents in the Mega-Arena for crease-free avatar lighting.

## [1.0.5] - 2026-12-06

### Fixed
- **EEP & Sky Lighting Updates (Reflection Probe Deadlock)**: Moved the amortized reflection probe update schedule from even slot `(gFrameCount & 15u) == 10u` to odd slot `11u` and removed the even-frame parity deadlock in `LLReflectionMapManager::doProbeUpdate()` (also exempting `mDefaultProbe` from the `>20ms` frame-time defer), ensuring global sky/EEP IBL irradiance updates reliably when changing environments (`llreflectionmapmanager.cpp`).
- **Missing Default Sim Water After Resize / Settings Changes**: Keyed the empty-clear cache in `LLPipeline::doWaterExclusionMask()` on `(getTexture(), getWidth(), getHeight())` instead of a bare `static bool`, preventing `mWaterExclusionMask` from staying zeroed (hiding all default sim water) after FBO reallocation, window resize, fullscreen toggles, or graphics setting changes (`pipeline.cpp`).
- **Release Packaging (`VCRUNTIME140D.dll` Fix)**: Enforced copying the Release `SDL3.dll` from `packages/lib/release/` in `scripts/package_inno.ps1` so end-user machines never hit a missing Debug CRT error on launch.

## [1.0.4] - 2026-12-05

### Fixed
- **High-Speed Vehicle Passenger Seat Lock**: Split `mActiveObjects` `idleUpdate` into two passes (vehicles/parents first, avatars second in `llviewerobjectlist.cpp`) and refreshed seated avatar skeletons (`mRoot` + all bones) immediately after `mXform.updateMatrix()` in `lldrawable.cpp`, eliminating 1-frame seat detachment at high speeds.
- **High-Speed Vehicle Skipping & Turn Overshoot**: Added velocity-compensated drawable damping in `LLDrawable::updateXform()` (eliminating `v * 0.06` trailing lag and 10m hard-snap oscillation at extreme speeds) and angular-velocity damping on `sPingInterpolate` during tight turns (`llviewerobject.cpp`).
- **Installer & Documentation Encoding**: Replaced raw UTF-8 em-dash with `&mdash;` in the WebView2 installer title bar, cleaned UTF-8 mojibake in `README.md`, and enforced `-Encoding UTF8` in `scripts/set_version.ps1`.

### Improved
- **Choose Emoji Picker Readability**: Increased emoji picker grid cells from `28×28` to `36×36` with dedicated `16.0 pt` `EmojiPicker` glyphs (`fonts.xml`, `llfloateremojipicker.cpp`).
- **Documentation**: Added the **Our Mission** statement to `README.md`.

## [1.0.3] - 2026-12-05

### Fixed
- **Sun & Moon Skin Light Flickering**: Updated Cascade 1 (`~6–24m`) sun/moon shadows to run every frame without small-object culling (`pipeline.cpp`), keeping stagger strictly on far Cascades 2 & 3 (`> 25m`).
- **Grazing Shadow Blending**: Restored stock `shadowUtil.glsl` directional light clamp (`sShaderCacheSalt` bumped to `bella-firestorm-r8`).
- **Avatar Attachment & Motion Stability**: Reverted `LLSpatialBridge::updateDistance()` and non-self `LLVOAvatar::updateMotions()` frame pacing to guarantee flicker-free avatar rendering.

## [1.0.2] - 2026-12-05

### Added
- **Multi-Threaded Inno Setup 6.7+ Installer & Native WebView2 UI**: Replaced slow single-threaded NSIS packaging (~9 min) with multi-threaded `LZMA2` Inno Setup (~50s) wrapped in a lightweight (`361 KB`) native C++ WebView2 bootstrapper featuring Prism's SVG branding, per-user zero-UAC installation (`%LocalAppData%\Programs\Prism`), AVX2 CPU verification, language selector, folder picker, and `/VERYSILENT` passthrough.
- **Silent SHA-256 Auto-Updater**: Added `PrismUpdater` (`prismupdater.h/.cpp`) running asynchronously at login (`STATE_LOGIN_SHOW`) against GitHub Releases (`releases?per_page=1`), verifying downloaded installers via OpenSSL `EVP_sha256()` against `SHA256SUMS.txt` before handing off to silent in-place update and relaunch.
- **Single-Source Version Management**: Added root `VERSION` file and `scripts/set_version.ps1` to keep `VIEWER_VERSION_FS.txt`, `prism_setup.iss`, `installer_ui.html`, `docs/login/index.html`, `README.md`, `packages-info.txt`, and `PrismBootstrapper.exe` in sync.
- **Opt-In Login Screen Donate Option**: Added an unchecked-by-default **Donate** checkbox (`Opens Pay window after login`) in `panel_fs_login.xml` / `fspanellogin.cpp` that opens the native Second Life Pay Resident dialog once after login when opted in.

### Performance (NVIDIA Nsight Systems + AMD uProf QA Loops)
- Lowered steady-state `updateImages()` floor from `2.0 ms` to `0.5 ms` in `llviewerdisplay.cpp` (preserving Stage 1/2 login and teleport burst loading).
- Distance-paced `LLVOVolume::animateTextures()` (`llvovolume.cpp`).
- 4-frame staggered cadence on `LLSpatialBridge::updateDistance()` (`lldrawable.cpp`), reducing it from the `#1` CPU hotspot (`0.266s`) to `0.074s`.
- Distance-paced non-self avatar `LLVOAvatar::updateMotions()` (`llvoavatar.cpp`) to 1/2 frames at `14–28m` and 1/4 frames beyond `28m` or off-screen (self avatar always full rate).

### Fixed
- Restored full FBO unbinds at deferred pass boundaries and full 8-tap `64m` SSAO / 7-tap bilateral blur (`sShaderCacheSalt` bumped to `bella-firestorm-r7`), resolving washed-out/overexposed 3D lighting.
- Fixed `PrismUpdater` to query `releases?per_page=1` so prerelease tags match the login splash page.
- Synced `packages-info.txt` version header displayed in **About Prism → Licenses**.

## [1.0.1] / [0.1.0] - 2026-12-04

### Added
- Clean **Prism** branding across window title bar, `APP_NAME`, menus, About dialog, custom SVG logo/banner, and GitHub Pages login splash screen (`docs/login/index.html`).
- Folder-rooted **Open in New Tab** in Inventory (`fsinventorycustomtabs.cpp`, `llinventorybridge.cpp`, `menu_inventory.xml`).

### Performance
- Single-pass planar mirror hero reflection with distance gating, occlusion culling, `2/3` viewport width cap, and smoothed pacing hysteresis.
- Optimized SSR raymarching (`screenSpaceReflUtil.glsl`), reflection probe gating (`reflectionProbeF.glsl`), and deferred local light culling.
- Eliminated walking microstutters by staggering far sun shadow cascades (max 1/frame) and de-colliding cubemap probe refreshes.
