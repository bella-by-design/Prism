/**
 * @file lldrawpool.cpp
 * @brief LLDrawPool class implementation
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

#include "lldrawpool.h"
#include "llrender.h"
#include "llfasttimer.h"
#include "llviewercontrol.h"

#include "lldrawable.h"
#include "lldrawpoolalpha.h"
#include "lldrawpoolavatar.h"
#include "lldrawpoolbump.h"
#include "lldrawpoolmaterials.h"
#include "lldrawpoolpbropaque.h"
#include "lldrawpoolsimple.h"
#include "lldrawpoolsky.h"
#include "lldrawpooltree.h"
#include "lldrawpoolterrain.h"
#include "lldrawpoolwater.h"
#include "lldrawpoolwaterexclusion.h"
#include "llface.h"
#include "llviewerobjectlist.h" // For debug listing.
#include "pipeline.h"
#include "llspatialpartition.h"
#include "llviewercamera.h"
#include "lldrawpoolwlsky.h"
#include "llglslshader.h"
#include "llglcommonfunc.h"
#include "llvoavatar.h"
#include "llviewershadermgr.h"

S32 LLDrawPool::sNumDrawPools = 0;

//=============================
// Draw Pool Implementation
//=============================
LLDrawPool *LLDrawPool::createPool(const U32 type, LLViewerTexture *tex0)
{
    LLDrawPool *poolp = NULL;
    switch (type)
    {
    case POOL_SIMPLE:
        poolp = new LLDrawPoolSimple();
        break;
    case POOL_GRASS:
        poolp = new LLDrawPoolGrass();
        break;
    case POOL_ALPHA_MASK:
        poolp = new LLDrawPoolAlphaMask();
        break;
    case POOL_FULLBRIGHT_ALPHA_MASK:
        poolp = new LLDrawPoolFullbrightAlphaMask();
        break;
    case POOL_FULLBRIGHT:
        poolp = new LLDrawPoolFullbright();
        break;
    case POOL_GLOW:
        poolp = new LLDrawPoolGlow();
        break;
    case POOL_ALPHA_PRE_WATER:
        poolp = new LLDrawPoolAlpha(LLDrawPool::POOL_ALPHA_PRE_WATER);
        break;
    case POOL_ALPHA_POST_WATER:
        poolp = new LLDrawPoolAlpha(LLDrawPool::POOL_ALPHA_POST_WATER);
        break;
    case POOL_AVATAR:
    case POOL_CONTROL_AV:
        poolp = new LLDrawPoolAvatar(type);
        break;
    case POOL_TREE:
        poolp = new LLDrawPoolTree(tex0);
        break;
    case POOL_TERRAIN:
        poolp = new LLDrawPoolTerrain(tex0);
        break;
    case POOL_SKY:
        poolp = new LLDrawPoolSky();
        break;
    case POOL_VOIDWATER:
    case POOL_WATER:
        poolp = new LLDrawPoolWater();
        break;
    case POOL_BUMP:
        poolp = new LLDrawPoolBump();
        break;
    case POOL_MATERIALS:
        poolp = new LLDrawPoolMaterials();
        break;
    case POOL_WL_SKY:
        poolp = new LLDrawPoolWLSky();
        break;
    case POOL_GLTF_PBR:
        poolp = new LLDrawPoolGLTFPBR();
        break;
    case POOL_GLTF_PBR_ALPHA_MASK:
        poolp = new LLDrawPoolGLTFPBR(LLDrawPool::POOL_GLTF_PBR_ALPHA_MASK);
        break;
    case POOL_WATEREXCLUSION:
        poolp = new LLDrawPoolWaterExclusion();
        break;
    default:
        LL_ERRS() << "Unknown draw pool type!" << LL_ENDL;
        return NULL;
    }

    llassert(poolp->mType == type);
    return poolp;
}

LLDrawPool::LLDrawPool(const U32 type)
{
    mType = type;
    sNumDrawPools++;
    mId = sNumDrawPools;
    mShaderLevel = 0;
    mSkipRender = false;
}

LLDrawPool::~LLDrawPool()
{

}

LLViewerTexture *LLDrawPool::getDebugTexture()
{
    return NULL;
}

//virtual
void LLDrawPool::beginRenderPass( S32 pass )
{
}

//virtual
S32  LLDrawPool::getNumPasses()
{
    return 1;
}

//virtual
void LLDrawPool::beginDeferredPass(S32 pass)
{

}

//virtual
void LLDrawPool::endDeferredPass(S32 pass)
{

}

//virtual
S32 LLDrawPool::getNumDeferredPasses()
{
    return 0;
}

//virtual
void LLDrawPool::renderDeferred(S32 pass)
{

}

//virtual
void LLDrawPool::beginPostDeferredPass(S32 pass)
{

}

//virtual
void LLDrawPool::endPostDeferredPass(S32 pass)
{

}

//virtual
S32 LLDrawPool::getNumPostDeferredPasses()
{
    return 0;
}

//virtual
void LLDrawPool::renderPostDeferred(S32 pass)
{

}

//virtual
void LLDrawPool::endRenderPass( S32 pass )
{
    //make sure channel 0 is active channel
    gGL.getTexUnit(0)->activate();
}

//virtual
void LLDrawPool::beginShadowPass(S32 pass)
{

}

//virtual
void LLDrawPool::endShadowPass(S32 pass)
{

}

//virtual
S32 LLDrawPool::getNumShadowPasses()
{
    return 0;
}

//virtual
void LLDrawPool::renderShadow(S32 pass)
{

}

//=============================
// Face Pool Implementation
//=============================
LLFacePool::LLFacePool(const U32 type)
: LLDrawPool(type)
{
    resetDrawOrders();
}

LLFacePool::~LLFacePool()
{
    destroy();
}

void LLFacePool::destroy()
{
    if (!mReferences.empty())
    {
        LL_INFOS() << mReferences.size() << " references left on deletion of draw pool!" << LL_ENDL;
    }
}

void LLFacePool::dirtyTextures(const std::set<LLViewerFetchedTexture*>& textures)
{
}

void LLFacePool::enqueue(LLFace* facep)
{
    mDrawFace.push_back(facep);
}

// virtual
bool LLFacePool::addFace(LLFace *facep)
{
    addFaceReference(facep);
    return true;
}

// virtual
bool LLFacePool::removeFace(LLFace *facep)
{
    removeFaceReference(facep);

    vector_replace_with_last(mDrawFace, facep);

    return true;
}

// Not absolutely sure if we should be resetting all of the chained pools as well - djs
void LLFacePool::resetDrawOrders()
{
    mDrawFace.resize(0);
}

LLViewerTexture *LLFacePool::getTexture()
{
    return NULL;
}

void LLFacePool::removeFaceReference(LLFace *facep)
{
    if (facep->getReferenceIndex() != -1)
    {
        if (facep->getReferenceIndex() != (S32)mReferences.size())
        {
            LLFace *back = mReferences.back();
            mReferences[facep->getReferenceIndex()] = back;
            back->setReferenceIndex(facep->getReferenceIndex());
        }
        mReferences.pop_back();
    }
    facep->setReferenceIndex(-1);
}

void LLFacePool::addFaceReference(LLFace *facep)
{
    if (-1 == facep->getReferenceIndex())
    {
        facep->setReferenceIndex(static_cast<S32>(mReferences.size()));
        mReferences.push_back(facep);
    }
}

void LLFacePool::pushFaceGeometry()
{
    for (LLFace* const& face : mDrawFace)
    {
        face->renderIndexed();
    }
}

bool LLFacePool::verify() const
{
    bool ok = true;

    for (std::vector<LLFace*>::const_iterator iter = mDrawFace.begin();
         iter != mDrawFace.end(); iter++)
    {
        const LLFace* facep = *iter;
        if (facep->getPool() != this)
        {
            LL_INFOS() << "Face in wrong pool!" << LL_ENDL;
            facep->printDebugInfo();
            ok = false;
        }
        else if (!facep->verify())
        {
            ok = false;
        }
    }

    return ok;
}

void LLFacePool::printDebugInfo() const
{
    LL_INFOS() << "Pool " << this << " Type: " << getType() << LL_ENDL;
}

bool LLFacePool::LLOverrideFaceColor::sOverrideFaceColor = false;

void LLFacePool::LLOverrideFaceColor::setColor(const LLColor4& color)
{
    gGL.diffuseColor4fv(color.mV);
}

void LLFacePool::LLOverrideFaceColor::setColor(const LLColor4U& color)
{
    gGL.diffuseColor4ubv(color.mV);
}

void LLFacePool::LLOverrideFaceColor::setColor(F32 r, F32 g, F32 b, F32 a)
{
    gGL.diffuseColor4f(r,g,b,a);
}


//=============================
// Render Pass Implementation
//=============================
LLRenderPass::LLRenderPass(const U32 type)
: LLDrawPool(type)
{

}

LLRenderPass::~LLRenderPass()
{

}

void LLRenderPass::renderGroup(LLSpatialGroup* group, U32 type, bool texture)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LLSpatialGroup::drawmap_elem_t& draw_info = group->mDrawMap[type];

    for (LLSpatialGroup::drawmap_elem_t::iterator k = draw_info.begin(); k != draw_info.end(); ++k)
    {
        LLDrawInfo *pparams = *k;
        if (pparams)
        {
            pushBatch(*pparams, texture);
        }
    }
}

void LLRenderPass::renderRiggedGroup(LLSpatialGroup* group, U32 type, bool texture)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LLSpatialGroup::drawmap_elem_t& draw_info = group->mDrawMap[type];
    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    bool skipLastSkin = false;

    for (LLSpatialGroup::drawmap_elem_t::iterator k = draw_info.begin(); k != draw_info.end(); ++k)
    {
        LLDrawInfo* pparams = *k;
        if (pparams)
        {
            if (uploadMatrixPalette(pparams->mAvatar, pparams->mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
            {
                pushBatch(*pparams, texture);
            }
        }
    }
}

namespace
{
    struct DrawElementsIndirectCmd
    {
        GLuint count;
        GLuint instanceCount;
        GLuint firstIndex;
        GLint  baseVertex;
        GLuint baseInstance;
    };

    inline void submitMultiDrawIndirect(GLenum idx_type, const GLsizei* counts, const GLvoid* const* offsets, size_t idx_stride, GLsizei batch_n)
    {
        if (glMultiDrawElementsIndirect)
        {
            static GLuint sIndirectBO = 0;
            static DrawElementsIndirectCmd* sMappedRing = nullptr;
            static bool sPersistentSupported = false;
            static constexpr GLsizei MAX_MDI_CMDS = 64;
            static constexpr size_t RING_CAPACITY = 204800; // ~4 MB persistent ring (~10+ frames in flight)
            static constexpr GLsizeiptr RING_BYTES = static_cast<GLsizeiptr>(RING_CAPACITY * sizeof(DrawElementsIndirectCmd));
            static size_t sRingCursor = 0;

            if (sIndirectBO == 0)
            {
                glGenBuffers(1, &sIndirectBO);
                glBindBuffer(GL_DRAW_INDIRECT_BUFFER, sIndirectBO);
                if (glBufferStorage && glMapBufferRange)
                {
                    const GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
                    glBufferStorage(GL_DRAW_INDIRECT_BUFFER, RING_BYTES, nullptr, flags);
                    sMappedRing = static_cast<DrawElementsIndirectCmd*>(
                        glMapBufferRange(GL_DRAW_INDIRECT_BUFFER, 0, RING_BYTES, flags));
                    sPersistentSupported = (sMappedRing != nullptr);
                }
                if (!sPersistentSupported)
                {
                    glBufferData(GL_DRAW_INDIRECT_BUFFER, RING_BYTES, nullptr, GL_STREAM_DRAW);
                }
            }
            else
            {
                glBindBuffer(GL_DRAW_INDIRECT_BUFFER, sIndirectBO);
                if (sRingCursor + static_cast<size_t>(batch_n) > RING_CAPACITY)
                {
                    if (!sPersistentSupported)
                    {
                        glBufferData(GL_DRAW_INDIRECT_BUFFER, RING_BYTES, nullptr, GL_STREAM_DRAW);
                    }
                    sRingCursor = 0;
                }
            }

            const size_t shift = (idx_stride == 4) ? 2 : 1;
            const GLintptr byte_off = static_cast<GLintptr>(sRingCursor * sizeof(DrawElementsIndirectCmd));
            if (sPersistentSupported)
            {
                DrawElementsIndirectCmd* dst = sMappedRing + sRingCursor;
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
                DrawElementsIndirectCmd cmds[MAX_MDI_CMDS];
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
            sRingCursor += static_cast<size_t>(batch_n);
        }
        else
        {
            glMultiDrawElements(GL_TRIANGLES, counts, idx_type, offsets, batch_n);
        }
    }
}

void LLRenderPass::pushBatches(U32 type, bool texture, bool batch_textures)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    if (texture)
    {
        auto* begin = gPipeline.beginRenderMap(type);
        auto* end = gPipeline.endRenderMap(type);

        struct BatchSortKey
        {
            uintptr_t tex;
            uintptr_t vb;
            uintptr_t mat;
            U32 offset;
            LLDrawInfo* info;
        };
        static std::vector<BatchSortKey> sBatchKeys;
        sBatchKeys.clear();
        for (LLCullResult::drawinfo_iterator it = begin; it != end; )
        {
#if defined(_MSC_VER)
            if (it + 2 < end)
            {
                _mm_prefetch(reinterpret_cast<const char*>(*(it + 2)), _MM_HINT_T0);
            }
#endif
            LLDrawInfo* info = *it;
            LLCullResult::increment_iterator(it, end);
            if (info && info->mCount)
            {
                sBatchKeys.push_back({
                    reinterpret_cast<uintptr_t>(info->mTexture.get()),
                    reinterpret_cast<uintptr_t>(info->mVertexBuffer.get()),
                    reinterpret_cast<uintptr_t>(info->mModelMatrix),
                    info->mOffset,
                    info
                });
            }
        }
        if (sBatchKeys.empty())
        {
            return;
        }
        if (sBatchKeys.size() > 1)
        {
            std::sort(sBatchKeys.begin(), sBatchKeys.end(), [](const BatchSortKey& a, const BatchSortKey& b) {
                if (a.tex != b.tex) return a.tex < b.tex;
                if (a.vb != b.vb) return a.vb < b.vb;
                if (a.mat != b.mat) return a.mat < b.mat;
                return a.offset < b.offset;
            });
        }

        constexpr GLsizei MAX_MULTI_DRAW = 64;
        GLsizei counts[MAX_MULTI_DRAW];
        const GLvoid* offsets[MAX_MULTI_DRAW];
        bool matrices_synced = false;
        LLVertexBuffer* last_vb = nullptr;
        size_t idx_stride = 2;
        GLenum idx_type = GL_UNSIGNED_SHORT;
        LLViewerTexture* last_tex = nullptr;
        bool last_tex_known = false;

        const size_t n_keys = sBatchKeys.size();
        for (size_t idx = 0; idx < n_keys; )
        {
#if defined(_MSC_VER)
            if (idx + 2 < n_keys)
            {
                const BatchSortKey& pf = sBatchKeys[idx + 2];
                _mm_prefetch(reinterpret_cast<const char*>(pf.info), _MM_HINT_T0);
                if (pf.tex)
                {
                    _mm_prefetch(reinterpret_cast<const char*>(pf.tex), _MM_HINT_T0);
                }
            }
#endif
            const BatchSortKey& k0 = sBatchKeys[idx++];
            LLDrawInfo* first = k0.info;

            if ((batch_textures && first->mTextureList.size() > 1) || first->mTextureMatrix != nullptr || !k0.vb)
            {
                pushBatch(*first, texture, batch_textures);
                matrices_synced = false;
                last_vb = nullptr;
                last_tex_known = false;
                continue;
            }

            LLVertexBuffer* vb = reinterpret_cast<LLVertexBuffer*>(k0.vb);
            const LLMatrix4* model_mat = reinterpret_cast<const LLMatrix4*>(k0.mat);
            LLViewerTexture* tex = reinterpret_cast<LLViewerTexture*>(k0.tex);

            if (!matrices_synced || model_mat != gGLLastMatrix)
            {
                applyModelMatrix(model_mat);
                gGL.syncMatrices();
                matrices_synced = true;
            }
            if (!last_tex_known || tex != last_tex)
            {
                if (tex)
                {
                    gGL.getTexUnit(0)->bindFast(tex);
                }
                else
                {
                    gGL.getTexUnit(0)->unbindFast(LLTexUnit::TT_TEXTURE);
                }
                last_tex = tex;
                last_tex_known = true;
            }
            if (vb != last_vb)
            {
                vb->setBuffer();
                const U32 num_indices = vb->getNumIndices();
                idx_stride = (num_indices > 0 && vb->getIndicesSize() == num_indices * 4) ? 4 : 2;
                idx_type = (idx_stride == 4) ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
                last_vb = vb;
            }

            GLsizei batch_n = 1;
            counts[0] = static_cast<GLsizei>(first->mCount);
            offsets[0] = reinterpret_cast<const GLvoid*>(first->mOffset * idx_stride);
            U32 last_end_idx = first->mOffset + first->mCount;
            U32 min_start = first->mStart;
            U32 max_end = first->mEnd;

            while (idx < n_keys && batch_n < MAX_MULTI_DRAW)
            {
                const BatchSortKey& kn = sBatchKeys[idx];
                if (kn.tex != k0.tex || kn.vb != k0.vb || kn.mat != k0.mat)
                {
                    break;
                }
                LLDrawInfo* next = kn.info;
                if (next->mTextureMatrix != nullptr || (batch_textures && next->mTextureList.size() > 1))
                {
                    break;
                }
                ++idx;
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
            else
            {
                submitMultiDrawIndirect(idx_type, counts, offsets, idx_stride, batch_n);
            }
        }
    }
    else
    {
        pushUntexturedBatches(type);
    }
}

void LLRenderPass::pushUntexturedBatches(U32 type)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    auto* begin = gPipeline.beginRenderMap(type);
    auto* end = gPipeline.endRenderMap(type);
    if (end - begin > 1)
    {
        std::sort(begin, end, [](const LLDrawInfo* a, const LLDrawInfo* b) {
            if (a->mAvatar != b->mAvatar) return a->mAvatar < b->mAvatar;
            if (a->mSkinInfo != b->mSkinInfo) return a->mSkinInfo < b->mSkinInfo;
            if (a->mVertexBuffer.get() != b->mVertexBuffer.get()) return a->mVertexBuffer.get() < b->mVertexBuffer.get();
            if (a->mModelMatrix != b->mModelMatrix) return a->mModelMatrix < b->mModelMatrix;
            return a->mOffset < b->mOffset;
        });
    }

    constexpr GLsizei MAX_MULTI_DRAW = 64;
    GLsizei counts[MAX_MULTI_DRAW];
    const GLvoid* offsets[MAX_MULTI_DRAW];
    bool matrices_synced = false;
    LLVertexBuffer* last_vb = nullptr;
    size_t idx_stride = 2;
    GLenum idx_type = GL_UNSIGNED_SHORT;

    for (LLCullResult::drawinfo_iterator i = begin; i != end; )
    {
#if defined(_MSC_VER)
        if (i + 2 < end)
        {
            LLDrawInfo* pf = *(i + 2);
            _mm_prefetch(reinterpret_cast<const char*>(pf), _MM_HINT_T0);
            if (pf)
            {
                _mm_prefetch(reinterpret_cast<const char*>(pf->mVertexBuffer.get()), _MM_HINT_T0);
            }
        }
#endif
        LLDrawInfo* first = *i;
        LLCullResult::increment_iterator(i, end);

        if (!first || !first->mCount || !first->mVertexBuffer)
        {
            continue;
        }

        LLVertexBuffer* vb = first->mVertexBuffer.get();
        const LLMatrix4* model_mat = first->mModelMatrix;

        if (!matrices_synced || model_mat != gGLLastMatrix)
        {
            applyModelMatrix(model_mat);
            gGL.syncMatrices();
            matrices_synced = true;
        }
        if (vb != last_vb)
        {
            vb->setBuffer();
            const U32 num_indices = vb->getNumIndices();
            idx_stride = (num_indices > 0 && vb->getIndicesSize() == num_indices * 4) ? 4 : 2;
            idx_type = (idx_stride == 4) ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
            last_vb = vb;
        }

        GLsizei batch_n = 1;
        counts[0] = static_cast<GLsizei>(first->mCount);
        offsets[0] = reinterpret_cast<const GLvoid*>(first->mOffset * idx_stride);
        U32 last_end_idx = first->mOffset + first->mCount;
        U32 min_start = first->mStart;
        U32 max_end = first->mEnd;

        while (i != end && batch_n < MAX_MULTI_DRAW)
        {
            LLDrawInfo* next = *i;
            if (!next || !next->mCount)
            {
                LLCullResult::increment_iterator(i, end);
                continue;
            }
            if (next->mVertexBuffer.get() != vb || next->mModelMatrix != model_mat)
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
        else
        {
            submitMultiDrawIndirect(idx_type, counts, offsets, idx_stride, batch_n);
        }
    }
}

    // Merge all untextured shadow/depth passes sharing the same shader into a single
    // VB/matrix-sorted coalesced + MDI submission to eliminate cross-type draw breaks.
    void LLRenderPass::pushUntexturedBatchesMulti(const U32* types, size_t num_types, bool rigged)
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
        struct UntexKey
        {
            uintptr_t vb;
            uintptr_t mat;
            U32 offset;
            LLDrawInfo* info;
        };
        static std::vector<UntexKey> sStaticKeys;
        static std::vector<LLDrawInfo*> sRiggedMerged;

        if (!rigged)
        {
            sStaticKeys.clear();
            for (size_t t = 0; t < num_types; ++t)
            {
                auto* begin = gPipeline.beginRenderMap(types[t]);
                auto* end = gPipeline.endRenderMap(types[t]);
                for (LLCullResult::drawinfo_iterator i = begin; i != end; )
                {
#if defined(_MSC_VER)
                    if (i + 2 < end)
                    {
                        _mm_prefetch(reinterpret_cast<const char*>(*(i + 2)), _MM_HINT_T0);
                    }
#endif
                    LLDrawInfo* info = *i;
                    LLCullResult::increment_iterator(i, end);
                    if (info && info->mCount && info->mVertexBuffer)
                    {
                        sStaticKeys.push_back({
                            reinterpret_cast<uintptr_t>(info->mVertexBuffer.get()),
                            reinterpret_cast<uintptr_t>(info->mModelMatrix),
                            info->mOffset,
                            info
                        });
                    }
                }
            }

            if (sStaticKeys.empty())
            {
                return;
            }

            if (sStaticKeys.size() > 1)
            {
                std::sort(sStaticKeys.begin(), sStaticKeys.end(), [](const UntexKey& a, const UntexKey& b) {
                    if (a.vb != b.vb) return a.vb < b.vb;
                    if (a.mat != b.mat) return a.mat < b.mat;
                    return a.offset < b.offset;
                });
            }

            constexpr GLsizei MAX_MULTI_DRAW = 64;
            GLsizei counts[MAX_MULTI_DRAW];
            const GLvoid* offsets[MAX_MULTI_DRAW];
            bool matrices_synced = false;
            LLVertexBuffer* last_vb = nullptr;
            size_t idx_stride = 2;
            GLenum idx_type = GL_UNSIGNED_SHORT;

            const size_t n = sStaticKeys.size();
            for (size_t idx = 0; idx < n; )
            {
#if defined(_MSC_VER)
                if (idx + 2 < n)
                {
                    _mm_prefetch(reinterpret_cast<const char*>(sStaticKeys[idx + 2].info), _MM_HINT_T0);
                }
#endif
                const UntexKey& k0 = sStaticKeys[idx++];
                LLDrawInfo* first = k0.info;
                LLVertexBuffer* vb = reinterpret_cast<LLVertexBuffer*>(k0.vb);
                const LLMatrix4* model_mat = reinterpret_cast<const LLMatrix4*>(k0.mat);

                if (!matrices_synced || model_mat != gGLLastMatrix)
                {
                    applyModelMatrix(model_mat);
                    gGL.syncMatrices();
                    matrices_synced = true;
                }
                if (vb != last_vb)
                {
                    vb->setBuffer();
                    const U32 num_indices = vb->getNumIndices();
                    idx_stride = (num_indices > 0 && vb->getIndicesSize() == num_indices * 4) ? 4 : 2;
                    idx_type = (idx_stride == 4) ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
                    last_vb = vb;
                }

                GLsizei batch_n = 1;
                counts[0] = static_cast<GLsizei>(first->mCount);
                offsets[0] = reinterpret_cast<const GLvoid*>(first->mOffset * idx_stride);
                U32 last_end_idx = first->mOffset + first->mCount;
                U32 min_start = first->mStart;
                U32 max_end = first->mEnd;

                while (idx < n && batch_n < MAX_MULTI_DRAW)
                {
                    const UntexKey& kn = sStaticKeys[idx];
                    if (kn.vb != k0.vb || kn.mat != k0.mat)
                    {
                        break;
                    }
                    ++idx;
                    LLDrawInfo* next = kn.info;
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
                else
                {
                    submitMultiDrawIndirect(idx_type, counts, offsets, idx_stride, batch_n);
                }
            }
            return;
        }

        sRiggedMerged.clear();
        for (size_t t = 0; t < num_types; ++t)
        {
            const U32 pass_type = types[t] + 1;
            auto* begin = gPipeline.beginRenderMap(pass_type);
            auto* end = gPipeline.endRenderMap(pass_type);
            for (LLCullResult::drawinfo_iterator i = begin; i != end; )
            {
                LLDrawInfo* info = *i;
                LLCullResult::increment_iterator(i, end);
                if (info && info->mCount && info->mVertexBuffer)
                {
                    sRiggedMerged.push_back(info);
                }
            }
        }

        if (sRiggedMerged.empty())
        {
            return;
        }

        if (sRiggedMerged.size() > 1)
        {
            std::sort(sRiggedMerged.begin(), sRiggedMerged.end(), [](const LLDrawInfo* a, const LLDrawInfo* b) {
                if (a->mAvatar != b->mAvatar) return a->mAvatar < b->mAvatar;
                if (a->mSkinInfo != b->mSkinInfo) return a->mSkinInfo < b->mSkinInfo;
                if (a->mVertexBuffer.get() != b->mVertexBuffer.get()) return a->mVertexBuffer.get() < b->mVertexBuffer.get();
                if (a->mModelMatrix != b->mModelMatrix) return a->mModelMatrix < b->mModelMatrix;
                return a->mOffset < b->mOffset;
            });
        }

        constexpr GLsizei MAX_MULTI_DRAW = 64;
        GLsizei counts[MAX_MULTI_DRAW];
        const GLvoid* offsets[MAX_MULTI_DRAW];
        bool matrices_synced = false;
        LLVertexBuffer* last_vb = nullptr;
        size_t idx_stride = 2;
        GLenum idx_type = GL_UNSIGNED_SHORT;
        const LLVOAvatar* lastAvatar = nullptr;
        U64 lastMeshId = 0;
        bool skipLastSkin = false;

        const size_t n = sRiggedMerged.size();
        for (size_t idx = 0; idx < n; )
        {
#if defined(_MSC_VER)
            if (idx + 2 < n)
            {
                LLDrawInfo* pf = sRiggedMerged[idx + 2];
                _mm_prefetch(reinterpret_cast<const char*>(pf), _MM_HINT_T0);
                _mm_prefetch(reinterpret_cast<const char*>(pf->mVertexBuffer.get()), _MM_HINT_T0);
            }
#endif
            LLDrawInfo* first = sRiggedMerged[idx++];
            if (!uploadMatrixPalette(first->mAvatar, first->mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
            {
                continue;
            }

            LLVertexBuffer* vb = first->mVertexBuffer.get();
            const LLMatrix4* model_mat = first->mModelMatrix;

            if (!matrices_synced || model_mat != gGLLastMatrix)
            {
                applyModelMatrix(model_mat);
                gGL.syncMatrices();
                matrices_synced = true;
            }
            if (vb != last_vb)
            {
                vb->setBuffer();
                const U32 num_indices = vb->getNumIndices();
                idx_stride = (num_indices > 0 && vb->getIndicesSize() == num_indices * 4) ? 4 : 2;
                idx_type = (idx_stride == 4) ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
                last_vb = vb;
            }

            GLsizei batch_n = 1;
            counts[0] = static_cast<GLsizei>(first->mCount);
            offsets[0] = reinterpret_cast<const GLvoid*>(first->mOffset * idx_stride);
            U32 last_end_idx = first->mOffset + first->mCount;
            U32 min_start = first->mStart;
            U32 max_end = first->mEnd;

            while (idx < n && batch_n < MAX_MULTI_DRAW)
            {
                LLDrawInfo* next = sRiggedMerged[idx];
                if (next->mVertexBuffer.get() != vb
                    || next->mModelMatrix != model_mat
                    || next->mAvatar != first->mAvatar
                    || next->mSkinInfo != first->mSkinInfo)
                {
                    break;
                }
                ++idx;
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
            else
            {
                submitMultiDrawIndirect(idx_type, counts, offsets, idx_stride, batch_n);
            }
        }
    }

void LLRenderPass::pushRiggedBatches(U32 type, bool texture, bool batch_textures)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;

    if (texture)
    {
        const LLVOAvatar* lastAvatar = nullptr;
        U64 lastMeshId = 0;
        bool skipLastSkin = false;
        auto* begin = gPipeline.beginRenderMap(type);
        auto* end = gPipeline.endRenderMap(type);

        constexpr GLsizei MAX_MULTI_DRAW = 64;
        GLsizei counts[MAX_MULTI_DRAW];
        const GLvoid* offsets[MAX_MULTI_DRAW];
        bool matrices_synced = false;
        LLVertexBuffer* last_vb = nullptr;
        LLViewerTexture* last_tex = nullptr;
        bool last_tex_known = false;
        size_t idx_stride = 2;
        GLenum idx_type = GL_UNSIGNED_SHORT;

        for (LLCullResult::drawinfo_iterator i = begin; i != end; )
        {
#if defined(_MSC_VER)
            if (i + 2 < end)
            {
                LLDrawInfo* pf = *(i + 2);
                _mm_prefetch(reinterpret_cast<const char*>(pf), _MM_HINT_T0);
                if (pf && pf->mTexture.notNull())
                {
                    _mm_prefetch(reinterpret_cast<const char*>(pf->mTexture.get()), _MM_HINT_T0);
                }
            }
#endif
            LLDrawInfo* first = *i;
            LLCullResult::increment_iterator(i, end);

            if (!first || !first->mCount)
            {
                continue;
            }
            if (!uploadMatrixPalette(first->mAvatar, first->mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
            {
                continue;
            }
            if ((batch_textures && first->mTextureList.size() > 1) || first->mTextureMatrix != nullptr || !first->mVertexBuffer)
            {
                pushBatch(*first, texture, batch_textures);
                matrices_synced = false;
                last_vb = nullptr;
                last_tex_known = false;
                continue;
            }

            if (first->mModelMatrix != gGLLastMatrix)
            {
                applyModelMatrix(*first);
                matrices_synced = false;
            }

            LLViewerTexture* tex = first->mTexture.get();
            if (!last_tex_known || tex != last_tex)
            {
                if (tex)
                {
                    gGL.getTexUnit(0)->bindFast(tex);
                }
                else
                {
                    gGL.getTexUnit(0)->unbindFast(LLTexUnit::TT_TEXTURE);
                }
                last_tex = tex;
                last_tex_known = true;
            }

            LLVertexBuffer* vb = first->mVertexBuffer.get();
            if (vb != last_vb)
            {
                vb->setBuffer();
                const U32 num_indices = vb->getNumIndices();
                idx_stride = (num_indices > 0 && vb->getIndicesSize() == num_indices * 4) ? 4 : 2;
                idx_type = (idx_stride == 4) ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
                last_vb = vb;
            }
            if (!matrices_synced)
            {
                gGL.syncMatrices();
                matrices_synced = true;
            }

            counts[0] = static_cast<GLsizei>(first->mCount);
            offsets[0] = reinterpret_cast<const GLvoid*>(first->mOffset * idx_stride);
            U32 min_start = first->mStart;
            U32 max_end = first->mEnd;
            U32 last_end_idx = first->mOffset + first->mCount;
            GLsizei batch_n = 1;

            while (i != end && batch_n < MAX_MULTI_DRAW)
            {
                LLDrawInfo* next = *i;
                if (!next || !next->mCount
                    || next->mAvatar != first->mAvatar
                    || next->mSkinInfo != first->mSkinInfo
                    || next->mVertexBuffer.get() != vb
                    || next->mModelMatrix != first->mModelMatrix
                    || next->mTexture.get() != tex
                    || next->mTextureMatrix != nullptr
                    || (batch_textures && next->mTextureList.size() > 1))
                {
                    break;
                }
                LLCullResult::increment_iterator(i, end);
                if (next->mStart < min_start) min_start = next->mStart;
                if (next->mEnd > max_end) max_end = next->mEnd;
                if (next->mOffset == last_end_idx)
                {
                    counts[batch_n - 1] += static_cast<GLsizei>(next->mCount);
                    last_end_idx += next->mCount;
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
            else
            {
                submitMultiDrawIndirect(idx_type, counts, offsets, idx_stride, batch_n);
            }
        }
    }
    else
    {
        pushUntexturedRiggedBatches(type);
    }
}

void LLRenderPass::pushUntexturedRiggedBatches(U32 type)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    bool skipLastSkin = false;
    auto* begin = gPipeline.beginRenderMap(type);
    auto* end = gPipeline.endRenderMap(type);
    if (end - begin > 1)
    {
        std::sort(begin, end, [](const LLDrawInfo* a, const LLDrawInfo* b) {
            if (a->mAvatar != b->mAvatar) return a->mAvatar < b->mAvatar;
            if (a->mSkinInfo != b->mSkinInfo) return a->mSkinInfo < b->mSkinInfo;
            if (a->mVertexBuffer.get() != b->mVertexBuffer.get()) return a->mVertexBuffer.get() < b->mVertexBuffer.get();
            if (a->mModelMatrix != b->mModelMatrix) return a->mModelMatrix < b->mModelMatrix;
            return a->mOffset < b->mOffset;
        });
    }

    constexpr GLsizei MAX_MULTI_DRAW = 64;
    GLsizei counts[MAX_MULTI_DRAW];
    const GLvoid* offsets[MAX_MULTI_DRAW];
    bool matrices_synced = false;
    LLVertexBuffer* last_vb = nullptr;
    size_t idx_stride = 2;
    GLenum idx_type = GL_UNSIGNED_SHORT;

    for (LLCullResult::drawinfo_iterator i = begin; i != end; )
    {
#if defined(_MSC_VER)
        if (i + 2 < end)
        {
            _mm_prefetch(reinterpret_cast<const char*>(*(i + 2)), _MM_HINT_T0);
        }
#endif
        LLDrawInfo* first = *i;
        LLCullResult::increment_iterator(i, end);

        if (!first || !first->mCount || !first->mVertexBuffer)
        {
            continue;
        }
        if (!uploadMatrixPalette(first->mAvatar, first->mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
        {
            continue;
        }

        if (first->mModelMatrix != gGLLastMatrix)
        {
            applyModelMatrix(*first);
            matrices_synced = false;
        }

        LLVertexBuffer* vb = first->mVertexBuffer.get();
        if (vb != last_vb)
        {
            vb->setBuffer();
            const U32 num_indices = vb->getNumIndices();
            idx_stride = (num_indices > 0 && vb->getIndicesSize() == num_indices * 4) ? 4 : 2;
            idx_type = (idx_stride == 4) ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
            last_vb = vb;
        }
        if (!matrices_synced)
        {
            gGL.syncMatrices();
            matrices_synced = true;
        }

        counts[0] = static_cast<GLsizei>(first->mCount);
        offsets[0] = reinterpret_cast<const GLvoid*>(first->mOffset * idx_stride);
        U32 min_start = first->mStart;
        U32 max_end = first->mEnd;
        U32 last_end_idx = first->mOffset + first->mCount;
        GLsizei batch_n = 1;

        while (i != end && batch_n < MAX_MULTI_DRAW)
        {
            LLDrawInfo* next = *i;
            if (!next || !next->mCount
                || next->mAvatar != first->mAvatar
                || next->mSkinInfo != first->mSkinInfo
                || next->mVertexBuffer.get() != vb
                || next->mModelMatrix != first->mModelMatrix)
            {
                break;
            }
            LLCullResult::increment_iterator(i, end);
            if (next->mStart < min_start) min_start = next->mStart;
            if (next->mEnd > max_end) max_end = next->mEnd;
            if (next->mOffset == last_end_idx)
            {
                counts[batch_n - 1] += static_cast<GLsizei>(next->mCount);
                last_end_idx += next->mCount;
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
        else
        {
            submitMultiDrawIndirect(idx_type, counts, offsets, idx_stride, batch_n);
        }
    }
}

void LLRenderPass::pushMaskBatches(U32 type, bool texture, bool batch_textures)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    F32 lastCutoff = -1.f;
    bool matrices_synced = false;
    LLVertexBuffer* last_vb = nullptr;
    LLViewerTexture* last_tex = nullptr;
    bool last_tex_known = false;
    size_t idx_stride = 2;
    GLenum idx_type = GL_UNSIGNED_SHORT;

    constexpr GLsizei MAX_MULTI_DRAW = 64;
    GLsizei counts[MAX_MULTI_DRAW];
    const GLvoid* offsets[MAX_MULTI_DRAW];

    auto* begin = gPipeline.beginRenderMap(type);
    auto* end = gPipeline.endRenderMap(type);
    struct MaskSortKey
    {
        F32 cutoff;
        U32 offset;
        uintptr_t tex;
        uintptr_t vb;
        uintptr_t mat;
        LLDrawInfo* info;
    };
    static std::vector<MaskSortKey> sMaskKeys;
    sMaskKeys.clear();
    for (LLCullResult::drawinfo_iterator i = begin; i != end; )
    {
#if defined(_MSC_VER)
        if (i + 2 < end)
        {
            _mm_prefetch(reinterpret_cast<const char*>(*(i + 2)), _MM_HINT_T0);
        }
#endif
        LLDrawInfo* info = *i;
        LLCullResult::increment_iterator(i, end);
        if (info && info->mCount)
        {
            sMaskKeys.push_back({
                info->mAlphaMaskCutoff,
                info->mOffset,
                reinterpret_cast<uintptr_t>(info->mTexture.get()),
                reinterpret_cast<uintptr_t>(info->mVertexBuffer.get()),
                reinterpret_cast<uintptr_t>(info->mModelMatrix),
                info
            });
        }
    }
    if (sMaskKeys.empty())
    {
        return;
    }
    if (sMaskKeys.size() > 1)
    {
        std::sort(sMaskKeys.begin(), sMaskKeys.end(), [](const MaskSortKey& a, const MaskSortKey& b) {
            if (a.cutoff != b.cutoff) return a.cutoff < b.cutoff;
            if (a.tex != b.tex) return a.tex < b.tex;
            if (a.vb != b.vb) return a.vb < b.vb;
            if (a.mat != b.mat) return a.mat < b.mat;
            return a.offset < b.offset;
        });
    }
    const size_t n_mask = sMaskKeys.size();
    for (size_t idx = 0; idx < n_mask; )
    {
#if defined(_MSC_VER)
        if (idx + 2 < n_mask)
        {
            const MaskSortKey& pf = sMaskKeys[idx + 2];
            _mm_prefetch(reinterpret_cast<const char*>(pf.info), _MM_HINT_T0);
            if (pf.tex)
            {
                _mm_prefetch(reinterpret_cast<const char*>(pf.tex), _MM_HINT_T0);
            }
        }
#endif
        const MaskSortKey& k0 = sMaskKeys[idx++];
        LLDrawInfo* first = k0.info;
        if (k0.cutoff != lastCutoff)
        {
            LLGLSLShader::sCurBoundShaderPtr->setMinimumAlpha(k0.cutoff);
            lastCutoff = k0.cutoff;
        }
        if ((batch_textures && first->mTextureList.size() > 1) || first->mTextureMatrix != nullptr || !k0.vb)
        {
            pushBatch(*first, texture, batch_textures);
            matrices_synced = false;
            last_vb = nullptr;
            last_tex_known = false;
            continue;
        }

        const LLMatrix4* model_mat = reinterpret_cast<const LLMatrix4*>(k0.mat);
        if (model_mat != gGLLastMatrix)
        {
            applyModelMatrix(model_mat);
            matrices_synced = false;
        }

        LLViewerTexture* tex = reinterpret_cast<LLViewerTexture*>(k0.tex);
        if (!last_tex_known || tex != last_tex)
        {
            if (tex)
            {
                gGL.getTexUnit(0)->bindFast(tex);
            }
            else
            {
                gGL.getTexUnit(0)->unbindFast(LLTexUnit::TT_TEXTURE);
            }
            last_tex = tex;
            last_tex_known = true;
        }

        LLVertexBuffer* vb = reinterpret_cast<LLVertexBuffer*>(k0.vb);
        if (vb != last_vb)
        {
            vb->setBuffer();
            const U32 num_indices = vb->getNumIndices();
            idx_stride = (num_indices > 0 && vb->getIndicesSize() == num_indices * 4) ? 4 : 2;
            idx_type = (idx_stride == 4) ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
            last_vb = vb;
        }
        if (!matrices_synced)
        {
            gGL.syncMatrices();
            matrices_synced = true;
        }

        counts[0] = static_cast<GLsizei>(first->mCount);
        offsets[0] = reinterpret_cast<const GLvoid*>(first->mOffset * idx_stride);
        U32 min_start = first->mStart;
        U32 max_end = first->mEnd;
        U32 last_end_idx = first->mOffset + first->mCount;
        GLsizei batch_n = 1;

        while (idx < n_mask && batch_n < MAX_MULTI_DRAW)
        {
            const MaskSortKey& kn = sMaskKeys[idx];
            if (kn.cutoff != k0.cutoff || kn.tex != k0.tex || kn.vb != k0.vb || kn.mat != k0.mat)
            {
                break;
            }
            LLDrawInfo* next = kn.info;
            if (next->mTextureMatrix != nullptr || (batch_textures && next->mTextureList.size() > 1))
            {
                break;
            }
            ++idx;
            if (next->mStart < min_start) min_start = next->mStart;
            if (next->mEnd > max_end) max_end = next->mEnd;
            if (next->mOffset == last_end_idx)
            {
                counts[batch_n - 1] += static_cast<GLsizei>(next->mCount);
                last_end_idx += next->mCount;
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
        else
        {
            submitMultiDrawIndirect(idx_type, counts, offsets, idx_stride, batch_n);
        }
    }
}

void LLRenderPass::pushRiggedMaskBatches(U32 type, bool texture, bool batch_textures)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    bool skipLastSkin = false;
    F32 lastCutoff = -1.f;
    bool matrices_synced = false;
    LLVertexBuffer* last_vb = nullptr;
    LLViewerTexture* last_tex = nullptr;
    bool last_tex_known = false;
    size_t idx_stride = 2;
    GLenum idx_type = GL_UNSIGNED_SHORT;

    constexpr GLsizei MAX_MULTI_DRAW = 64;
    GLsizei counts[MAX_MULTI_DRAW];
    const GLvoid* offsets[MAX_MULTI_DRAW];

    auto* begin = gPipeline.beginRenderMap(type);
    auto* end = gPipeline.endRenderMap(type);
    if (end - begin > 1)
    {
        std::sort(begin, end, [](const LLDrawInfo* a, const LLDrawInfo* b) {
            if (a->mAvatar != b->mAvatar) return a->mAvatar < b->mAvatar;
            if (a->mSkinInfo != b->mSkinInfo) return a->mSkinInfo < b->mSkinInfo;
            if (a->mAlphaMaskCutoff != b->mAlphaMaskCutoff) return a->mAlphaMaskCutoff < b->mAlphaMaskCutoff;
            if (a->mTexture.get() != b->mTexture.get()) return a->mTexture.get() < b->mTexture.get();
            if (a->mVertexBuffer.get() != b->mVertexBuffer.get()) return a->mVertexBuffer.get() < b->mVertexBuffer.get();
            if (a->mModelMatrix != b->mModelMatrix) return a->mModelMatrix < b->mModelMatrix;
            return a->mOffset < b->mOffset;
        });
    }
    for (LLCullResult::drawinfo_iterator i = begin; i != end; )
    {
        LLDrawInfo* first = *i;
        LLCullResult::increment_iterator(i, end);

        llassert(first);
        if (!first || !first->mCount)
        {
            continue;
        }
        if (!uploadMatrixPalette(first->mAvatar, first->mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
        {
            continue;
        }
        if (first->mAlphaMaskCutoff != lastCutoff)
        {
            LLGLSLShader::sCurBoundShaderPtr->setMinimumAlpha(first->mAlphaMaskCutoff);
            lastCutoff = first->mAlphaMaskCutoff;
        }
        if ((batch_textures && first->mTextureList.size() > 1) || first->mTextureMatrix != nullptr || !first->mVertexBuffer)
        {
            pushBatch(*first, texture, batch_textures);
            matrices_synced = false;
            last_vb = nullptr;
            last_tex_known = false;
            continue;
        }

        if (first->mModelMatrix != gGLLastMatrix)
        {
            applyModelMatrix(*first);
            matrices_synced = false;
        }

        LLViewerTexture* tex = first->mTexture.get();
        if (!last_tex_known || tex != last_tex)
        {
            if (tex)
            {
                gGL.getTexUnit(0)->bindFast(tex);
            }
            else
            {
                gGL.getTexUnit(0)->unbindFast(LLTexUnit::TT_TEXTURE);
            }
            last_tex = tex;
            last_tex_known = true;
        }

        LLVertexBuffer* vb = first->mVertexBuffer.get();
        if (vb != last_vb)
        {
            vb->setBuffer();
            const U32 num_indices = vb->getNumIndices();
            idx_stride = (num_indices > 0 && vb->getIndicesSize() == num_indices * 4) ? 4 : 2;
            idx_type = (idx_stride == 4) ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
            last_vb = vb;
        }
        if (!matrices_synced)
        {
            gGL.syncMatrices();
            matrices_synced = true;
        }

        counts[0] = static_cast<GLsizei>(first->mCount);
        offsets[0] = reinterpret_cast<const GLvoid*>(first->mOffset * idx_stride);
        U32 min_start = first->mStart;
        U32 max_end = first->mEnd;
        U32 last_end_idx = first->mOffset + first->mCount;
        GLsizei batch_n = 1;

        while (i != end && batch_n < MAX_MULTI_DRAW)
        {
            LLDrawInfo* next = *i;
            if (!next || !next->mCount
                || next->mAvatar != first->mAvatar
                || next->mSkinInfo != first->mSkinInfo
                || next->mAlphaMaskCutoff != lastCutoff
                || next->mVertexBuffer.get() != vb
                || next->mModelMatrix != first->mModelMatrix
                || next->mTexture.get() != tex
                || next->mTextureMatrix != nullptr
                || (batch_textures && next->mTextureList.size() > 1))
            {
                break;
            }
            LLCullResult::increment_iterator(i, end);
            if (next->mStart < min_start) min_start = next->mStart;
            if (next->mEnd > max_end) max_end = next->mEnd;
            if (next->mOffset == last_end_idx)
            {
                counts[batch_n - 1] += static_cast<GLsizei>(next->mCount);
                last_end_idx += next->mCount;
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
        else
        {
            submitMultiDrawIndirect(idx_type, counts, offsets, idx_stride, batch_n);
        }
    }
}

void LLRenderPass::applyModelMatrix(const LLDrawInfo& params)
{
    applyModelMatrix(params.mModelMatrix);
}

void LLRenderPass::applyModelMatrix(const LLMatrix4* model_matrix)
{
    if (model_matrix != gGLLastMatrix)
    {
        gGLLastMatrix = model_matrix;
        gGL.matrixMode(LLRender::MM_MODELVIEW);
        gGL.loadMatrix(gGLModelView);
        if (model_matrix)
        {
            gGL.multMatrix((GLfloat*) model_matrix->mMatrix);
        }
        gPipeline.mMatrixOpCount++;
    }
}

void LLRenderPass::pushBatch(LLDrawInfo& params, bool texture, bool batch_textures)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    llassert(texture);

    if (!params.mCount)
    {
        return;
    }

    applyModelMatrix(params);

    bool tex_setup = false;

    {
        if (batch_textures && params.mTextureList.size() > 1)
        {
            for (U32 i = 0; i < params.mTextureList.size(); ++i)
            {
                if (params.mTextureList[i].notNull())
                {
                    gGL.getTexUnit(i)->bindFast(params.mTextureList[i]);
                }
            }
        }
        else
        { //not batching textures or batch has only 1 texture -- might need a texture matrix
            if (params.mTexture.notNull())
            {
                gGL.getTexUnit(0)->bindFast(params.mTexture);
                if (params.mTextureMatrix)
                {
                    tex_setup = true;
                    gGL.getTexUnit(0)->activate();
                    gGL.matrixMode(LLRender::MM_TEXTURE);
                    gGL.loadMatrix((GLfloat*) params.mTextureMatrix->mMatrix);
                    gPipeline.mTextureMatrixOps++;
                }
            }
            else
            {
                gGL.getTexUnit(0)->unbindFast(LLTexUnit::TT_TEXTURE);
            }
        }
    }
    // <FS:Beq> FIRE-34518 bugsplat access violation - place guard on unchecked mVertexBuffer access
    if (params.mVertexBuffer == nullptr)
    {
        LL_WARNS() << "LLRenderPass::pushBatch: params.mVertexBuffer is nullptr. drawRange skipped." << LL_ENDL;
        return;
    }
    // </FS:Beq>
    params.mVertexBuffer->setBuffer();
    params.mVertexBuffer->drawRange(LLRender::TRIANGLES, params.mStart, params.mEnd, params.mCount, params.mOffset);
    if (tex_setup)
    {
        gGL.matrixMode(LLRender::MM_TEXTURE0);
        gGL.loadIdentity();
        gGL.matrixMode(LLRender::MM_MODELVIEW);
    }
}

void LLRenderPass::pushUntexturedBatch(LLDrawInfo& params)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;

    if (!params.mCount)
    {
        return;
    }

    applyModelMatrix(params);

    params.mVertexBuffer->setBuffer();
    params.mVertexBuffer->drawRange(LLRender::TRIANGLES, params.mStart, params.mEnd, params.mCount, params.mOffset);
}

// static
bool LLRenderPass::uploadMatrixPalette(LLDrawInfo& params)
{
    // upload matrix palette to shader
    return uploadMatrixPalette(params.mAvatar, params.mSkinInfo);
}

//static
bool LLRenderPass::uploadMatrixPalette(LLVOAvatar* avatar, const LLMeshSkinInfo* skinInfo) // <FS:Beq/> be defensive about UAF with skinInfo during LocalMesh
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    if (!avatar)
    {
        return false;
    }
    const LLVOAvatar::MatrixPaletteCache& mpc = avatar->updateSkinInfoMatrixPalette(skinInfo);
    U32 count = static_cast<U32>(mpc.mMatrixPalette.size());

    if (count == 0)
    {
        //skin info not loaded yet, don't render
        return false;
    }

    LLGLSLShader::sCurBoundShaderPtr->uniformMatrix3x4fv(LLViewerShaderMgr::AVATAR_MATRIX,
        count,
        false,
        (GLfloat*)&(mpc.mGLMp[0]));

    return true;
}

// Returns true if rendering should proceed
//static
bool LLRenderPass::uploadMatrixPalette(LLVOAvatar* avatar, const LLMeshSkinInfo* skinInfo, const LLVOAvatar*& lastAvatar, U64& lastMeshId, bool& skipLastSkin)// <FS:Beq/> be defensive about UAF with skinInfo during LocalMesh
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    llassert(skinInfo);
    llassert(LLGLSLShader::sCurBoundShaderPtr);

    if (!avatar)
    {
        return false;
    }

    if (avatar == lastAvatar && skinInfo->mHash == lastMeshId)
    {
        return !skipLastSkin;
    }

    const LLVOAvatar::MatrixPaletteCache& mpc = avatar->updateSkinInfoMatrixPalette(skinInfo);
    U32 count = static_cast<U32>(mpc.mMatrixPalette.size());
    // skipLastSkin -> skin info not loaded yet, don't render
    skipLastSkin = !bool(count);
    lastAvatar = avatar;
    lastMeshId = skinInfo->mHash;

    if (!skipLastSkin)
    {
        LLGLSLShader::sCurBoundShaderPtr->uniformMatrix3x4fv(LLViewerShaderMgr::AVATAR_MATRIX,
            count,
            false,
            (GLfloat*)&(mpc.mGLMp[0]));
    }

    return !skipLastSkin;
}

// Returns true if rendering should proceed
//static
bool LLRenderPass::uploadMatrixPalette(LLVOAvatar* avatar, const LLMeshSkinInfo* skinInfo, const LLVOAvatar*& lastAvatar, U64& lastMeshId, const LLGLSLShader*& lastAvatarShader, bool& skipLastSkin)// <FS:Beq/> be defensive about UAF with skinInfo during LocalMesh
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_AVATAR;

    llassert(skinInfo);
    llassert(LLGLSLShader::sCurBoundShaderPtr);

    if (!avatar)
    {
        return false;
    }

    if (avatar == lastAvatar && skinInfo->mHash == lastMeshId && lastAvatarShader == LLGLSLShader::sCurBoundShaderPtr)
    {
        return !skipLastSkin;
    }

    const LLVOAvatar::MatrixPaletteCache& mpc = avatar->updateSkinInfoMatrixPalette(skinInfo);
    U32 count = static_cast<U32>(mpc.mMatrixPalette.size());
    // skipLastSkin -> skin info not loaded yet, don't render
    skipLastSkin = !bool(count);
    lastAvatar = avatar;
    lastMeshId = skinInfo->mHash;
    lastAvatarShader = LLGLSLShader::sCurBoundShaderPtr;

    if (!skipLastSkin)
    {
        LLGLSLShader::sCurBoundShaderPtr->uniformMatrix3x4fv(LLViewerShaderMgr::AVATAR_MATRIX,
            count,
            false,
            (GLfloat*)&(mpc.mGLMp[0]));
    }

    return !skipLastSkin;
}

void setup_texture_matrix(LLDrawInfo& params)
{
    if (params.mTextureMatrix)
    { //special case implementation of texture animation here because of special handling of textures for PBR batches
        gGL.getTexUnit(0)->activate();
        gGL.matrixMode(LLRender::MM_TEXTURE);
        gGL.loadMatrix((GLfloat*)params.mTextureMatrix->mMatrix);
        gPipeline.mTextureMatrixOps++;
    }
}

void teardown_texture_matrix(LLDrawInfo& params)
{
    if (params.mTextureMatrix)
    {
        gGL.matrixMode(LLRender::MM_TEXTURE0);
        gGL.loadIdentity();
        gGL.matrixMode(LLRender::MM_MODELVIEW);
    }
}

void LLRenderPass::pushGLTFBatches(U32 type, bool textured)
{
    if (textured)
    {
        pushGLTFBatches(type);
    }
    else
    {
        pushUntexturedGLTFBatches(type);
    }
}

void LLRenderPass::pushGLTFBatches(U32 type)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    auto* begin = gPipeline.beginRenderMap(type);
    auto* end = gPipeline.endRenderMap(type);
    const LLFetchedGLTFMaterial* last_mat = nullptr;
    const LLViewerTexture* last_tex = nullptr;
    LLVertexBuffer* last_vb = nullptr;
    bool cull_disabled = false;

    for (LLCullResult::drawinfo_iterator i = begin; i != end; )
    {
#if defined(_MSC_VER)
        if (i + 2 < end)
        {
            LLDrawInfo* pf = *(i + 2);
            _mm_prefetch(reinterpret_cast<const char*>(pf), _MM_HINT_T0);
            if (pf)
            {
                _mm_prefetch(reinterpret_cast<const char*>(pf->mVertexBuffer.get()), _MM_HINT_T0);
                _mm_prefetch(reinterpret_cast<const char*>(pf->mTexture.get()), _MM_HINT_T0);
            }
        }
#endif
        LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWPOOL("pushGLTFBatch");
        LLDrawInfo& params = **i;
        LLCullResult::increment_iterator(i, end);

        auto& mat = params.mGLTFMaterial;
        const LLFetchedGLTFMaterial* mat_ptr = mat.get();
        const LLViewerTexture* tex_ptr = params.mTexture.get();
        if (mat_ptr && (mat_ptr != last_mat || tex_ptr != last_tex))
        {
            mat->bind(params.mTexture);
            last_mat = mat_ptr;
            last_tex = tex_ptr;
        }

        const bool want_disable_cull = (mat_ptr && mat_ptr->mDoubleSided);
        if (want_disable_cull != cull_disabled)
        {
            if (want_disable_cull)
            {
                glDisable(GL_CULL_FACE);
            }
            else
            {
                glEnable(GL_CULL_FACE);
            }
            cull_disabled = want_disable_cull;
        }

        setup_texture_matrix(params);
        applyModelMatrix(params);
        LLVertexBuffer* vb = params.mVertexBuffer.get();
        if (vb != last_vb)
        {
            last_vb = vb;
            last_vb->setBuffer();
        }

        if (!params.mTextureMatrix)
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
                if (next->mGLTFMaterial.get() != mat_ptr
                    || next->mTexture.get() != tex_ptr
                    || next->mVertexBuffer.get() != vb
                    || next->mModelMatrix != params.mModelMatrix
                    || next->mTextureMatrix != nullptr)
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
            else
            {
                submitMultiDrawIndirect(idx_type, counts, offsets, idx_stride, batch_n);
            }
        }
        else
        {
            vb->drawRange(LLRender::TRIANGLES, params.mStart, params.mEnd, params.mCount, params.mOffset);
            teardown_texture_matrix(params);
        }
    }

    if (cull_disabled)
    {
        glEnable(GL_CULL_FACE);
    }
}

void LLRenderPass::pushUntexturedGLTFBatches(U32 type)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    auto* begin = gPipeline.beginRenderMap(type);
    auto* end = gPipeline.endRenderMap(type);
    if (end - begin > 1)
    {
        std::sort(begin, end, [](const LLDrawInfo* a, const LLDrawInfo* b) {
            const bool da = (a->mGLTFMaterial.notNull() && a->mGLTFMaterial->mDoubleSided);
            const bool db = (b->mGLTFMaterial.notNull() && b->mGLTFMaterial->mDoubleSided);
            if (da != db) return da < db;
            if (a->mVertexBuffer.get() != b->mVertexBuffer.get()) return a->mVertexBuffer.get() < b->mVertexBuffer.get();
            if (a->mModelMatrix != b->mModelMatrix) return a->mModelMatrix < b->mModelMatrix;
            return a->mOffset < b->mOffset;
        });
    }

    constexpr GLsizei MAX_MULTI_DRAW = 64;
    GLsizei counts[MAX_MULTI_DRAW];
    const GLvoid* offsets[MAX_MULTI_DRAW];
    bool cull_disabled = false;
    bool matrices_synced = false;
    LLVertexBuffer* last_vb = nullptr;
    size_t idx_stride = 2;
    GLenum idx_type = GL_UNSIGNED_SHORT;

    for (LLCullResult::drawinfo_iterator i = begin; i != end; )
    {
#if defined(_MSC_VER)
        if (i + 2 < end)
        {
            LLDrawInfo* pf = *(i + 2);
            _mm_prefetch(reinterpret_cast<const char*>(pf), _MM_HINT_T0);
            if (pf)
            {
                _mm_prefetch(reinterpret_cast<const char*>(pf->mVertexBuffer.get()), _MM_HINT_T0);
            }
        }
#endif
        LLDrawInfo* first = *i;
        LLCullResult::increment_iterator(i, end);
        if (!first || !first->mCount || !first->mVertexBuffer)
        {
            continue;
        }

        const bool want_disable_cull = (first->mGLTFMaterial.notNull() && first->mGLTFMaterial->mDoubleSided);
        if (want_disable_cull != cull_disabled)
        {
            if (want_disable_cull) glDisable(GL_CULL_FACE);
            else glEnable(GL_CULL_FACE);
            cull_disabled = want_disable_cull;
        }

        LLVertexBuffer* vb = first->mVertexBuffer.get();
        const LLMatrix4* model_mat = first->mModelMatrix;
        if (!matrices_synced || model_mat != gGLLastMatrix)
        {
            applyModelMatrix(model_mat);
            gGL.syncMatrices();
            matrices_synced = true;
        }
        if (vb != last_vb)
        {
            vb->setBuffer();
            const U32 num_indices = vb->getNumIndices();
            idx_stride = (num_indices > 0 && vb->getIndicesSize() == num_indices * 4) ? 4 : 2;
            idx_type = (idx_stride == 4) ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
            last_vb = vb;
        }

        GLsizei batch_n = 1;
        counts[0] = static_cast<GLsizei>(first->mCount);
        offsets[0] = reinterpret_cast<const GLvoid*>(first->mOffset * idx_stride);
        U32 last_end_idx = first->mOffset + first->mCount;
        U32 min_start = first->mStart;
        U32 max_end = first->mEnd;

        while (i != end && batch_n < MAX_MULTI_DRAW)
        {
            LLDrawInfo* next = *i;
            if (!next || !next->mCount)
            {
                LLCullResult::increment_iterator(i, end);
                continue;
            }
            const bool next_ds = (next->mGLTFMaterial.notNull() && next->mGLTFMaterial->mDoubleSided);
            if (next_ds != want_disable_cull
                || next->mVertexBuffer.get() != vb
                || next->mModelMatrix != model_mat)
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
        else
        {
            submitMultiDrawIndirect(idx_type, counts, offsets, idx_stride, batch_n);
        }
    }

    if (cull_disabled)
    {
        glEnable(GL_CULL_FACE);
    }
}

// static
void LLRenderPass::pushGLTFBatch(LLDrawInfo& params)
{
    auto& mat = params.mGLTFMaterial;

    if (mat.notNull())
    {
        mat->bind(params.mTexture);
    }

    LLGLDisable cull_face(mat.notNull() && mat->mDoubleSided ? GL_CULL_FACE : 0);

    setup_texture_matrix(params);

    applyModelMatrix(params);

    params.mVertexBuffer->setBuffer();
    params.mVertexBuffer->drawRange(LLRender::TRIANGLES, params.mStart, params.mEnd, params.mCount, params.mOffset);

    teardown_texture_matrix(params);
}

// static
void LLRenderPass::pushUntexturedGLTFBatch(LLDrawInfo& params)
{
    auto& mat = params.mGLTFMaterial;

    LLGLDisable cull_face(mat->mDoubleSided ? GL_CULL_FACE : 0);

    applyModelMatrix(params);

    params.mVertexBuffer->setBuffer();
    params.mVertexBuffer->drawRange(LLRender::TRIANGLES, params.mStart, params.mEnd, params.mCount, params.mOffset);
}

void LLRenderPass::pushRiggedGLTFBatches(U32 type, bool textured)
{
    if (textured)
    {
        pushRiggedGLTFBatches(type);
    }
    else
    {
        pushUntexturedRiggedGLTFBatches(type);
    }
}

void LLRenderPass::pushRiggedGLTFBatches(U32 type)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    bool skipLastSkin = false;
    const LLFetchedGLTFMaterial* last_mat = nullptr;
    const LLViewerTexture* last_tex = nullptr;
    LLVertexBuffer* last_vb = nullptr;
    bool cull_disabled = false;

    auto* begin = gPipeline.beginRenderMap(type);
    auto* end = gPipeline.endRenderMap(type);
    if (end - begin > 1)
    {
        std::sort(begin, end, [](const LLDrawInfo* a, const LLDrawInfo* b) {
            if (a->mAvatar != b->mAvatar) return a->mAvatar < b->mAvatar;
            if (a->mSkinInfo != b->mSkinInfo) return a->mSkinInfo < b->mSkinInfo;
            if (a->mGLTFMaterial.get() != b->mGLTFMaterial.get()) return a->mGLTFMaterial.get() < b->mGLTFMaterial.get();
            if (a->mTexture.get() != b->mTexture.get()) return a->mTexture.get() < b->mTexture.get();
            if (a->mVertexBuffer.get() != b->mVertexBuffer.get()) return a->mVertexBuffer.get() < b->mVertexBuffer.get();
            if (a->mModelMatrix != b->mModelMatrix) return a->mModelMatrix < b->mModelMatrix;
            return a->mOffset < b->mOffset;
        });
    }
    for (LLCullResult::drawinfo_iterator i = begin; i != end; )
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWPOOL("pushRiggedGLTFBatch");
        LLDrawInfo& params = **i;
        LLCullResult::increment_iterator(i, end);

        if (!uploadMatrixPalette(params.mAvatar, params.mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
        {
            continue;
        }

        auto& mat = params.mGLTFMaterial;
        const LLFetchedGLTFMaterial* mat_ptr = mat.get();
        const LLViewerTexture* tex_ptr = params.mTexture.get();
        if (mat_ptr && (mat_ptr != last_mat || tex_ptr != last_tex))
        {
            mat->bind(params.mTexture);
            last_mat = mat_ptr;
            last_tex = tex_ptr;
        }

        const bool want_disable_cull = (mat_ptr && mat_ptr->mDoubleSided);
        if (want_disable_cull != cull_disabled)
        {
            if (want_disable_cull) glDisable(GL_CULL_FACE);
            else glEnable(GL_CULL_FACE);
            cull_disabled = want_disable_cull;
        }

        setup_texture_matrix(params);
        applyModelMatrix(params);
        LLVertexBuffer* vb = params.mVertexBuffer.get();
        if (vb != last_vb)
        {
            last_vb = vb;
            last_vb->setBuffer();
        }

        if (!params.mTextureMatrix)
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
                if (next->mAvatar != params.mAvatar
                    || next->mSkinInfo != params.mSkinInfo
                    || next->mGLTFMaterial.get() != mat_ptr
                    || next->mTexture.get() != tex_ptr
                    || next->mVertexBuffer.get() != vb
                    || next->mModelMatrix != params.mModelMatrix
                    || next->mTextureMatrix != nullptr)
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
            else
            {
                submitMultiDrawIndirect(idx_type, counts, offsets, idx_stride, batch_n);
            }
        }
        else
        {
            vb->drawRange(LLRender::TRIANGLES, params.mStart, params.mEnd, params.mCount, params.mOffset);
            teardown_texture_matrix(params);
        }
    }

    if (cull_disabled)
    {
        glEnable(GL_CULL_FACE);
    }
}

void LLRenderPass::pushUntexturedRiggedGLTFBatches(U32 type)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    bool skipLastSkin = false;

    auto* begin = gPipeline.beginRenderMap(type);
    auto* end = gPipeline.endRenderMap(type);
    if (end - begin > 1)
    {
        std::sort(begin, end, [](const LLDrawInfo* a, const LLDrawInfo* b) {
            if (a->mAvatar != b->mAvatar) return a->mAvatar < b->mAvatar;
            if (a->mSkinInfo != b->mSkinInfo) return a->mSkinInfo < b->mSkinInfo;
            const bool da = (a->mGLTFMaterial.notNull() && a->mGLTFMaterial->mDoubleSided);
            const bool db = (b->mGLTFMaterial.notNull() && b->mGLTFMaterial->mDoubleSided);
            if (da != db) return da < db;
            if (a->mVertexBuffer.get() != b->mVertexBuffer.get()) return a->mVertexBuffer.get() < b->mVertexBuffer.get();
            if (a->mModelMatrix != b->mModelMatrix) return a->mModelMatrix < b->mModelMatrix;
            return a->mOffset < b->mOffset;
        });
    }

    constexpr GLsizei MAX_MULTI_DRAW = 64;
    GLsizei counts[MAX_MULTI_DRAW];
    const GLvoid* offsets[MAX_MULTI_DRAW];
    bool cull_disabled = false;
    bool matrices_synced = false;
    LLVertexBuffer* last_vb = nullptr;
    size_t idx_stride = 2;
    GLenum idx_type = GL_UNSIGNED_SHORT;

    for (LLCullResult::drawinfo_iterator i = begin; i != end; )
    {
        LLDrawInfo* first = *i;
        LLCullResult::increment_iterator(i, end);
        if (!first || !first->mCount || !first->mVertexBuffer)
        {
            continue;
        }
        if (!uploadMatrixPalette(first->mAvatar, first->mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
        {
            continue;
        }

        const bool want_disable_cull = (first->mGLTFMaterial.notNull() && first->mGLTFMaterial->mDoubleSided);
        if (want_disable_cull != cull_disabled)
        {
            if (want_disable_cull) glDisable(GL_CULL_FACE);
            else glEnable(GL_CULL_FACE);
            cull_disabled = want_disable_cull;
        }

        LLVertexBuffer* vb = first->mVertexBuffer.get();
        const LLMatrix4* model_mat = first->mModelMatrix;
        if (!matrices_synced || model_mat != gGLLastMatrix)
        {
            applyModelMatrix(model_mat);
            gGL.syncMatrices();
            matrices_synced = true;
        }
        if (vb != last_vb)
        {
            vb->setBuffer();
            const U32 num_indices = vb->getNumIndices();
            idx_stride = (num_indices > 0 && vb->getIndicesSize() == num_indices * 4) ? 4 : 2;
            idx_type = (idx_stride == 4) ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
            last_vb = vb;
        }

        GLsizei batch_n = 1;
        counts[0] = static_cast<GLsizei>(first->mCount);
        offsets[0] = reinterpret_cast<const GLvoid*>(first->mOffset * idx_stride);
        U32 last_end_idx = first->mOffset + first->mCount;
        U32 min_start = first->mStart;
        U32 max_end = first->mEnd;

        while (i != end && batch_n < MAX_MULTI_DRAW)
        {
            LLDrawInfo* next = *i;
            if (!next || !next->mCount)
            {
                LLCullResult::increment_iterator(i, end);
                continue;
            }
            const bool next_ds = (next->mGLTFMaterial.notNull() && next->mGLTFMaterial->mDoubleSided);
            if (next->mAvatar != first->mAvatar
                || next->mSkinInfo != first->mSkinInfo
                || next_ds != want_disable_cull
                || next->mVertexBuffer.get() != vb
                || next->mModelMatrix != model_mat)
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
        else
        {
            submitMultiDrawIndirect(idx_type, counts, offsets, idx_stride, batch_n);
        }
    }

    if (cull_disabled)
    {
        glEnable(GL_CULL_FACE);
    }
}


// static
void LLRenderPass::pushRiggedGLTFBatch(LLDrawInfo& params, const LLVOAvatar*& lastAvatar, U64& lastMeshId, bool& skipLastSkin)
{
    if (uploadMatrixPalette(params.mAvatar, params.mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
    {
        pushGLTFBatch(params);
    }
}

// static
void LLRenderPass::pushUntexturedRiggedGLTFBatch(LLDrawInfo& params, const LLVOAvatar*& lastAvatar, U64& lastMeshId, bool& skipLastSkin)
{
    if (uploadMatrixPalette(params.mAvatar, params.mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
    {
        pushUntexturedGLTFBatch(params);
    }
}