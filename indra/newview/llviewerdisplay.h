/**
 * @file llviewerdisplay.h
 * @brief LLViewerDisplay class header file
 *
 * $LicenseInfo:firstyear=2004&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#ifndef LL_LLVIEWERDISPLAY_H
#define LL_LLVIEWERDISPLAY_H

class LLPostProcess;

void display_startup();
void display_cleanup();

void display(bool rebuild = true, F32 zoom_factor = 1.f, int subfield = 0, bool for_snapshot = false);

extern bool gDisplaySwapBuffers;
extern bool gDepthDirty;
extern bool gTeleportDisplay;
extern LLFrameTimer gTeleportDisplayTimer;
extern bool         gForceRenderLandFence;
extern bool gResizeScreenTexture;
extern bool gResizeShadowTexture;
extern bool gWindowResized;

// <FS:Ansariel> Draw Distance stepping; originally based on SpeedRez by Henri Beauchamp, licensed under LGPL
extern F32 gSavedDrawDistance;
extern F32 gLastDrawDistanceStep;

// <FS:Ansariel> FIRE-12004: Attachments getting lost on TP
extern LLFrameTimer gPostTeleportFinishKillObjectDelayTimer;

struct PrismCpuPhaseStats
{
    F64 idle_network_ui_ms = 0.0;
    F64 idle_objectlist_ms = 0.0;
    F64 idle_move_particles_ms = 0.0;
    F64 idle_lod_audio_ms = 0.0;
    F64 idle_total_ms = 0.0;
    F64 pick_setup_ms = 0.0;
    F64 geom_update_ms = 0.0;
    F64 cull_ms = 0.0;
    F64 shadows_impostors_ms = 0.0;
    F64 image_update_ms = 0.0;
    F64 statesort_postsort_ms = 0.0;
    F64 ss_occ_bridges_ms = 0.0;
    F64 ss_vis_groups_drawables_ms = 0.0;
    F64 ps_rebuild_ms = 0.0;
    F64 ps_map_and_sort_ms = 0.0;
    F64 prepass_gbuffer_ms = 0.0;
    F64 deferred_light_alpha_post_ms = 0.0;
    F64 ui_and_swap_ms = 0.0;
    F64 post_display_probes_ms = 0.0;
    F64 display_total_ms = 0.0;
    U32 sample_count = 0;
};

extern PrismCpuPhaseStats gPrismCpuPhaseCur;
void prism_commit_cpu_phase_frame();
PrismCpuPhaseStats prism_get_cpu_phase_averages();

#endif // LL_LLVIEWERDISPLAY_H
