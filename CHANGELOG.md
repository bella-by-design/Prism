# Changelog

All notable changes to **Prism** are documented in this file.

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
