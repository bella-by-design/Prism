/**
 * @file lldrawpoolalpha.cpp
 * @brief LLDrawPoolAlpha class implementation
 *
 * $LicenseInfo:firstyear=2002&license=viewerlgpl$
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

#include "llviewerprecompiledheaders.h"

#include "lldrawpoolalpha.h"

#include "llglheaders.h"
#include "llviewercontrol.h"
#include "llcriticaldamp.h"
#include "llfasttimer.h"
#include "llrender.h"

#include "llcubemap.h"
#include "llsky.h"
#include "lldrawable.h"
#include "llface.h"
#include "llviewercamera.h"
#include "llviewertexturelist.h"    // For debugging
#include "llviewerobjectlist.h" // For debugging
#include "llviewerwindow.h"
#include "pipeline.h"
#include "llviewershadermgr.h"
#include "llviewerregion.h"
#include "lldrawpoolwater.h"
#include "llspatialpartition.h"
#include "llglcommonfunc.h"
#include "llvoavatar.h"
#include "gltfscenemanager.h"

#include "llenvironment.h"

bool LLDrawPoolAlpha::sShowDebugAlpha = false;
bool LLDrawPoolAlpha::sShowDebugAlphaRigged = false;

#define current_shader (LLGLSLShader::sCurBoundShaderPtr)

LLVector4 LLDrawPoolAlpha::sWaterPlane;

// minimum alpha before discarding a fragment
static const F32 MINIMUM_ALPHA = 0.004f; // ~ 1/255

// minimum alpha before discarding a fragment when rendering impostors
static const F32 MINIMUM_IMPOSTOR_ALPHA = 0.1f;

LLDrawPoolAlpha::LLDrawPoolAlpha(U32 type) :
        LLRenderPass(type), target_shader(NULL),
        mColorSFactor(LLRender::BF_UNDEF), mColorDFactor(LLRender::BF_UNDEF),
        mAlphaSFactor(LLRender::BF_UNDEF), mAlphaDFactor(LLRender::BF_UNDEF)
{

}

LLDrawPoolAlpha::~LLDrawPoolAlpha()
{
}


void LLDrawPoolAlpha::prerender()
{
    mShaderLevel = LLViewerShaderMgr::instance()->getShaderLevel(LLViewerShaderMgr::SHADER_OBJECT);
}

S32 LLDrawPoolAlpha::getNumPostDeferredPasses()
{
    return 1;
}

// set some common parameters on the given shader to prepare for alpha rendering
static void prepare_alpha_shader(LLGLSLShader* shader, bool deferredEnvironment, F32 water_sign)
{
    static LLCachedControl<F32> displayGamma(gSavedSettings, "RenderDeferredDisplayGamma");
    F32 gamma = displayGamma;

    static LLStaticHashedString waterSign("waterSign");

    // Does this deferred shader need environment uniforms set such as sun_dir, etc. ?
    // NOTE: We don't actually need a gbuffer since we are doing forward rendering (for transparency) post deferred rendering
    // TODO: bindDeferredShader() probably should have the updating of the environment uniforms factored out into updateShaderEnvironmentUniforms()
    // i.e. shaders\class1\deferred\alphaF.glsl
    if (deferredEnvironment)
    {
        shader->mCanBindFast = false;
    }

    shader->bind();
    shader->uniform1f(LLShaderMgr::DISPLAY_GAMMA, (gamma > 0.1f) ? 1.0f / gamma : (1.0f / 2.2f));

    if (LLPipeline::sRenderingHUDs)
    { // for HUD attachments, only the pre-water pass is executed and we never want to clip anything
        LLVector4 near_clip(0, 0, -1, 0);
        shader->uniform1f(waterSign, 1.f);
        shader->uniform4fv(LLShaderMgr::WATER_WATERPLANE, 1, near_clip.mV);
    }
    else
    {
        shader->uniform1f(waterSign, water_sign);
        shader->uniform4fv(LLShaderMgr::WATER_WATERPLANE, 1, LLDrawPoolAlpha::sWaterPlane.mV);
    }

    if (LLPipeline::sImpostorRender)
    {
        shader->setMinimumAlpha(MINIMUM_IMPOSTOR_ALPHA);
    }
    else
    {
        shader->setMinimumAlpha(MINIMUM_ALPHA);
    }

    //also prepare rigged variant
    if (shader->mRiggedVariant && shader->mRiggedVariant != shader)
    {
        prepare_alpha_shader(shader->mRiggedVariant, deferredEnvironment, water_sign);
    }
}

extern bool gCubeSnapshot;

void LLDrawPoolAlpha::renderPostDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;

    if (LLPipeline::isWaterClip() && getType() == LLDrawPool::POOL_ALPHA_PRE_WATER)
    { // don't render alpha objects on the other side of the water plane if water is opaque
        return;
    }

    F32 water_sign = 1.f;

    if (getType() == LLDrawPool::POOL_ALPHA_PRE_WATER)
    {
        water_sign = -1.f;
    }

    if (LLPipeline::sUnderWaterRender)
    {
        water_sign *= -1.f;
    }

    // prepare shaders
    llassert(LLPipeline::sRenderDeferred);

    emissive_shader = &gDeferredEmissiveProgram;
    prepare_alpha_shader(emissive_shader, false, water_sign);

    pbr_emissive_shader = &gPBRGlowProgram;
    prepare_alpha_shader(pbr_emissive_shader, false, water_sign);


    fullbright_shader   =
        (LLPipeline::sImpostorRender) ? &gDeferredFullbrightAlphaMaskProgram :
        (LLPipeline::sRenderingHUDs) ? &gHUDFullbrightAlphaMaskAlphaProgram :
        &gDeferredFullbrightAlphaMaskAlphaProgram;
    prepare_alpha_shader(fullbright_shader, true, water_sign);

    simple_shader   =
        (LLPipeline::sImpostorRender) ? &gDeferredAlphaImpostorProgram :
        (LLPipeline::sRenderingHUDs) ? &gHUDAlphaProgram :
        &gDeferredAlphaProgram;

    prepare_alpha_shader(simple_shader, true, water_sign); //prime simple shader (loads shadow relevant uniforms)

    LLGLSLShader* materialShader = gDeferredMaterialProgram;
    for (int i = 0; i < LLMaterial::SHADER_COUNT*2; ++i)
    {
        prepare_alpha_shader(&materialShader[i], true, water_sign);
    }

    pbr_shader =
        (LLPipeline::sRenderingHUDs) ? &gHUDPBRAlphaProgram :
        &gDeferredPBRAlphaProgram;

    prepare_alpha_shader(pbr_shader, true, water_sign);

    // explicitly unbind here so render loop doesn't make assumptions about the last shader
    // already being setup for rendering
    LLGLSLShader::unbind();

    if (!LLPipeline::sRenderingHUDs)
    {
        // first pass, render rigged objects only and render to depth buffer
        forwardRender(true);
    }

    // second pass, regular forward alpha rendering
    forwardRender();

    // final pass, render to depth for depth of field effects
    if (!LLPipeline::sImpostorRender && LLPipeline::RenderDepthOfField && !gCubeSnapshot && !LLPipeline::sRenderingHUDs && getType() == LLDrawPool::POOL_ALPHA_POST_WATER)
    {
        //update depth buffer sampler
        simple_shader = fullbright_shader = &gDeferredFullbrightAlphaMaskProgram;

        simple_shader->bind();
        simple_shader->setMinimumAlpha(0.33f);

        // mask off color buffer writes as we're only writing to depth buffer
        gGL.setColorMask(false, false);

        // If the face is more than 90% transparent, then don't update the Depth buffer for Dof
        // We don't want the nearly invisible objects to cause of DoF effects
        renderAlpha(getVertexDataMask() | LLVertexBuffer::MAP_TEXTURE_INDEX | LLVertexBuffer::MAP_TANGENT | LLVertexBuffer::MAP_TEXCOORD1 | LLVertexBuffer::MAP_TEXCOORD2,
            true); // <--- discard mostly transparent faces

        gGL.setColorMask(true, false);
    }
}

void LLDrawPoolAlpha::forwardRender(bool rigged)
{
    gPipeline.enableLightsDynamic();

    LLGLSPipelineAlpha gls_pipeline_alpha;

    //enable writing to alpha for emissive effects
    gGL.setColorMask(true, true);

    bool write_depth = rigged ||
        LLDrawPoolWater::sSkipScreenCopy
        // we want depth written so that rendered alpha will
        // contribute to the alpha mask used for impostors
        || LLPipeline::sImpostorRenderAlphaDepthPass
        || getType() == LLDrawPoolAlpha::POOL_ALPHA_PRE_WATER; // needed for accurate water fog


    LLGLDepthTest depth(GL_TRUE, write_depth ? GL_TRUE : GL_FALSE);

    mColorSFactor = LLRender::BF_SOURCE_ALPHA;           // } regular alpha blend
    mColorDFactor = LLRender::BF_ONE_MINUS_SOURCE_ALPHA; // }
    mAlphaSFactor = LLRender::BF_ZERO;                         // } glow suppression
    mAlphaDFactor = LLRender::BF_ONE_MINUS_SOURCE_ALPHA;       // }
    gGL.blendFunc(mColorSFactor, mColorDFactor, mAlphaSFactor, mAlphaDFactor);

    if (rigged && mType == LLDrawPool::POOL_ALPHA_POST_WATER)
    { // draw GLTF scene to depth buffer before rigged alpha
        LL::GLTFSceneManager::instance().render(false, false);
        LL::GLTFSceneManager::instance().render(false, true);
        LL::GLTFSceneManager::instance().render(false, false, true);
        LL::GLTFSceneManager::instance().render(false, true, true);
    }

    // If the face is more than 90% transparent, then don't update the Depth buffer for Dof
    // We don't want the nearly invisible objects to cause of DoF effects
    renderAlpha(getVertexDataMask() | LLVertexBuffer::MAP_TEXTURE_INDEX | LLVertexBuffer::MAP_TANGENT | LLVertexBuffer::MAP_TEXCOORD1 | LLVertexBuffer::MAP_TEXCOORD2, false, rigged);

    gGL.setColorMask(true, false);

    if (!rigged && (LLPipeline::sRenderingHUDs || getType() == LLDrawPoolAlpha::POOL_ALPHA_POST_WATER))
    { //render "highlight alpha" on final non-rigged pass for non-HUDs (HUDs only run pre-water alpha pass)
        // NOTE -- hacky call here protected by !rigged instead of alongside "forwardRender"
        // so renderDebugAlpha is executed while gls_pipeline_alpha and depth GL state
        // variables above are still in scope
        renderDebugAlpha();
    }
}

void LLDrawPoolAlpha::renderDebugAlpha()
{
    if (sShowDebugAlpha && !gCubeSnapshot && !LLPipeline::sReflectionRender)
    {
        gHighlightProgram.bind();
        gGL.diffuseColor4f(1, 0, 0, 1);
        gGL.getTexUnit(0)->bindFast(LLViewerFetchedTexture::getSmokeImage());


        renderAlphaHighlight();

        pushUntexturedBatches(LLRenderPass::PASS_ALPHA_MASK);
        pushUntexturedBatches(LLRenderPass::PASS_ALPHA_INVISIBLE);

        // Material alpha mask
        gGL.diffuseColor4f(0, 0, 1, 1);
        pushUntexturedBatches(LLRenderPass::PASS_MATERIAL_ALPHA_MASK);
        pushUntexturedBatches(LLRenderPass::PASS_NORMMAP_MASK);
        pushUntexturedBatches(LLRenderPass::PASS_SPECMAP_MASK);
        pushUntexturedBatches(LLRenderPass::PASS_NORMSPEC_MASK);
        pushUntexturedBatches(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK);
        pushUntexturedBatches(LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK);

        gGL.diffuseColor4f(0, 1, 0, 1);
        pushUntexturedBatches(LLRenderPass::PASS_INVISIBLE);
        // <FS:Beq> FIRE-32132 et al. Allow rigged mesh transparency highlights to be toggled
        if (sShowDebugAlphaRigged)
        {
        // </FS:Beq>
        gHighlightProgram.mRiggedVariant->bind();
        gGL.diffuseColor4f(0, 1, 0, 1);// <FS:Beq/> FIRE-32132 et al. (can plain PASS_ALPHA_MASK_RIGGED exist?) paint it green if so.
        pushRiggedBatches(LLRenderPass::PASS_ALPHA_MASK_RIGGED, false);
        pushRiggedBatches(LLRenderPass::PASS_ALPHA_INVISIBLE_RIGGED, false);

        // Material alpha mask
        gGL.diffuseColor4f(0, 1, 1, 1);// <FS:Beq/> FIRE-32132 et al. Allow rigged mesh transparency highlights to be toggled
        pushRiggedBatches(LLRenderPass::PASS_MATERIAL_ALPHA_MASK_RIGGED, false);
        pushRiggedBatches(LLRenderPass::PASS_NORMMAP_MASK_RIGGED, false);
        pushRiggedBatches(LLRenderPass::PASS_SPECMAP_MASK_RIGGED, false);
        pushRiggedBatches(LLRenderPass::PASS_NORMSPEC_MASK_RIGGED, false);
        pushRiggedBatches(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED, false);
        pushRiggedBatches(LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK_RIGGED, false);

        gGL.diffuseColor4f(0, 1, 0, 1);
        pushRiggedBatches(LLRenderPass::PASS_INVISIBLE_RIGGED, false);
        // <FS:Beq> FIRE-32132 et al. Allow rigged mesh transparency highlights to be toggled
        }
        // </FS:Beq>
        LLGLSLShader::sCurBoundShaderPtr->unbind();
    }
}

void LLDrawPoolAlpha::renderAlphaHighlight()
{
    for (int pass = 0; pass < 2; ++pass)
    { //two passes, one rigged and one not
        const LLVOAvatar* lastAvatar = nullptr;
        U64 lastMeshId = 0;
        bool skipLastSkin = false;

        LLCullResult::sg_iterator begin = pass == 0 ? gPipeline.beginAlphaGroups() : gPipeline.beginRiggedAlphaGroups();
        LLCullResult::sg_iterator end = pass == 0 ? gPipeline.endAlphaGroups() : gPipeline.endRiggedAlphaGroups();

        for (LLCullResult::sg_iterator i = begin; i != end; ++i)
        {
            LLSpatialGroup* group = *i;
            if (group->getSpatialPartition()->mRenderByGroup &&
                !group->isDead())
            {
                LLSpatialGroup::drawmap_elem_t& draw_info = group->mDrawMap[LLRenderPass::PASS_ALPHA+pass]; // <-- hacky + pass to use PASS_ALPHA_RIGGED on second pass

                for (LLSpatialGroup::drawmap_elem_t::iterator k = draw_info.begin(); k != draw_info.end(); ++k)
                {
                    LLDrawInfo& params = **k;

                    bool rigged = (params.mAvatar != nullptr);
                    gHighlightProgram.bind(rigged);

                    if (rigged)
                    {
                        if (!uploadMatrixPalette(params.mAvatar, params.mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
                        { // failed to upload matrix palette, skip rendering
                            continue;
                        }
                    }

                    // <FS:Beq> FIRE-32132 et al. Allow rigged mesh transparency highlights to be toggled
                    if (rigged && !sShowDebugAlphaRigged)
                    {
                        // if we don't want to show rigged alpha highlights then skip
                        continue;
                    }
                    else if (rigged && sShowDebugAlphaRigged)
                    {
                        // if we do and this is rigged then use a different colour
                        gGL.diffuseColor4f(1, 0.5, 0, 1);
                    }
                    else // NB dangling else to drop through to "normal behaviour"
                    // </FS:Beq>
                    gGL.diffuseColor4f(1, 0, 0, 1);
                    LLRenderPass::applyModelMatrix(params);
                    params.mVertexBuffer->setBuffer();
                    params.mVertexBuffer->drawRange(LLRender::TRIANGLES, params.mStart, params.mEnd, params.mCount, params.mOffset);
                }
            }
        }
    }

    // make sure static version of highlight shader is bound before returning
    gHighlightProgram.bind();
}

inline bool IsFullbright(LLDrawInfo& params)
{
    return params.mFullbright;
}

inline bool IsMaterial(LLDrawInfo& params)
{
    return params.mMaterial != nullptr;
}

inline bool IsEmissive(LLDrawInfo& params)
{
    return params.mVertexBuffer->hasDataType(LLVertexBuffer::TYPE_EMISSIVE);
}

inline void Draw(LLDrawInfo* draw, U32 mask)
{
    draw->mVertexBuffer->setBuffer();
    LLRenderPass::applyModelMatrix(*draw);
    draw->mVertexBuffer->drawRange(LLRender::TRIANGLES, draw->mStart, draw->mEnd, draw->mCount, draw->mOffset);
}

static LLViewerTexture* sAlphaLastDiffuse = nullptr;
static LLGLSLShader* sAlphaLastDiffuseShader = nullptr;

bool LLDrawPoolAlpha::TexSetup(LLDrawInfo* draw, bool use_material)
{
    bool tex_setup = false;

    if (draw->mGLTFMaterial)
    {
        sAlphaLastDiffuseShader = nullptr;
        if (draw->mTextureMatrix)
        {
            tex_setup = true;
            gGL.getTexUnit(0)->activate();
            gGL.matrixMode(LLRender::MM_TEXTURE);
            gGL.loadMatrix((GLfloat*)draw->mTextureMatrix->mMatrix);
            gPipeline.mTextureMatrixOps++;
        }
    }
    else
    {
        if (!LLPipeline::sRenderingHUDs && use_material && current_shader)
        {
            if (draw->mNormalMap)
            {
                current_shader->bindTexture(LLShaderMgr::BUMP_MAP, draw->mNormalMap);
            }

            if (draw->mSpecularMap)
            {
                current_shader->bindTexture(LLShaderMgr::SPECULAR_MAP, draw->mSpecularMap);
            }
        }
        else if (current_shader == simple_shader || current_shader == simple_shader->mRiggedVariant)
        {
            // Flat normal / white specular maps are already bound once per shader switch in renderAlpha.
        }
        if (draw->mTextureList.size() > 1)
        {
            sAlphaLastDiffuseShader = nullptr;
            for (U32 i = 0; i < draw->mTextureList.size(); ++i)
            {
                if (draw->mTextureList[i].notNull())
                {
                    gGL.getTexUnit(i)->bindFast(draw->mTextureList[i]);
                }
            }
        }
        else
        { //not batching textures or batch has only 1 texture -- might need a texture matrix
            if (draw->mTexture.notNull())
            {
                LLViewerTexture* tex = draw->mTexture.get();
                if (tex != sAlphaLastDiffuse || current_shader != sAlphaLastDiffuseShader)
                {
                    if (use_material)
                    {
                        current_shader->bindTexture(LLShaderMgr::DIFFUSE_MAP, draw->mTexture);
                    }
                    else
                    {
                        gGL.getTexUnit(0)->bindFast(draw->mTexture);
                    }
                    sAlphaLastDiffuse = tex;
                    sAlphaLastDiffuseShader = current_shader;
                }

                if (draw->mTextureMatrix)
                {
                    tex_setup = true;
                    gGL.getTexUnit(0)->activate();
                    gGL.matrixMode(LLRender::MM_TEXTURE);
                    gGL.loadMatrix((GLfloat*)draw->mTextureMatrix->mMatrix);
                    gPipeline.mTextureMatrixOps++;
                }
            }
            else
            {
                if (sAlphaLastDiffuse != nullptr || current_shader != sAlphaLastDiffuseShader)
                {
                    gGL.getTexUnit(0)->unbindFast(LLTexUnit::TT_TEXTURE);
                    sAlphaLastDiffuse = nullptr;
                    sAlphaLastDiffuseShader = current_shader;
                }
            }
        }
    }

    return tex_setup;
}

void LLDrawPoolAlpha::RestoreTexSetup(bool tex_setup)
{
    if (tex_setup)
    {
        gGL.getTexUnit(0)->activate();
        gGL.matrixMode(LLRender::MM_TEXTURE);
        gGL.loadIdentity();
        gGL.matrixMode(LLRender::MM_MODELVIEW);
    }
}

void LLDrawPoolAlpha::drawEmissive(LLDrawInfo* draw)
{
    LLGLSLShader::sCurBoundShaderPtr->uniform1f(LLShaderMgr::EMISSIVE_BRIGHTNESS, 1.f);
    draw->mVertexBuffer->setBuffer();
    draw->mVertexBuffer->drawRange(LLRender::TRIANGLES, draw->mStart, draw->mEnd, draw->mCount, draw->mOffset);
}


void LLDrawPoolAlpha::renderEmissives(std::vector<LLDrawInfo*>& emissives)
{
    sAlphaLastDiffuseShader = nullptr;
    emissive_shader->bind();
    emissive_shader->uniform1f(LLShaderMgr::EMISSIVE_BRIGHTNESS, 1.f);

    for (LLDrawInfo* draw : emissives)
    {
        bool tex_setup = TexSetup(draw, false);
        drawEmissive(draw);
        RestoreTexSetup(tex_setup);
    }
}

void LLDrawPoolAlpha::renderPbrEmissives(std::vector<LLDrawInfo*>& emissives)
{
    pbr_emissive_shader->bind();

    for (LLDrawInfo* draw : emissives)
    {
        llassert(draw->mGLTFMaterial);
        LLGLDisable cull_face(draw->mGLTFMaterial->mDoubleSided ? GL_CULL_FACE : 0);
        draw->mGLTFMaterial->bind(draw->mTexture);
        draw->mVertexBuffer->setBuffer();
        draw->mVertexBuffer->drawRange(LLRender::TRIANGLES, draw->mStart, draw->mEnd, draw->mCount, draw->mOffset);
    }
}

void LLDrawPoolAlpha::renderRiggedEmissives(std::vector<LLDrawInfo*>& emissives)
{
    sAlphaLastDiffuseShader = nullptr;
    LLGLDepthTest depth(GL_TRUE, GL_FALSE); //disable depth writes since "emissive" is additive so sorting doesn't matter
    LLGLSLShader* shader = emissive_shader->mRiggedVariant;
    shader->bind();
    shader->uniform1f(LLShaderMgr::EMISSIVE_BRIGHTNESS, 1.f);

    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    bool skipLastSkin = false;

    for (LLDrawInfo* draw : emissives)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWPOOL("Emissives");

        if (uploadMatrixPalette(draw->mAvatar, draw->mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
        {
            bool tex_setup = TexSetup(draw, false);
            drawEmissive(draw);
            RestoreTexSetup(tex_setup);
        }
    }
}

void LLDrawPoolAlpha::renderRiggedPbrEmissives(std::vector<LLDrawInfo*>& emissives)
{
    LLGLDepthTest depth(GL_TRUE, GL_FALSE); //disable depth writes since "emissive" is additive so sorting doesn't matter
    pbr_emissive_shader->bind(true);

    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    bool skipLastSkin = false;

    for (LLDrawInfo* draw : emissives)
    {
        if (!uploadMatrixPalette(draw->mAvatar, draw->mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
        { // failed to upload matrix palette, skip rendering
            continue;
        }

        LLGLDisable cull_face(draw->mGLTFMaterial->mDoubleSided ? GL_CULL_FACE : 0);
        draw->mGLTFMaterial->bind(draw->mTexture);
        draw->mVertexBuffer->setBuffer();
        draw->mVertexBuffer->drawRange(LLRender::TRIANGLES, draw->mStart, draw->mEnd, draw->mCount, draw->mOffset);
    }
}

void LLDrawPoolAlpha::renderAlpha(U32 mask, bool depth_only, bool rigged)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    sAlphaLastDiffuseShader = nullptr;
    gPipeline.beginAlphaPassShaderCache();
    bool initialized_lighting = false;
    bool light_enabled = true;

    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    const LLGLSLShader* lastAvatarShader = nullptr;
    bool skipLastSkin = false;

    U32 last_blend_src = 0xFFFFFFFF;
    U32 last_blend_dst = 0xFFFFFFFF;
    LLGLSLShader* last_uniform_shader = nullptr;
    LLVector4 last_spec_color(-1.f, -1.f, -1.f, -1.f);
    F32 last_env_intensity = -1.f;
    F32 last_brightness = -1.f;
    bool flat_maps_bound = false;
    LLVertexBuffer* last_vb = nullptr;

    // Phase 3B: Back-to-front order-preserving Alpha Bindless MDI run accumulator.
    // Consecutive Mega-Arena draws sharing the same shader & blend mode coalesce into 1 MDI call
    // with zero per-face bindFast / uniform / setBuffer calls while preserving exact Z-sort order.
    static LLCachedControl<bool> sUseAlphaMDI(gSavedSettings, "RenderUseAlphaMDI", true);
    const bool use_alpha_mdi = sUseAlphaMDI && !LLPipeline::sRenderingHUDs && !depth_only && !LLPipeline::sImpostorRender
        && gGLManager.mHasRiggedSSBO && gGLManager.mHasBindlessTexture && glMultiDrawElementsIndirect
        && (rigged ? LLVertexBuffer::isMegaArenaActive() : LLVertexBuffer::isStaticMegaArenaActive());
    const LLVertexBuffer::eMegaArenaKind alpha_mega_kind = rigged ? LLVertexBuffer::MEGA_RIGGED : LLVertexBuffer::MEGA_STATIC;
    static std::vector<LLVertexBuffer::DrawElementsIndirectCommand> sAlphaMdiCmds;
    static std::vector<LLVertexBuffer::RiggedDrawData> sAlphaMdiData;
    sAlphaMdiCmds.clear();
    sAlphaMdiData.clear();
    LLGLSLShader* alphaMdiShader = nullptr;
    const LLMatrix4* alphaMdiModelMat = nullptr;
    bool alphaMdiFullbright = false;
    U32 alphaMdiBlendSrc = 0xFFFFFFFF;
    U32 alphaMdiBlendDst = 0xFFFFFFFF;
    const LLVOAvatar* mdiLastAvatar = nullptr;
    U64 mdiLastMeshId = 0;
    bool mdiLastValid = false;
    U32 mdiLastBaseInst = 0u;

    auto flushAlphaMdi = [&]() {
        if (sAlphaMdiCmds.empty())
        {
            return;
        }
        if (current_shader != alphaMdiShader)
        {
            gPipeline.bindDeferredShaderAlphaPass(*alphaMdiShader);
            last_uniform_shader = nullptr;
            flat_maps_bound = false;
            last_vb = nullptr;
            if (alphaMdiFullbright)
            {
                S32 channel = alphaMdiShader->enableTexture(LLShaderMgr::EXPOSURE_MAP);
                if (channel > -1 && gGL.getTexUnit(channel)->getCurrTexture() != gPipeline.mExposureMap.getTexture())
                {
                    gGL.getTexUnit(channel)->bind(&gPipeline.mExposureMap);
                }
            }
        }
        if (alphaMdiBlendSrc != last_blend_src || alphaMdiBlendDst != last_blend_dst)
        {
            gGL.blendFunc((LLRender::eBlendFactor)alphaMdiBlendSrc, (LLRender::eBlendFactor)alphaMdiBlendDst, mAlphaSFactor, mAlphaDFactor);
            last_blend_src = alphaMdiBlendSrc;
            last_blend_dst = alphaMdiBlendDst;
        }
        if (gGLLastMatrix != alphaMdiModelMat)
        {
            LLRenderPass::applyModelMatrix(alphaMdiModelMat);
        }
        gGL.syncMatrices();
        if (rigged)
        {
            LLVOAvatar::bindBoneSSBO();
        }
        LLVertexBuffer::bindMegaArenaForDraw(current_shader->mAttributeMask, alpha_mega_kind);
        LLVertexBuffer::submitBindlessMultiDrawIndirect(LLRender::TRIANGLES, GL_UNSIGNED_SHORT,
            sAlphaMdiCmds.data(), sAlphaMdiData.data(), static_cast<U32>(sAlphaMdiCmds.size()));
        LLVertexBuffer::resetBindlessDrawData();
        sAlphaMdiCmds.clear();
        sAlphaMdiData.clear();
        alphaMdiShader = nullptr;
        last_vb = nullptr;
        last_uniform_shader = nullptr;
        sAlphaLastDiffuseShader = nullptr;
    };

    LLCullResult::sg_iterator begin;
    LLCullResult::sg_iterator end;

    if (rigged)
    {
        begin = gPipeline.beginRiggedAlphaGroups();
        end = gPipeline.endRiggedAlphaGroups();
    }
    else
    {
        begin = gPipeline.beginAlphaGroups();
        end = gPipeline.endAlphaGroups();
    }

    LLEnvironment& env = LLEnvironment::instance();
    F32 water_height = env.getWaterHeight();

    bool above_water = getType() == LLDrawPool::POOL_ALPHA_POST_WATER;
    if (LLPipeline::sUnderWaterRender)
    {
        above_water = !above_water;
    }


    for (LLCullResult::sg_iterator i = begin; i != end; ++i)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWPOOL("renderAlpha - group");
        LLSpatialGroup* group = *i;
        llassert(group);
        llassert(group->getSpatialPartition());

        if (group->getSpatialPartition()->mRenderByGroup &&
            !group->isDead())
        {

            LLSpatialBridge* bridge = group->getSpatialPartition()->asBridge();
            const LLVector4a* ext = bridge ? bridge->getSpatialExtents() : group->getExtents();

            if (!LLPipeline::sRenderingHUDs) // ignore above/below water for HUD render
            {
                if (above_water)
                { // reject any spatial groups that have no part above water
                    if (ext[1].getF32ptr()[2] < water_height)
                    {
                        continue;
                    }
                }
                else
                { // reject any spatial groups that he no part below water
                    if (ext[0].getF32ptr()[2] > water_height)
                    {
                        continue;
                    }
                }
            }

            static std::vector<LLDrawInfo*> emissives;
            static std::vector<LLDrawInfo*> rigged_emissives;
            static std::vector<LLDrawInfo*> pbr_emissives;
            static std::vector<LLDrawInfo*> pbr_rigged_emissives;

            emissives.resize(0);
            rigged_emissives.resize(0);
            pbr_emissives.resize(0);
            pbr_rigged_emissives.resize(0);

            bool is_particle_or_hud_particle = group->getSpatialPartition()->mPartitionType == LLViewerRegion::PARTITION_PARTICLE
                                                      || group->getSpatialPartition()->mPartitionType == LLViewerRegion::PARTITION_HUD_PARTICLE;

            // <FS:LO> Dont suspend partical processing while particles are hidden, just skip over drawing them
            if(!(gPipeline.sRenderParticles) && (
                                                 group->getSpatialPartition()->mPartitionType == LLViewerRegion::PARTITION_PARTICLE ||
                                                 group->getSpatialPartition()->mPartitionType == LLViewerRegion::PARTITION_HUD_PARTICLE))
            {
                continue;
            }
            // </FS:LO>

            bool disable_cull = is_particle_or_hud_particle;
            if (disable_cull && !sAlphaMdiCmds.empty())
            {
                flushAlphaMdi();
            }
            LLGLDisable cull(disable_cull ? GL_CULL_FACE : 0);

            LLSpatialGroup::drawmap_elem_t& draw_info = rigged ? group->mDrawMap[LLRenderPass::PASS_ALPHA_RIGGED] : group->mDrawMap[LLRenderPass::PASS_ALPHA];

            bool cull_disabled_mat = false;

            const auto k_end = draw_info.end();
            for (LLSpatialGroup::drawmap_elem_t::iterator k = draw_info.begin(); k != k_end; ++k)
            {
#if defined(_MSC_VER)
                if (k + 2 < k_end)
                {
                    LLDrawInfo* pf = *(k + 2);
                    _mm_prefetch(reinterpret_cast<const char*>(pf), _MM_HINT_T0);
                    if (pf)
                    {
                        _mm_prefetch(reinterpret_cast<const char*>(pf->mVertexBuffer.get()), _MM_HINT_T0);
                    }
                }
#endif
                LLDrawInfo& params = **k;
                if ((bool)params.mAvatar != rigged)
                {
                    continue;
                }

                LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWPOOL("ra - push batch");

                LLMaterial* mat = NULL;
                LLGLTFMaterial *gltf_mat = params.mGLTFMaterial;

                // Fast path: order-preserving Bindless MDI for non-GLTF Mega-Arena alpha faces
                if (use_alpha_mdi && !disable_cull && gltf_mat == nullptr
                    && (!rigged || params.mModelMatrix == nullptr)
                    && params.mTextureMatrix == nullptr
                    && params.mTextureList.size() <= 1
                    && (!rigged || params.mSkinInfo != nullptr)
                    && (params.mBlendFuncSrc == LLRender::BF_SOURCE_ALPHA || params.mBlendFuncDst == LLRender::BF_SOURCE_ALPHA))
                {
                    LLVertexBuffer* vb = params.mVertexBuffer.get();
                    if (vb && (rigged ? vb->isMegaArena() : vb->isStaticMegaArena()))
                    {
                        mat = params.mMaterial;
                        LLGLSLShader* mdi_target = nullptr;
                        if (mat)
                        {
                            llassert(params.mShaderMask < LLMaterial::SHADER_COUNT);
                            mdi_target = &(gDeferredMaterialProgram[params.mShaderMask]);
                        }
                        else if (!params.mFullbright)
                        {
                            mdi_target = simple_shader;
                        }
                        else
                        {
                            mdi_target = fullbright_shader;
                        }
                        if (rigged && mdi_target)
                        {
                            mdi_target = mdi_target->mRiggedVariant;
                        }

                        if (mdi_target && mdi_target->mHasRiggedBindless)
                        {
                            auto resolveBindless = [](LLTexture* t) -> U64 {
                                if (!t) return 0ull;
                                LLImageGL* gl_t = t->getGLTexture();
                                if (gl_t && gl_t->getTexName() != 0 && gl_t->getTarget() == LLTexUnit::TT_TEXTURE)
                                {
                                    t->setActive();
                                    const U32 prev_tex0 = gGL.getTexUnit(0)->getCurrTexture();
                                    const U64 handle = gl_t->getBindlessHandle();
                                    if (gGL.getTexUnit(0)->getCurrTexture() != prev_tex0)
                                    {
                                        // getBindlessHandle() bound unit 0 to flush dirty sampler params
                                        sAlphaLastDiffuseShader = nullptr;
                                    }
                                    return handle;
                                }
                                return 0ull;
                            };

                            LLTexture* dtex = params.mTexture.get();
                            if (!dtex) dtex = LLViewerFetchedTexture::sWhiteImagep.get();
                            const U64 dh = resolveBindless(dtex);
                            const U64 nh = (mat && params.mNormalMap) ? resolveBindless(params.mNormalMap.get()) : 0ull;
                            const U64 sh = (mat && params.mSpecularMap) ? resolveBindless(params.mSpecularMap.get()) : 0ull;
                            const bool handles_ok = (dh != 0ull)
                                && (!mat || !params.mNormalMap || nh != 0ull)
                                && (!mat || !params.mSpecularMap || sh != 0ull);

                            if (handles_ok)
                            {
                                bool skin_ok = true;
                                U32 base_inst = 0u;
                                if (rigged)
                                {
                                    if (LLVertexBuffer::isRiggedPreSkinActive())
                                    {
                                        skin_ok = vb->isPreSkinnedThisFrame(gFrameCount);
                                        base_inst = 0xFFFFFFFFu;
                                    }
                                    else
                                    {
                                        if (params.mAvatar != mdiLastAvatar || params.mSkinInfo->mHash != mdiLastMeshId)
                                        {
                                            const LLVOAvatar::MatrixPaletteCache& mpc = params.mAvatar->updateSkinInfoMatrixPalette(params.mSkinInfo);
                                            mdiLastAvatar = params.mAvatar;
                                            mdiLastMeshId = params.mSkinInfo->mHash;
                                            mdiLastValid = (mpc.mJointCount > 0 && mpc.mUboOffset != 0xFFFFFFFFu);
                                            mdiLastBaseInst = mdiLastValid ? LLVOAvatar::getBoneBaseInstance(mpc) : 0u;
                                        }
                                        skin_ok = mdiLastValid;
                                        base_inst = mdiLastBaseInst;
                                    }
                                }
                                if (skin_ok)
                                {
                                    if (cull_disabled_mat)
                                    {
                                        flushAlphaMdi();
                                        glEnable(GL_CULL_FACE);
                                        cull_disabled_mat = false;
                                    }
                                    const LLMatrix4* mdi_model_mat = rigged ? nullptr : params.mModelMatrix;
                                    if (!sAlphaMdiCmds.empty()
                                        && (mdi_target != alphaMdiShader
                                            || mdi_model_mat != alphaMdiModelMat
                                            || params.mBlendFuncSrc != alphaMdiBlendSrc
                                            || params.mBlendFuncDst != alphaMdiBlendDst))
                                    {
                                        flushAlphaMdi();
                                    }
                                    if (sAlphaMdiCmds.empty())
                                    {
                                        alphaMdiShader = mdi_target;
                                        alphaMdiModelMat = mdi_model_mat;
                                        alphaMdiFullbright = (!mat && params.mFullbright);
                                        alphaMdiBlendSrc = params.mBlendFuncSrc;
                                        alphaMdiBlendDst = params.mBlendFuncDst;
                                    }
                                    if (vb->isMapped())
                                    {
                                        vb->unmapBuffer();
                                    }
                                    const U32 first_idx = vb->getMegaFirstIndex() + params.mOffset;
                                    const S32 base_vert = vb->getMegaBaseVertex();
                                    const U32 dlo = static_cast<U32>(dh & 0xFFFFFFFFull);
                                    const U32 dhi = static_cast<U32>(dh >> 32);
                                    const U32 nlo = static_cast<U32>(nh & 0xFFFFFFFFull);
                                    const U32 nhi = static_cast<U32>(nh >> 32);
                                    const U32 slo = static_cast<U32>(sh & 0xFFFFFFFFull);
                                    const U32 shi = static_cast<U32>(sh >> 32);
                                    const LLVector4 sc = mat ? params.mSpecColor : LLVector4(1.f, 1.f, 1.f, 1.f);
                                    const F32 env_i = mat ? params.mEnvIntensity : 0.f;
                                    const F32 bright = mat ? (params.mFullbright ? 1.f : 0.f) : 1.f;

                                    bool merged = false;
                                    if (!sAlphaMdiCmds.empty())
                                    {
                                        auto& pc = sAlphaMdiCmds.back();
                                        const auto& pd = sAlphaMdiData.back();
                                        if (pc.baseVertex == base_vert
                                            && pc.baseInstance == base_inst
                                            && pc.firstIndex + pc.count == first_idx
                                            && pd.diffuseLo == dlo && pd.diffuseHi == dhi
                                            && pd.normLo == nlo && pd.normHi == nhi
                                            && pd.specLo == slo && pd.specHi == shi
                                            && pd.specColor[0] == sc.mV[0] && pd.specColor[1] == sc.mV[1]
                                            && pd.specColor[2] == sc.mV[2] && pd.specColor[3] == sc.mV[3]
                                            && pd.params[1] == env_i && pd.params[2] == bright)
                                        {
                                            pc.count += params.mCount;
                                            merged = true;
                                        }
                                    }
                                    if (!merged)
                                    {
                                        sAlphaMdiCmds.push_back({ params.mCount, 1u, first_idx, base_vert, base_inst });
                                        LLVertexBuffer::RiggedDrawData dd{};
                                        dd.diffuseLo = dlo; dd.diffuseHi = dhi;
                                        dd.normLo = nlo;    dd.normHi = nhi;
                                        dd.specLo = slo;    dd.specHi = shi;
                                        dd.specColor[0] = sc.mV[0];
                                        dd.specColor[1] = sc.mV[1];
                                        dd.specColor[2] = sc.mV[2];
                                        dd.specColor[3] = sc.mV[3];
                                        dd.params[0] = MINIMUM_ALPHA;
                                        dd.params[1] = env_i;
                                        dd.params[2] = bright;
                                        sAlphaMdiData.push_back(dd);
                                    }

                                    if (getType() != LLDrawPool::POOL_ALPHA_PRE_WATER
                                        && vb->hasDataType(LLVertexBuffer::TYPE_EMISSIVE))
                                    {
                                        if (rigged) rigged_emissives.push_back(&params);
                                        else emissives.push_back(&params);
                                    }
                                    continue;
                                }
                            }
                        }
                    }
                }

                if (!sAlphaMdiCmds.empty())
                {
                    flushAlphaMdi();
                }

                if (params.mModelMatrix != gGLLastMatrix)
                {
                    LLRenderPass::applyModelMatrix(params);
                }

                const bool want_disable_cull = (gltf_mat && gltf_mat->mDoubleSided);
                if (!disable_cull && want_disable_cull != cull_disabled_mat)
                {
                    if (want_disable_cull) glDisable(GL_CULL_FACE);
                    else glEnable(GL_CULL_FACE);
                    cull_disabled_mat = want_disable_cull;
                }

                if (gltf_mat && gltf_mat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND)
                {
                    target_shader = pbr_shader;
                    if (params.mAvatar != nullptr)
                    {
                        target_shader = target_shader->mRiggedVariant;
                    }

                    // shader must be bound before LLGLTFMaterial::bind
                    if (current_shader != target_shader)
                    {
                        gPipeline.bindDeferredShaderAlphaPass(*target_shader);
                        last_uniform_shader = nullptr;
                        flat_maps_bound = false;
                        last_vb = nullptr;
                    }

                    params.mGLTFMaterial->bind(params.mTexture);
                }
                else
                {
                    mat = LLPipeline::sRenderingHUDs ? nullptr : params.mMaterial;

                    if (params.mFullbright)
                    {
                        // Turn off lighting if it hasn't already been so.
                        if (light_enabled || !initialized_lighting)
                        {
                            initialized_lighting = true;
                            target_shader = fullbright_shader;

                            light_enabled = false;
                        }
                    }
                    // Turn on lighting if it isn't already.
                    else if (!light_enabled || !initialized_lighting)
                    {
                        initialized_lighting = true;
                        target_shader = simple_shader;
                        light_enabled = true;
                    }

                    if (LLPipeline::sRenderingHUDs)
                    {
                        target_shader = fullbright_shader;
                    }
                    else if (mat)
                    {
                        U32 mask = params.mShaderMask;

                        llassert(mask < LLMaterial::SHADER_COUNT);
                        target_shader = &(gDeferredMaterialProgram[mask]);
                    }
                    else if (!params.mFullbright)
                    {
                        target_shader = simple_shader;
                    }
                    else
                    {
                        target_shader = fullbright_shader;
                    }

                    if (params.mAvatar != nullptr)
                    {
                        llassert(target_shader->mRiggedVariant != nullptr);
                        target_shader = target_shader->mRiggedVariant;
                    }

                    if (current_shader != target_shader)
                    {// If we need shaders, and we're not ALREADY using the proper shader, then bind it
                    // (this way we won't rebind shaders unnecessarily).
                        gPipeline.bindDeferredShaderAlphaPass(*target_shader);
                        last_uniform_shader = nullptr;
                        flat_maps_bound = false;
                        last_vb = nullptr;

                        if (params.mFullbright)
                        { // make sure the bind the exposure map for fullbright shaders so they can cancel out exposure
                            S32 channel = target_shader->enableTexture(LLShaderMgr::EXPOSURE_MAP);
                            if (channel > -1 && gGL.getTexUnit(channel)->getCurrTexture() != gPipeline.mExposureMap.getTexture())
                            {
                                gGL.getTexUnit(channel)->bind(&gPipeline.mExposureMap);
                            }
                        }
                    }

                    LLVector4 spec_color(1, 1, 1, 1);
                    F32 env_intensity = 0.0f;
                    F32 brightness = 1.0f;

                    // We have a material.  Supply the appropriate data here.
                    if (mat)
                    {
                        spec_color = params.mSpecColor;
                        env_intensity = params.mEnvIntensity;
                        brightness = params.mFullbright ? 1.f : 0.f;
                    }

                    if (current_shader)
                    {
                        if (current_shader != last_uniform_shader)
                        {
                            current_shader->uniform4f(LLShaderMgr::SPECULAR_COLOR, spec_color.mV[VRED], spec_color.mV[VGREEN], spec_color.mV[VBLUE], spec_color.mV[VALPHA]);
                            current_shader->uniform1f(LLShaderMgr::ENVIRONMENT_INTENSITY, env_intensity);
                            current_shader->uniform1f(LLShaderMgr::EMISSIVE_BRIGHTNESS, brightness);
                            last_uniform_shader = current_shader;
                            last_spec_color = spec_color;
                            last_env_intensity = env_intensity;
                            last_brightness = brightness;
                        }
                        else
                        {
                            if (spec_color != last_spec_color)
                            {
                                current_shader->uniform4f(LLShaderMgr::SPECULAR_COLOR, spec_color.mV[VRED], spec_color.mV[VGREEN], spec_color.mV[VBLUE], spec_color.mV[VALPHA]);
                                last_spec_color = spec_color;
                            }
                            if (env_intensity != last_env_intensity)
                            {
                                current_shader->uniform1f(LLShaderMgr::ENVIRONMENT_INTENSITY, env_intensity);
                                last_env_intensity = env_intensity;
                            }
                            if (brightness != last_brightness)
                            {
                                current_shader->uniform1f(LLShaderMgr::EMISSIVE_BRIGHTNESS, brightness);
                                last_brightness = brightness;
                            }
                        }
                    }
                }

                if (params.mAvatar && !uploadMatrixPalette(params.mAvatar, params.mSkinInfo, lastAvatar, lastMeshId, lastAvatarShader, skipLastSkin))
                {
                    continue;
                }

                if (!mat && !gltf_mat && (current_shader == simple_shader || current_shader == simple_shader->mRiggedVariant))
                {
                    if (!flat_maps_bound)
                    {
                        current_shader->bindTexture(LLShaderMgr::BUMP_MAP, LLViewerFetchedTexture::sFlatNormalImagep);
                        current_shader->bindTexture(LLShaderMgr::SPECULAR_MAP, LLViewerFetchedTexture::sWhiteImagep);
                        flat_maps_bound = true;
                    }
                }
                else if (mat)
                {
                    flat_maps_bound = false;
                }

                bool tex_setup = TexSetup(&params, (mat != nullptr));

                {
                    if (params.mBlendFuncSrc != last_blend_src || params.mBlendFuncDst != last_blend_dst)
                    {
                        gGL.blendFunc((LLRender::eBlendFactor) params.mBlendFuncSrc, (LLRender::eBlendFactor) params.mBlendFuncDst, mAlphaSFactor, mAlphaDFactor);
                        last_blend_src = params.mBlendFuncSrc;
                        last_blend_dst = params.mBlendFuncDst;
                    }

                    bool reset_minimum_alpha = false;
                    if (!LLPipeline::sImpostorRender &&
                        params.mBlendFuncDst != LLRender::BF_SOURCE_ALPHA &&
                        params.mBlendFuncSrc != LLRender::BF_SOURCE_ALPHA)
                    { // this draw call has a custom blend function that may require rendering of "invisible" fragments
                        current_shader->setMinimumAlpha(0.f);
                        reset_minimum_alpha = true;
                    }

                    LLVertexBuffer* vb = params.mVertexBuffer.get();
                    if (vb != last_vb)
                    {
                        vb->setBuffer();
                        last_vb = vb;
                    }
                    vb->drawRange(LLRender::TRIANGLES, params.mStart, params.mEnd, params.mCount, params.mOffset);
                    stop_glerror();

                    if (reset_minimum_alpha)
                    {
                        current_shader->setMinimumAlpha(MINIMUM_ALPHA);
                    }
                }

                // If this alpha mesh has glow, then draw it a second time to add the destination-alpha (=glow).  Interleaving these state-changing calls is expensive, but glow must be drawn Z-sorted with alpha.
                if (getType() != LLDrawPool::POOL_ALPHA_PRE_WATER &&
                    params.mVertexBuffer->hasDataType(LLVertexBuffer::TYPE_EMISSIVE))
                {
                    if (params.mAvatar != nullptr)
                    {
                        if (params.mGLTFMaterial.isNull())
                        {
                            rigged_emissives.push_back(&params);
                        }
                        else
                        {
                            pbr_rigged_emissives.push_back(&params);
                        }
                    }
                    else
                    {
                        if (params.mGLTFMaterial.isNull())
                        {
                            emissives.push_back(&params);
                        }
                        else
                        {
                            pbr_emissives.push_back(&params);
                        }
                    }
                }

                if (tex_setup)
                {
                    gGL.getTexUnit(0)->activate();
                    gGL.matrixMode(LLRender::MM_TEXTURE);
                    gGL.loadIdentity();
                    gGL.matrixMode(LLRender::MM_MODELVIEW);
                }
            }
            if (cull_disabled_mat)
            {
                glEnable(GL_CULL_FACE);
                cull_disabled_mat = false;
            }

            // render emissive faces into alpha channel for bloom effects
            if (!depth_only && (!emissives.empty() || !pbr_emissives.empty() || !rigged_emissives.empty() || !pbr_rigged_emissives.empty()))
            {
                if (!sAlphaMdiCmds.empty())
                {
                    flushAlphaMdi();
                }
                gPipeline.enableLightsDynamic();

                // install glow-accumulating blend mode
                // don't touch color, add to alpha (glow)
                gGL.blendFunc(LLRender::BF_ZERO, LLRender::BF_ONE, LLRender::BF_ONE, LLRender::BF_ONE);

                bool rebind = false;
                LLGLSLShader* lastShader = current_shader;
                if (!emissives.empty())
                {
                    light_enabled = true;
                    renderEmissives(emissives);
                    rebind = true;
                }

                if (!pbr_emissives.empty())
                {
                    light_enabled = true;
                    renderPbrEmissives(pbr_emissives);
                    rebind = true;
                }

                if (!rigged_emissives.empty())
                {
                    light_enabled = true;
                    renderRiggedEmissives(rigged_emissives);
                    rebind = true;
                }

                if (!pbr_rigged_emissives.empty())
                {
                    light_enabled = true;
                    renderRiggedPbrEmissives(pbr_rigged_emissives);
                    rebind = true;
                }

                // restore our alpha blend mode
                gGL.blendFunc(mColorSFactor, mColorDFactor, mAlphaSFactor, mAlphaDFactor);

                if (lastShader && rebind)
                {
                    lastShader->bind();
                }
                last_blend_src = 0xFFFFFFFF;
                last_blend_dst = 0xFFFFFFFF;
                last_uniform_shader = nullptr;
                flat_maps_bound = false;
                last_vb = nullptr;
            }
        }
    }

    if (!sAlphaMdiCmds.empty())
    {
        flushAlphaMdi();
    }

    gGL.setSceneBlendType(LLRender::BT_ALPHA);

    LLVertexBuffer::unbind();

    if (!light_enabled)
    {
        gPipeline.enableLightsDynamic();
    }
}
