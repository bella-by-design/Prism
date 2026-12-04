/**
 * @file llheroprobemanager.h
 * @brief LLHeroProbeManager class declaration
 *
 * $LicenseInfo:firstyear=2022&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2022, Linden Research, Inc.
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

#pragma once

#include "llreflectionmap.h"
#include "llrendertarget.h"
#include "llcubemaparray.h"
#include "llcubemap.h"
#include "lldrawable.h"

class LLSpatialGroup;
class LLViewerObject;

// number of reflection probes to keep in vram
#define LL_MAX_HERO_PROBE_COUNT 2

struct HeroProbeData
{
    LLMatrix4 heroBox;
    LLVector4 heroSphere;
    GLint     heroShape;
    GLint     heroMipCount;
    GLint     heroProbeCount;
    LLVector4 heroPlanarRight;
    LLVector4 heroPlanarUp;
    LLVector4 heroPlanarAt;
};

class alignas(16) LLHeroProbeManager
{
    LL_ALIGN_NEW
public:
    enum class DetailLevel
    {
        STATIC_ONLY = 0,
        STATIC_AND_DYNAMIC,
        REALTIME = 2
    };

    // allocate an environment map of the given resolution
    LLHeroProbeManager();
    ~LLHeroProbeManager();

    // release any GL state
    void cleanup();

    // maintain reflection probes
    void update();

    void renderProbes();

    // debug display, called from llspatialpartition if reflection
    // probe debug display is active
    void renderDebug();

    // call once at startup to allocate cubemap arrays
    void initReflectionMaps();

    // perform occlusion culling on all active reflection probes
    void doOcclusion();

    void reset();

    bool registerViewerObject(LLVOVolume *drawablep);
    void unregisterViewerObject(LLVOVolume* drawablep);

    bool isMirrorPass() const { return mRenderingMirror; }
    GLuint getPlanarTextureName() const { return mPlanarTexture; }

    LLVector3 mMirrorPosition;
    LLVector3     mMirrorNormal;
    HeroProbeData mHeroData;

private:
    friend class LLPipeline;
    friend class LLReflectionMapManager;

    // update UBO used for rendering (call only once per render pipe flush)
    void updateUniforms();

    // allocate or resize the 2D planar reflection texture to match mHeroProbeRT.screen
    void ensurePlanarTexture(U32 width, U32 height);

    // 2D planar mirror reflection texture (with hardware mipmap chain)
    GLuint mPlanarTexture = 0;
    U32    mPlanarWidth = 0;
    U32    mPlanarHeight = 0;
    bool   mPlanarHDR = true;
    bool   mPlanarValid = false;

    // exact reflected planar camera basis used for the last rendered planar texture
    LLVector4 mPlanarRight;
    LLVector4 mPlanarUp;
    LLVector4 mPlanarAt;

    // legacy cubemap pointer kept null (unused in planar mode)
    LLPointer<LLCubeMapArray> mTexture;

    LLPlane mCurrentClipPlane;

    // list of active reflection maps
    std::vector<LLPointer<LLReflectionMap>> mProbes;

    LLPointer<LLReflectionMap> mDefaultProbe;  // default reflection probe (index 0)

    // number of reflection probes to use for rendering
    U32 mReflectionProbeCount = 0;

    // resolution of reflection probes
    U32 mProbeResolution = 1024;

    // number of mip levels in mPlanarTexture
    U32 mMipCount = 10;

    // maximum LoD of reflection probes (mip levels - 1)
    F32 mMaxProbeLOD = 6.f;

    F32 mHeroProbeStrength = 1.f;
    bool mIsInTransition = false;

    // if true, reset all probe render state on the next update (for teleports and sky changes)
    bool mReset = false;

    bool mRenderingMirror = false;

    std::vector<LLPointer<LLVOVolume>>                       mHeroVOList;
    LLPointer<LLVOVolume>                                 mNearestHero;

    // Part of a hacky workaround to fix #3331.
    bool mInitialized = false;
};

