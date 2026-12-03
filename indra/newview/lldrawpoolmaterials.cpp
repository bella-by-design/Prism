/**
 * @file lldrawpool.cpp
 * @brief LLDrawPoolMaterials class implementation
 * @author Jonathan "Geenz" Goodman
 *
 * $LicenseInfo:firstyear=2002&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2013, Linden Research, Inc.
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

#include "lldrawpoolmaterials.h"
#include "llviewershadermgr.h"
#include "pipeline.h"
#include "llglcommonfunc.h"
#include "llvoavatar.h"

LLDrawPoolMaterials::LLDrawPoolMaterials()
:  LLRenderPass(LLDrawPool::POOL_MATERIALS)
{

}

void LLDrawPoolMaterials::prerender()
{
    mShaderLevel = LLViewerShaderMgr::instance()->getShaderLevel(LLViewerShaderMgr::SHADER_OBJECT);
}

S32 LLDrawPoolMaterials::getNumDeferredPasses()
{
    // 12 render passes times 2 (one for each rigged and non rigged)
    return 12*2;
}

void LLDrawPoolMaterials::beginDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_MATERIAL;

    bool rigged = false;
    if (pass >= 12)
    {
        rigged = true;
        pass -= 12;
    }
    U32 shader_idx[] =
    {
        0, //LLRenderPass::PASS_MATERIAL,
        //1, //LLRenderPass::PASS_MATERIAL_ALPHA,
        2, //LLRenderPass::PASS_MATERIAL_ALPHA_MASK,
        3, //LLRenderPass::PASS_MATERIAL_ALPHA_GLOW,
        4, //LLRenderPass::PASS_SPECMAP,
        //5, //LLRenderPass::PASS_SPECMAP_BLEND,
        6, //LLRenderPass::PASS_SPECMAP_MASK,
        7, //LLRenderPass::PASS_SPECMAP_GLOW,
        8, //LLRenderPass::PASS_NORMMAP,
        //9, //LLRenderPass::PASS_NORMMAP_BLEND,
        10, //LLRenderPass::PASS_NORMMAP_MASK,
        11, //LLRenderPass::PASS_NORMMAP_GLOW,
        12, //LLRenderPass::PASS_NORMSPEC,
        //13, //LLRenderPass::PASS_NORMSPEC_BLEND,
        14, //LLRenderPass::PASS_NORMSPEC_MASK,
        15, //LLRenderPass::PASS_NORMSPEC_GLOW,
    };

    U32 idx = shader_idx[pass];

    mShader = &(gDeferredMaterialProgram[idx]);

    if (rigged)
    {
        llassert(mShader->mRiggedVariant != nullptr);
        mShader = mShader->mRiggedVariant;
    }

    gPipeline.bindDeferredShader(*mShader);
}

void LLDrawPoolMaterials::endDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_MATERIAL;

    mShader->unbind();

    LLRenderPass::endRenderPass(pass);
}

void LLDrawPoolMaterials::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_MATERIAL;
    static const U32 type_list[] =
    {
        LLRenderPass::PASS_MATERIAL,
        //LLRenderPass::PASS_MATERIAL_ALPHA,
        LLRenderPass::PASS_MATERIAL_ALPHA_MASK,
        LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE,
        LLRenderPass::PASS_SPECMAP,
        //LLRenderPass::PASS_SPECMAP_BLEND,
        LLRenderPass::PASS_SPECMAP_MASK,
        LLRenderPass::PASS_SPECMAP_EMISSIVE,
        LLRenderPass::PASS_NORMMAP,
        //LLRenderPass::PASS_NORMMAP_BLEND,
        LLRenderPass::PASS_NORMMAP_MASK,
        LLRenderPass::PASS_NORMMAP_EMISSIVE,
        LLRenderPass::PASS_NORMSPEC,
        //LLRenderPass::PASS_NORMSPEC_BLEND,
        LLRenderPass::PASS_NORMSPEC_MASK,
        LLRenderPass::PASS_NORMSPEC_EMISSIVE,
    };

    bool rigged = false;
    if (pass >= 12)
    {
        rigged = true;
        pass -= 12;
    }

    llassert(pass < sizeof(type_list)/sizeof(U32));

    U32 type = type_list[pass];
    if (rigged)
    {
        type += 1;
    }

    LLCullResult::drawinfo_iterator begin = gPipeline.beginRenderMap(type);
    LLCullResult::drawinfo_iterator end = gPipeline.endRenderMap(type);

    F32 lastIntensity = 0.f;
    F32 lastFullbright = 0.f;
    F32 lastMinimumAlpha = 0.f;
    LLVector4 lastSpecular = LLVector4(0, 0, 0, 0);

    GLint intensity = mShader->getUniformLocation(LLShaderMgr::ENVIRONMENT_INTENSITY);
    GLint brightness = mShader->getUniformLocation(LLShaderMgr::EMISSIVE_BRIGHTNESS);
    GLint minAlpha = mShader->getUniformLocation(LLShaderMgr::MINIMUM_ALPHA);
    GLint specular = mShader->getUniformLocation(LLShaderMgr::SPECULAR_COLOR);

    GLint diffuseChannel = mShader->enableTexture(LLShaderMgr::DIFFUSE_MAP);
    GLint specChannel = mShader->enableTexture(LLShaderMgr::SPECULAR_MAP);
    GLint normChannel = mShader->enableTexture(LLShaderMgr::BUMP_MAP);

    LLTexture* lastNormalMap = nullptr;
    LLTexture* lastSpecMap = nullptr;
    LLTexture* lastDiffuse = nullptr;

    gGL.getTexUnit(diffuseChannel)->unbindFast(LLTexUnit::TT_TEXTURE);

    if (intensity > -1)
    {
        glUniform1f(intensity, lastIntensity);
    }

    if (brightness > -1)
    {
        glUniform1f(brightness, lastFullbright);
    }

    if (minAlpha > -1)
    {
        glUniform1f(minAlpha, lastMinimumAlpha);
    }

    if (specular > -1)
    {
        glUniform4fv(specular, 1, lastSpecular.mV);
    }

    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    bool skipLastSkin = false;
    LLVertexBuffer* lastVB = nullptr;

    for (LLCullResult::drawinfo_iterator i = begin; i != end; )
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_MATERIAL("materials draw loop");
        LLDrawInfo& params = **i;

        LLCullResult::increment_iterator(i, end);

        if (specular > -1 && params.mSpecColor != lastSpecular)
        {
            lastSpecular = params.mSpecColor;
            glUniform4fv(specular, 1, lastSpecular.mV);
        }

        if (intensity != -1 && lastIntensity != params.mEnvIntensity)
        {
            lastIntensity = params.mEnvIntensity;
            glUniform1f(intensity, lastIntensity);
        }

        if (minAlpha > -1 && lastMinimumAlpha != params.mAlphaMaskCutoff)
        {
            lastMinimumAlpha = params.mAlphaMaskCutoff;
            glUniform1f(minAlpha, lastMinimumAlpha);
        }

        F32 fullbright = params.mFullbright ? 1.f : 0.f;
        if (brightness > -1 && lastFullbright != fullbright)
        {
            lastFullbright = fullbright;
            glUniform1f(brightness, lastFullbright);
        }

        if (normChannel > -1 && params.mNormalMap != lastNormalMap)
        {
            lastNormalMap = params.mNormalMap;
            llassert(lastNormalMap);
            gGL.getTexUnit(normChannel)->bindFast(lastNormalMap);
        }

        if (specChannel > -1 && params.mSpecularMap != lastSpecMap)
        {
            lastSpecMap = params.mSpecularMap;
            llassert(lastSpecMap);
            gGL.getTexUnit(specChannel)->bindFast(lastSpecMap);
        }

        if (params.mTexture != lastDiffuse)
        {
            lastDiffuse = params.mTexture;
            if (lastDiffuse)
            {
                gGL.getTexUnit(diffuseChannel)->bindFast(lastDiffuse);
            }
            else
            {
                gGL.getTexUnit(diffuseChannel)->unbindFast(LLTexUnit::TT_TEXTURE);
            }
        }

        // upload matrix palette to shader
        if (rigged)
        {
            if (!uploadMatrixPalette(params.mAvatar, params.mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
            {
                continue;
            }
        }

        applyModelMatrix(params);

        bool tex_setup = false;

        //not batching textures or batch has only 1 texture -- might need a texture matrix
        if (params.mTextureMatrix)
        {
            gGL.getTexUnit(0)->activate();
            gGL.matrixMode(LLRender::MM_TEXTURE);

            gGL.loadMatrix((GLfloat*)params.mTextureMatrix->mMatrix);
            gPipeline.mTextureMatrixOps++;

            tex_setup = true;
        }

        /*if (params.mGroup)  // TOO LATE
        {
            params.mGroup->rebuildMesh();
        }*/

        LLVertexBuffer* vb = params.mVertexBuffer.get();
        if (vb != lastVB)
        {
            lastVB = vb;
            lastVB->setBuffer();
        }

        if (!tex_setup)
        {
            gGL.syncMatrices();
            const size_t idx_stride = (vb->getNumIndices() > 0 && (vb->getIndicesSize() / vb->getNumIndices()) == 4) ? 4 : 2;
            const GLenum idx_type = (idx_stride == 4) ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
            static constexpr GLsizei MAX_MULTI_DRAW = 64;
            GLsizei counts[MAX_MULTI_DRAW];
            const GLvoid* offsets[MAX_MULTI_DRAW];
            GLsizei batch_n = 1;
            counts[0] = static_cast<GLsizei>(params.mCount);
            offsets[0] = reinterpret_cast<const GLvoid*>(params.mOffset * idx_stride);
            U32 min_start = params.mStart;
            U32 max_end = params.mEnd;
            U32 last_end_idx = params.mOffset + params.mCount;

            while (i != end && batch_n < MAX_MULTI_DRAW)
            {
                LLDrawInfo* next = *i;
                if (next->mVertexBuffer.get() != vb
                    || (rigged && (next->mAvatar != params.mAvatar || next->mSkinInfo != params.mSkinInfo))
                    || next->mModelMatrix != params.mModelMatrix
                    || next->mTextureMatrix != nullptr
                    || next->mTexture != lastDiffuse
                    || (normChannel > -1 && next->mNormalMap != lastNormalMap)
                    || (specChannel > -1 && next->mSpecularMap != lastSpecMap)
                    || (specular > -1 && next->mSpecColor != lastSpecular)
                    || (intensity != -1 && next->mEnvIntensity != lastIntensity)
                    || (minAlpha > -1 && next->mAlphaMaskCutoff != lastMinimumAlpha)
                    || (brightness > -1 && (next->mFullbright ? 1.f : 0.f) != lastFullbright))
                {
                    break;
                }
                LLCullResult::increment_iterator(i, end);
                if (next->mOffset == last_end_idx)
                {
                    counts[batch_n - 1] += static_cast<GLsizei>(next->mCount);
                    last_end_idx += next->mCount;
                    if (next->mStart < min_start) min_start = next->mStart;
                    if (next->mEnd > max_end) max_end = next->mEnd;
                }
                else
                {
                    counts[batch_n] = static_cast<GLsizei>(next->mCount);
                    offsets[batch_n] = reinterpret_cast<const GLvoid*>(next->mOffset * idx_stride);
                    last_end_idx = next->mOffset + next->mCount;
                    ++batch_n;
                }
            }

            if (batch_n == 1)
            {
                glDrawRangeElements(GL_TRIANGLES, min_start, max_end, counts[0], idx_type, offsets[0]);
            }
            else if (glMultiDrawElementsIndirect)
            {
                struct DrawElementsIndirectCmd {
                    GLuint count;
                    GLuint instanceCount;
                    GLuint firstIndex;
                    GLint  baseVertex;
                    GLuint baseInstance;
                };
                static GLuint sMatIndirectBO = 0;
                static DrawElementsIndirectCmd* sMatMappedRing = nullptr;
                static bool sMatPersistent = false;
                static constexpr size_t RING_CAPACITY = 131072;
                static constexpr GLsizeiptr RING_BYTES = static_cast<GLsizeiptr>(RING_CAPACITY * sizeof(DrawElementsIndirectCmd));
                static size_t sMatCursor = 0;

                if (sMatIndirectBO == 0)
                {
                    glGenBuffers(1, &sMatIndirectBO);
                    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, sMatIndirectBO);
                    if (glBufferStorage && glMapBufferRange)
                    {
                        const GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
                        glBufferStorage(GL_DRAW_INDIRECT_BUFFER, RING_BYTES, nullptr, flags);
                        sMatMappedRing = static_cast<DrawElementsIndirectCmd*>(
                            glMapBufferRange(GL_DRAW_INDIRECT_BUFFER, 0, RING_BYTES, flags));
                        sMatPersistent = (sMatMappedRing != nullptr);
                    }
                    if (!sMatPersistent)
                    {
                        glBufferData(GL_DRAW_INDIRECT_BUFFER, RING_BYTES, nullptr, GL_STREAM_DRAW);
                    }
                }
                else
                {
                    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, sMatIndirectBO);
                    if (sMatCursor + static_cast<size_t>(batch_n) > RING_CAPACITY)
                    {
                        if (!sMatPersistent)
                        {
                            glBufferData(GL_DRAW_INDIRECT_BUFFER, RING_BYTES, nullptr, GL_STREAM_DRAW);
                        }
                        sMatCursor = 0;
                    }
                }

                const size_t shift = (idx_stride == 4) ? 2 : 1;
                const GLintptr byte_off = static_cast<GLintptr>(sMatCursor * sizeof(DrawElementsIndirectCmd));
                if (sMatPersistent)
                {
                    DrawElementsIndirectCmd* dst = sMatMappedRing + sMatCursor;
                    for (GLsizei k = 0; k < batch_n; ++k)
                    {
                        dst[k].count = static_cast<GLuint>(counts[k]);
                        dst[k].instanceCount = 1;
                        dst[k].firstIndex = static_cast<GLuint>(reinterpret_cast<uintptr_t>(offsets[k]) >> shift);
                        dst[k].baseVertex = 0;
                        dst[k].baseInstance = 0;
                    }
                }
                else
                {
                    DrawElementsIndirectCmd cmds[MAX_MULTI_DRAW];
                    for (GLsizei k = 0; k < batch_n; ++k)
                    {
                        cmds[k].count = static_cast<GLuint>(counts[k]);
                        cmds[k].instanceCount = 1;
                        cmds[k].firstIndex = static_cast<GLuint>(reinterpret_cast<uintptr_t>(offsets[k]) >> shift);
                        cmds[k].baseVertex = 0;
                        cmds[k].baseInstance = 0;
                    }
                    glBufferSubData(GL_DRAW_INDIRECT_BUFFER, byte_off, batch_n * sizeof(DrawElementsIndirectCmd), cmds);
                }
                glMultiDrawElementsIndirect(GL_TRIANGLES, idx_type, reinterpret_cast<const void*>(byte_off), batch_n, 0);
                sMatCursor += static_cast<size_t>(batch_n);
            }
            else
            {
                glMultiDrawElements(GL_TRIANGLES, counts, idx_type, offsets, batch_n);
            }
        }
        else
        {
            vb->drawRange(LLRender::TRIANGLES, params.mStart, params.mEnd, params.mCount, params.mOffset);
        }

        if (tex_setup)
        {
            gGL.getTexUnit(0)->activate();
            gGL.loadIdentity();
            gGL.matrixMode(LLRender::MM_MODELVIEW);
        }
    }
}
