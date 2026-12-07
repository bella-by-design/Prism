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
#include "llviewercontrol.h"
extern bool gCubeSnapshot;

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

namespace
{
    static constexpr U32 kMatPassTypeList[12] =
    {
        LLRenderPass::PASS_MATERIAL,
        LLRenderPass::PASS_MATERIAL_ALPHA_MASK,
        LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE,
        LLRenderPass::PASS_SPECMAP,
        LLRenderPass::PASS_SPECMAP_MASK,
        LLRenderPass::PASS_SPECMAP_EMISSIVE,
        LLRenderPass::PASS_NORMMAP,
        LLRenderPass::PASS_NORMMAP_MASK,
        LLRenderPass::PASS_NORMMAP_EMISSIVE,
        LLRenderPass::PASS_NORMSPEC,
        LLRenderPass::PASS_NORMSPEC_MASK,
        LLRenderPass::PASS_NORMSPEC_EMISSIVE,
    };

    inline bool isMatPassAlphaMask(S32 local_pass)
    {
        return (local_pass == 1 || local_pass == 4 || local_pass == 7 || local_pass == 10);
    }

    struct MatGpuDiag
    {
        enum : U32 { RING = 4, PASSES = 24 };
        GLuint qStart[RING][PASSES]{};
        GLuint qEnd[RING][PASSES]{};
        U32    usedMask[RING]{};
        bool   inited = false;
        U32    slot = 0;
        U32    frames = 0;
        U32    logFrames = 0;
        F64    bucketMs[4]{}; // 0: StaticOpaq, 1: StaticMask, 2: RigOpaq, 3: RigMask
        U64    bindlessCmds = 0;
        U64    fallbackDraws = 0;
        U64    fbNotMega = 0;
        U64    fbModelMat = 0;
        U64    fbTexMat = 0;
        U64    fbNoHandle = 0;
        U64    fbNoRig = 0;

        void init()
        {
            if (inited || !glQueryCounter) return;
            for (U32 r = 0; r < RING; ++r)
            {
                glGenQueries(PASSES, qStart[r]);
                glGenQueries(PASSES, qEnd[r]);
            }
            inited = true;
        }

        void beginFrame()
        {
            init();
            if (!inited) return;
            if (frames >= RING)
            {
                const U32 harvest = slot;
                const U32 mask = usedMask[harvest];
                if (mask != 0u)
                {
                    bool ready = true;
                    for (U32 p = 0; p < PASSES; ++p)
                    {
                        if (!(mask & (1u << p))) continue;
                        GLuint avail = 0;
                        glGetQueryObjectuiv(qEnd[harvest][p], GL_QUERY_RESULT_AVAILABLE, &avail);
                        if (!avail) { ready = false; break; }
                    }
                    if (ready)
                    {
                        for (U32 p = 0; p < PASSES; ++p)
                        {
                            if (!(mask & (1u << p))) continue;
                            GLuint64 t0 = 0, t1 = 0;
                            glGetQueryObjectui64v(qStart[harvest][p], GL_QUERY_RESULT, &t0);
                            glGetQueryObjectui64v(qEnd[harvest][p], GL_QUERY_RESULT, &t1);
                            const U32 b = (p >= 12 ? 2u : 0u) + (isMatPassAlphaMask(static_cast<S32>(p % 12)) ? 1u : 0u);
                            if (t1 >= t0) bucketMs[b] += static_cast<F64>(t1 - t0) * 1e-6;
                        }
                        ++logFrames;
                        if (logFrames >= 120u)
                        {
                            const F64 inv = 1.0 / static_cast<F64>(logFrames);
                            U32 ruv = 0, rcv = 0, rui = 0, rci = 0;
                            U64 rfv = 0, rfi = 0;
                            LLVertexBuffer::getMegaArenaStats(LLVertexBuffer::MEGA_RIGGED, ruv, rcv, rui, rci, rfv, rfi);
                            LL_INFOS("PerfBreakdown")
                                << llformat("GPU Mat split(ms avg/%u): StaticOpaq=%.2f StaticMask=%.2f RigOpaq=%.2f RigMask=%.2f | BindlessCmds=%.0f Fallback=%.0f(notMega=%.0f model=%.0f texMat=%.0f noH=%.0f noRig=%.0f) | RigArena V=%.2fM/%.2fM I=%.2fM/%.2fM failV=%llu failI=%llu",
                                    logFrames,
                                    bucketMs[0] * inv, bucketMs[1] * inv, bucketMs[2] * inv, bucketMs[3] * inv,
                                    static_cast<F64>(bindlessCmds) * inv, static_cast<F64>(fallbackDraws) * inv,
                                    static_cast<F64>(fbNotMega) * inv, static_cast<F64>(fbModelMat) * inv,
                                    static_cast<F64>(fbTexMat) * inv, static_cast<F64>(fbNoHandle) * inv,
                                    static_cast<F64>(fbNoRig) * inv,
                                    static_cast<F64>(ruv) * 1e-6, static_cast<F64>(rcv) * 1e-6,
                                    static_cast<F64>(rui) * 1e-6, static_cast<F64>(rci) * 1e-6,
                                    static_cast<unsigned long long>(rfv), static_cast<unsigned long long>(rfi))
                                << LL_ENDL;
                            bucketMs[0] = bucketMs[1] = bucketMs[2] = bucketMs[3] = 0.0;
                            bindlessCmds = 0;
                            fallbackDraws = 0;
                            fbNotMega = fbModelMat = fbTexMat = fbNoHandle = fbNoRig = 0;
                            logFrames = 0;
                        }
                    }
                }
            }
            usedMask[slot] = 0u;
        }

        void stampStart(S32 pass)
        {
            if (!inited || pass < 0 || pass >= static_cast<S32>(PASSES)) return;
            usedMask[slot] |= (1u << static_cast<U32>(pass));
            glQueryCounter(qStart[slot][pass], GL_TIMESTAMP);
        }

        void stampEnd(S32 pass)
        {
            if (!inited || pass < 0 || pass >= static_cast<S32>(PASSES)) return;
            glQueryCounter(qEnd[slot][pass], GL_TIMESTAMP);
        }

        void endFrame()
        {
            if (!inited) return;
            slot = (slot + 1u) % RING;
            ++frames;
        }
    };
    static MatGpuDiag sMatGpuDiag;
}

void LLDrawPoolMaterials::beginDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_MATERIAL;

    if (pass == 0 && !gCubeSnapshot)
    {
        sMatGpuDiag.beginFrame();
    }

    bool rigged = false;
    S32 local_pass = pass;
    if (local_pass >= 12)
    {
        rigged = true;
        local_pass -= 12;
    }

    const U32 type = kMatPassTypeList[local_pass] + (rigged ? 1u : 0u);
    if (gPipeline.beginRenderMap(type) == gPipeline.endRenderMap(type))
    {
        mShader = nullptr;
        return;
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

    U32 idx = shader_idx[local_pass];

    mShader = &(gDeferredMaterialProgram[idx]);

    if (rigged)
    {
        llassert(mShader->mRiggedVariant != nullptr);
        mShader = mShader->mRiggedVariant;
    }

    gPipeline.bindDeferredShader(*mShader);
    if (!gCubeSnapshot)
    {
        sMatGpuDiag.stampStart(pass);
    }
}

void LLDrawPoolMaterials::endDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_MATERIAL;

    if (!mShader)
    {
        if (pass == 23 && !gCubeSnapshot)
        {
            sMatGpuDiag.endFrame();
        }
        return;
    }

    if (!gCubeSnapshot)
    {
        sMatGpuDiag.stampEnd(pass);
        if (pass == 23)
        {
            sMatGpuDiag.endFrame();
        }
    }

    mShader->unbind();

    LLRenderPass::endRenderPass(pass);
}

void LLDrawPoolMaterials::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_MATERIAL;
    if (!mShader)
    {
        return;
    }

    bool rigged = false;
    S32 local_pass = pass;
    if (local_pass >= 12)
    {
        rigged = true;
        local_pass -= 12;
    }

    llassert(local_pass < 12);

    U32 type = kMatPassTypeList[local_pass];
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

    const bool arena_active = rigged ? LLVertexBuffer::isMegaArenaActive() : LLVertexBuffer::isStaticMegaArenaActive();
    if (gGLManager.mHasRiggedSSBO && glMultiDrawElementsIndirect && arena_active)
    {
        const bool use_bindless = LLGLSLShader::sCurBoundShaderPtr && LLGLSLShader::sCurBoundShaderPtr->mHasRiggedBindless;
        if (use_bindless)
        {
            auto resolveTexHandle = [](LLTexture* tex) -> U64 {
                if (!tex)
                {
                    tex = LLViewerFetchedTexture::sWhiteImagep.get();
                    if (!tex) return 0;
                }
                LLImageGL* gl_tex = tex->getGLTexture();
                if (!gl_tex || gl_tex->getTexName() == 0 || gl_tex->getTarget() != LLTexUnit::TT_TEXTURE)
                {
                    return 0;
                }
                tex->setActive();
                return gl_tex->getBindlessHandle();
            };

            struct BindlessMatBucket
            {
                const LLMatrix4* modelMat = nullptr;
                std::vector<LLVertexBuffer::DrawElementsIndirectCommand> cmds;
                std::vector<LLVertexBuffer::RiggedDrawData> data;
            };
            static std::vector<BindlessMatBucket> sBindlessMatBuckets;
            static std::vector<LLDrawInfo*> sFallbackMatDraws;
            size_t activeBuckets = 0;
            sFallbackMatDraws.clear();

            auto getMatBucket = [&](const LLMatrix4* m) -> BindlessMatBucket& {
                for (size_t b = 0; b < activeBuckets; ++b)
                {
                    if (sBindlessMatBuckets[b].modelMat == m)
                    {
                        return sBindlessMatBuckets[b];
                    }
                }
                if (activeBuckets == sBindlessMatBuckets.size())
                {
                    sBindlessMatBuckets.emplace_back();
                }
                BindlessMatBucket& nb = sBindlessMatBuckets[activeBuckets++];
                nb.modelMat = m;
                nb.cmds.clear();
                nb.data.clear();
                return nb;
            };

            const LLVOAvatar* megaLastAvatar = nullptr;
            U64 megaLastMeshId = 0;
            bool megaLastValid = false;
            U32 megaLastBaseInst = 0u;
            const LLVertexBuffer::eMegaArenaKind want_kind = rigged ? LLVertexBuffer::MEGA_RIGGED : LLVertexBuffer::MEGA_STATIC;

            for (LLCullResult::drawinfo_iterator i = begin; i != end; )
            {
                LLDrawInfo* info = *i;
                LLCullResult::increment_iterator(i, end);
                if (!info || !info->mCount)
                {
                    continue;
                }
                LLVertexBuffer* vb = info->mVertexBuffer.get();
                if (vb && vb->getMegaArenaKind() == want_kind && (!rigged || info->mModelMatrix == nullptr) && info->mTextureMatrix == nullptr
                    && (!rigged || (info->mAvatar && info->mSkinInfo)))
                {
                    const U64 dh = resolveTexHandle(info->mTexture.get());
                    const U64 nh = (normChannel > -1) ? resolveTexHandle(info->mNormalMap) : 0;
                    const U64 sh = (specChannel > -1) ? resolveTexHandle(info->mSpecularMap) : 0;
                    if (dh != 0 && (normChannel == -1 || nh != 0) && (specChannel == -1 || sh != 0))
                    {
                        bool pose_ok = true;
                        U32 base_inst = 0u;
                        if (rigged)
                        {
                            if (LLVertexBuffer::isRiggedPreSkinActive())
                            {
                                pose_ok = vb->isPreSkinnedThisFrame(gFrameCount);
                                base_inst = 0xFFFFFFFFu;
                            }
                            else
                            {
                                if (info->mAvatar != megaLastAvatar || info->mSkinInfo->mHash != megaLastMeshId)
                                {
                                    const LLVOAvatar::MatrixPaletteCache& mpc = info->mAvatar->updateSkinInfoMatrixPalette(info->mSkinInfo);
                                    megaLastAvatar = info->mAvatar;
                                    megaLastMeshId = info->mSkinInfo->mHash;
                                    megaLastValid = (mpc.mJointCount > 0 && mpc.mUboOffset != 0xFFFFFFFFu);
                                    megaLastBaseInst = megaLastValid ? LLVOAvatar::getBoneBaseInstance(mpc) : 0u;
                                }
                                pose_ok = megaLastValid;
                                base_inst = megaLastBaseInst;
                            }
                        }
                        if (pose_ok)
                        {
                            if (vb->isMapped())
                            {
                                vb->unmapBuffer();
                            }
                            LLVertexBuffer::RiggedDrawData dd{};
                            dd.diffuseLo = static_cast<U32>(dh & 0xFFFFFFFFull);
                            dd.diffuseHi = static_cast<U32>(dh >> 32);
                            dd.normLo = static_cast<U32>(nh & 0xFFFFFFFFull);
                            dd.normHi = static_cast<U32>(nh >> 32);
                            dd.specLo = static_cast<U32>(sh & 0xFFFFFFFFull);
                            dd.specHi = static_cast<U32>(sh >> 32);
                            const LLVector4& sc = info->mSpecColor;
                            dd.specColor[0] = sc.mV[0];
                            dd.specColor[1] = sc.mV[1];
                            dd.specColor[2] = sc.mV[2];
                            dd.specColor[3] = sc.mV[3];
                            dd.params[0] = (minAlpha > -1) ? info->mAlphaMaskCutoff : 0.f;
                            dd.params[1] = (intensity != -1) ? info->mEnvIntensity : 0.f;
                            dd.params[2] = (brightness > -1) ? (info->mFullbright ? 1.f : 0.f) : 0.f;
                            dd.params[3] = 0.f;

                            const U32 first_idx = vb->getMegaFirstIndex() + info->mOffset;
                            const S32 base_vert = vb->getMegaBaseVertex();
                            BindlessMatBucket& bucket = getMatBucket(rigged ? nullptr : info->mModelMatrix);
                            bool merged = false;
                            if (!bucket.cmds.empty())
                            {
                                auto& prev_c = bucket.cmds.back();
                                const auto& prev_d = bucket.data.back();
                                if (prev_c.baseVertex == base_vert
                                    && prev_c.baseInstance == base_inst
                                    && prev_c.firstIndex + prev_c.count == first_idx
                                    && memcmp(&prev_d, &dd, sizeof(dd)) == 0)
                                {
                                    prev_c.count += info->mCount;
                                    merged = true;
                                }
                            }
                            if (!merged)
                            {
                                bucket.cmds.push_back({ info->mCount, 1u, first_idx, base_vert, base_inst });
                                bucket.data.push_back(dd);
                            }
                        }
                        continue;
                    }
                    else if (!gCubeSnapshot)
                    {
                        ++sMatGpuDiag.fbNoHandle;
                    }
                }
                else if (!gCubeSnapshot)
                {
                    if (!vb || vb->getMegaArenaKind() != want_kind) ++sMatGpuDiag.fbNotMega;
                    else if (rigged && info->mModelMatrix != nullptr) ++sMatGpuDiag.fbModelMat;
                    else if (info->mTextureMatrix != nullptr) ++sMatGpuDiag.fbTexMat;
                    else ++sMatGpuDiag.fbNoRig;
                }
                sFallbackMatDraws.push_back(info);
            }

            if (activeBuckets > 0)
            {
                if (rigged)
                {
                    LLVOAvatar::bindBoneSSBO();
                }
                LLVertexBuffer::bindMegaArenaForDraw(LLGLSLShader::sCurBoundShaderPtr->mAttributeMask, want_kind);
                for (size_t b = 0; b < activeBuckets; ++b)
                {
                    const auto& bucket = sBindlessMatBuckets[b];
                    if (bucket.cmds.empty()) continue;
                    if (!gCubeSnapshot)
                    {
                        sMatGpuDiag.bindlessCmds += bucket.cmds.size();
                    }
                    applyModelMatrix(bucket.modelMat);
                    gGL.syncMatrices();
                    LLVertexBuffer::submitBindlessMultiDrawIndirect(LLRender::TRIANGLES, GL_UNSIGNED_SHORT,
                        bucket.cmds.data(), bucket.data.data(), static_cast<U32>(bucket.cmds.size()));
                }
                LLVertexBuffer::resetBindlessDrawData();
            }

            if (sFallbackMatDraws.empty())
            {
                return;
            }
            if (!gCubeSnapshot)
            {
                sMatGpuDiag.fallbackDraws += sFallbackMatDraws.size();
            }
            begin = sFallbackMatDraws.data();
            end = sFallbackMatDraws.data() + sFallbackMatDraws.size();
        }
        else if (rigged)
        {
        struct MegaMatDraw
        {
            LLTexture* normMap;
            LLTexture* specMap;
            LLTexture* diffuse;
            F32 minAlphaVal;
            F32 fullbrightVal;
            F32 envIntensityVal;
            LLVector4 specColorVal;
            S32 baseVertex;
            U32 firstIndex;
            U32 count;
            U32 baseInstance;
        };
        static std::vector<MegaMatDraw> sMegaMatDraws;
        static std::vector<LLDrawInfo*> sFallbackMatDraws;
        static std::vector<LLVertexBuffer::DrawElementsIndirectCommand> sMegaCmds;
        sMegaMatDraws.clear();
        sFallbackMatDraws.clear();

        const LLVOAvatar* megaLastAvatar = nullptr;
        U64 megaLastMeshId = 0;
        bool megaLastValid = false;
        U32 megaLastBaseInst = 0u;

        for (LLCullResult::drawinfo_iterator i = begin; i != end; )
        {
            LLDrawInfo* info = *i;
            LLCullResult::increment_iterator(i, end);
            if (!info || !info->mCount)
            {
                continue;
            }
            LLVertexBuffer* vb = info->mVertexBuffer.get();
            if (vb && vb->isMegaArena() && info->mModelMatrix == nullptr && info->mTextureMatrix == nullptr && info->mAvatar && info->mSkinInfo)
            {
                if (info->mAvatar != megaLastAvatar || info->mSkinInfo->mHash != megaLastMeshId)
                {
                    const LLVOAvatar::MatrixPaletteCache& mpc = info->mAvatar->updateSkinInfoMatrixPalette(info->mSkinInfo);
                    megaLastAvatar = info->mAvatar;
                    megaLastMeshId = info->mSkinInfo->mHash;
                    megaLastValid = (mpc.mJointCount > 0 && mpc.mUboOffset != 0xFFFFFFFFu);
                    megaLastBaseInst = megaLastValid ? LLVOAvatar::getBoneBaseInstance(mpc) : 0u;
                }
                if (megaLastValid)
                {
                    if (vb->isMapped())
                    {
                        vb->unmapBuffer();
                    }
                    sMegaMatDraws.push_back({
                        (normChannel > -1) ? info->mNormalMap : nullptr,
                        (specChannel > -1) ? info->mSpecularMap : nullptr,
                        info->mTexture.get(),
                        (minAlpha > -1) ? info->mAlphaMaskCutoff : 0.f,
                        (brightness > -1) ? (info->mFullbright ? 1.f : 0.f) : 0.f,
                        (intensity != -1) ? info->mEnvIntensity : 0.f,
                        (specular > -1) ? info->mSpecColor : LLVector4(0.f, 0.f, 0.f, 0.f),
                        vb->getMegaBaseVertex(),
                        vb->getMegaFirstIndex() + info->mOffset,
                        info->mCount,
                        megaLastBaseInst
                    });
                }
                continue;
            }
            sFallbackMatDraws.push_back(info);
        }

        if (!sMegaMatDraws.empty())
        {
            if (sMegaMatDraws.size() > 1)
            {
                std::sort(sMegaMatDraws.begin(), sMegaMatDraws.end(), [](const MegaMatDraw& a, const MegaMatDraw& b) {
                    if (a.normMap != b.normMap) return a.normMap < b.normMap;
                    if (a.specMap != b.specMap) return a.specMap < b.specMap;
                    if (a.diffuse != b.diffuse) return a.diffuse < b.diffuse;
                    if (a.minAlphaVal != b.minAlphaVal) return a.minAlphaVal < b.minAlphaVal;
                    if (a.fullbrightVal != b.fullbrightVal) return a.fullbrightVal < b.fullbrightVal;
                    if (a.envIntensityVal != b.envIntensityVal) return a.envIntensityVal < b.envIntensityVal;
                    for (int c = 0; c < 4; ++c)
                    {
                        if (a.specColorVal.mV[c] != b.specColorVal.mV[c]) return a.specColorVal.mV[c] < b.specColorVal.mV[c];
                    }
                    if (a.baseVertex != b.baseVertex) return a.baseVertex < b.baseVertex;
                    return a.firstIndex < b.firstIndex;
                });
            }

            LLVOAvatar::bindBoneSSBO();
            LLVertexBuffer::bindMegaArenaForDraw(LLGLSLShader::sCurBoundShaderPtr->mAttributeMask);
            applyModelMatrix(static_cast<const LLMatrix4*>(nullptr));
            gGL.syncMatrices();

            const size_t n_mega = sMegaMatDraws.size();
            for (size_t idx = 0; idx < n_mega; )
            {
                const MegaMatDraw& g0 = sMegaMatDraws[idx];
                if (specular > -1 && g0.specColorVal != lastSpecular)
                {
                    lastSpecular = g0.specColorVal;
                    glUniform4fv(specular, 1, lastSpecular.mV);
                }
                if (intensity != -1 && lastIntensity != g0.envIntensityVal)
                {
                    lastIntensity = g0.envIntensityVal;
                    glUniform1f(intensity, lastIntensity);
                }
                if (minAlpha > -1 && lastMinimumAlpha != g0.minAlphaVal)
                {
                    lastMinimumAlpha = g0.minAlphaVal;
                    glUniform1f(minAlpha, lastMinimumAlpha);
                }
                if (brightness > -1 && lastFullbright != g0.fullbrightVal)
                {
                    lastFullbright = g0.fullbrightVal;
                    glUniform1f(brightness, lastFullbright);
                }
                if (normChannel > -1 && g0.normMap != lastNormalMap)
                {
                    lastNormalMap = g0.normMap;
                    llassert(lastNormalMap);
                    gGL.getTexUnit(normChannel)->bindFast(lastNormalMap);
                }
                if (specChannel > -1 && g0.specMap != lastSpecMap)
                {
                    lastSpecMap = g0.specMap;
                    llassert(lastSpecMap);
                    gGL.getTexUnit(specChannel)->bindFast(lastSpecMap);
                }
                if (g0.diffuse != lastDiffuse)
                {
                    lastDiffuse = g0.diffuse;
                    if (lastDiffuse)
                    {
                        gGL.getTexUnit(diffuseChannel)->bindFast(lastDiffuse);
                    }
                    else
                    {
                        gGL.getTexUnit(diffuseChannel)->unbindFast(LLTexUnit::TT_TEXTURE);
                    }
                }

                sMegaCmds.clear();
                while (idx < n_mega)
                {
                    const MegaMatDraw& d = sMegaMatDraws[idx];
                    if (d.normMap != g0.normMap
                        || d.specMap != g0.specMap
                        || d.diffuse != g0.diffuse
                        || d.minAlphaVal != g0.minAlphaVal
                        || d.fullbrightVal != g0.fullbrightVal
                        || d.envIntensityVal != g0.envIntensityVal
                        || d.specColorVal != g0.specColorVal)
                    {
                        break;
                    }
                    ++idx;
                    if (!sMegaCmds.empty())
                    {
                        auto& prev = sMegaCmds.back();
                        if (prev.baseVertex == d.baseVertex
                            && prev.baseInstance == d.baseInstance
                            && prev.firstIndex + prev.count == d.firstIndex)
                        {
                            prev.count += d.count;
                            continue;
                        }
                    }
                    sMegaCmds.push_back({ d.count, 1u, d.firstIndex, d.baseVertex, d.baseInstance });
                }
                LLVertexBuffer::submitMultiDrawIndirect(LLRender::TRIANGLES, GL_UNSIGNED_SHORT, sMegaCmds.data(), static_cast<U32>(sMegaCmds.size()));
            }
        }

        if (sFallbackMatDraws.empty())
        {
            return;
        }
        begin = sFallbackMatDraws.data();
        end = sFallbackMatDraws.data() + sFallbackMatDraws.size();
        }
    }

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
                vb->drawRangeFast(LLRender::TRIANGLES, min_start, max_end, static_cast<U32>(counts[0]), params.mOffset);
            }
            else
            {
                LLVertexBuffer::DrawElementsIndirectCommand cmds[MAX_MULTI_DRAW];
                const size_t shift = (idx_stride == 4) ? 2 : 1;
                const S32 base_vert = vb->getMegaBaseVertex();
                const U32 first_idx_base = vb->getMegaFirstIndex();
                const U32 base_inst = (rigged && gGLManager.mHasRiggedSSBO) ? LLVertexBuffer::sCurrentBoneBaseInstance : 0u;
                for (GLsizei k = 0; k < batch_n; ++k)
                {
                    cmds[k].count = static_cast<U32>(counts[k]);
                    cmds[k].instanceCount = 1u;
                    cmds[k].firstIndex = first_idx_base + static_cast<U32>(reinterpret_cast<uintptr_t>(offsets[k]) >> shift);
                    cmds[k].baseVertex = base_vert;
                    cmds[k].baseInstance = base_inst;
                }
                LLVertexBuffer::submitMultiDrawIndirect(LLRender::TRIANGLES, idx_type, cmds, static_cast<U32>(batch_n));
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
