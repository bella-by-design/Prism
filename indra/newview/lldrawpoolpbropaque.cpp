/**
 * @file lldrawpoolpbropaque.cpp
 * @brief LLDrawPoolGLTFPBR class implementation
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

#include "llviewerprecompiledheaders.h"

#include "lldrawpool.h"
#include "lldrawpoolpbropaque.h"
#include "llviewershadermgr.h"
#include "pipeline.h"
#include "gltfscenemanager.h"

LLDrawPoolGLTFPBR::LLDrawPoolGLTFPBR(U32 type) :
    LLRenderPass(type)
{
    if (type == LLDrawPool::POOL_GLTF_PBR_ALPHA_MASK)
    {
        mRenderType = LLPipeline::RENDER_TYPE_PASS_GLTF_PBR_ALPHA_MASK;
    }
    else
    {
        mRenderType = LLPipeline::RENDER_TYPE_PASS_GLTF_PBR;
    }
}

S32 LLDrawPoolGLTFPBR::getNumDeferredPasses()
{
    return 1;
}

void LLDrawPoolGLTFPBR::renderDeferred(S32 pass)
{
    llassert(!LLPipeline::sRenderingHUDs);

    const bool is_alpha_mask = (mRenderType == LLPipeline::RENDER_TYPE_PASS_GLTF_PBR_ALPHA_MASK);
    LLGLSLShader& shader = is_alpha_mask ? gDeferredPBRAlphaMaskProgram : gDeferredPBROpaqueProgram;
    struct ScopedClipDistance0
    {
        bool active;
        explicit ScopedClipDistance0(bool en) : active(en) { if (active) glEnable(GL_CLIP_DISTANCE0); }
        ~ScopedClipDistance0() { if (active) glDisable(GL_CLIP_DISTANCE0); }
    } mirror_clip(!is_alpha_mask && gPipeline.mHeroProbeManager.isMirrorPass());

    if (is_alpha_mask)
    {
        LL::GLTFSceneManager::instance().renderOpaque();
    }

    if (gPipeline.hasRenderBatches(mRenderType))
    {
        shader.bind();
        pushGLTFBatches(mRenderType);
    }

    if (is_alpha_mask)
    {
        LL::GLTFSceneManager::instance().render(true, true);
    }

    if (gPipeline.hasRenderBatches(mRenderType + 1))
    {
        shader.bind(true);
        pushRiggedGLTFBatches(mRenderType + 1);
    }
}

S32 LLDrawPoolGLTFPBR::getNumPostDeferredPasses()
{
    return 1;
}

void LLDrawPoolGLTFPBR::renderPostDeferred(S32 pass)
{
    if (LLPipeline::sRenderingHUDs)
    {
        gHUDPBROpaqueProgram.bind();
        pushGLTFBatches(mRenderType);
    }
    else if (mRenderType == LLPipeline::RENDER_TYPE_PASS_GLTF_PBR) // HACK -- don't render glow except for the non-alpha masked implementation
    {
        const bool has_static_glow = gPipeline.hasRenderBatches(LLRenderPass::PASS_GLTF_GLOW);
        const bool has_rigged_glow = gPipeline.hasRenderBatches(LLRenderPass::PASS_GLTF_GLOW_RIGGED);
        if (has_static_glow || has_rigged_glow)
        {
            gGL.setColorMask(false, true);
            if (has_static_glow)
            {
                gPBRGlowProgram.bind();
                pushGLTFBatches(LLRenderPass::PASS_GLTF_GLOW);
            }
            if (has_rigged_glow)
            {
                gPBRGlowProgram.bind(true);
                pushRiggedGLTFBatches(LLRenderPass::PASS_GLTF_GLOW_RIGGED);
            }
            gGL.setColorMask(true, false);
        }
    }
}

