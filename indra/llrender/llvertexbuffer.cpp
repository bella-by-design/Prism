/**
 * @file llvertexbuffer.cpp
 * @brief LLVertexBuffer implementation
 *
 * $LicenseInfo:firstyear=2003&license=viewerlgpl$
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

#include "linden_common.h"

#include "llfasttimer.h"
#include "llapp.h"
#include "llsys.h"
#include "llvertexbuffer.h"
#include "llrendertarget.h"
// #include "llrender.h"
#include "llglheaders.h"
#include "llrender.h"
#include "llvector4a.h"
#include "llshadermgr.h"
#include "llglslshader.h"
#include "llmemory.h"
#include <glm/gtc/type_ptr.hpp>
#include <atomic> // </FS:Beq> Unique layout identities across render threads.

//Next Highest Power Of Two
//helper function, returns first number > v that is a power of 2, or v if v is already a power of 2
U32 nhpo2(U32 v)
{
    U32 r = 1;
    while (r < v) {
        r *= 2;
    }
    return r;
}

//which power of 2 is i?
//assumes i is a power of 2 > 0
U32 wpo2(U32 i)
{
    llassert(i > 0);
    llassert(nhpo2(i) == i);

    U32 r = 0;

    while (i >>= 1) ++r;

    return r;
}

struct CompareMappedRegion
{
    bool operator()(const LLVertexBuffer::MappedRegion& lhs, const LLVertexBuffer::MappedRegion& rhs)
    {
        return lhs.mStart < rhs.mStart;
    }
};

#define ENABLE_GL_WORK_QUEUE 0

#if ENABLE_GL_WORK_QUEUE

#define THREAD_COUNT 1

//============================================================================

// High performance WorkQueue for usage in real-time rendering work
class GLWorkQueue
{
public:
    using Work = std::function<void()>;

    GLWorkQueue();

    void post(const Work& value);

    size_t size();

    bool done();

    // Get the next element from the queue
    Work pop();

    void runOne();

    bool runPending();

    void runUntilClose();

    void close();

    bool isClosed();

    void syncGL();

private:
    std::mutex mMutex;
    std::condition_variable mCondition;
    std::queue<Work> mQueue;
    bool mClosed = false;
};

GLWorkQueue::GLWorkQueue()
{

}

void GLWorkQueue::syncGL()
{
    /*if (mSync)
    {
        std::lock_guard<std::mutex> lock(mMutex);
        glWaitSync(mSync, 0, GL_TIMEOUT_IGNORED);
        mSync = 0;
    }*/
}

size_t GLWorkQueue::size()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_THREAD;
    std::lock_guard<std::mutex> lock(mMutex);
    return mQueue.size();
}

bool GLWorkQueue::done()
{
    return size() == 0 && isClosed();
}

void GLWorkQueue::post(const GLWorkQueue::Work& value)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_THREAD;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mQueue.push(std::move(value));
    }

    mCondition.notify_one();
}

// Get the next element from the queue
GLWorkQueue::Work GLWorkQueue::pop()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_THREAD;
    // Lock the mutex
    {
        std::unique_lock<std::mutex> lock(mMutex);

        // Wait for a new element to become available or for the queue to close
        {
            mCondition.wait(lock, [=] { return !mQueue.empty() || mClosed; });
        }
    }

    Work ret;

    {
        std::lock_guard<std::mutex> lock(mMutex);

        // Get the next element from the queue
        if (mQueue.size() > 0)
        {
            ret = mQueue.front();
            mQueue.pop();
        }
        else
        {
            ret = []() {};
        }
    }

    return ret;
}

void GLWorkQueue::runOne()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_THREAD;
    Work w = pop();
    w();
    //mSync = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
}

void GLWorkQueue::runUntilClose()
{
    while (!isClosed())
    {
        runOne();
    }
}

void GLWorkQueue::close()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_THREAD;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mClosed = true;
    }

    mCondition.notify_all();
}

bool GLWorkQueue::isClosed()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_THREAD;
    std::lock_guard<std::mutex> lock(mMutex);
    return mClosed;
}

#include "llwindow.h"

class LLGLWorkerThread : public LLThread
{
public:
    LLGLWorkerThread(const std::string& name, GLWorkQueue* queue, LLWindow* window)
        : LLThread(name)
    {
        mWindow = window;
        mContext = mWindow->createSharedContext();
        mQueue = queue;
    }

    void run() override
    {
        mWindow->makeContextCurrent(mContext);
        gGL.init(false);
        LL_PROFILER_GPU_CONTEXT_NS("LLGLWorker Context", 18);
        mQueue->runUntilClose();
        gGL.shutdown();
        mWindow->destroySharedContext(mContext);
    }

    GLWorkQueue* mQueue;
    LLWindow* mWindow;
    void* mContext = nullptr;
};


static LLGLWorkerThread* sVBOThread[THREAD_COUNT];
static GLWorkQueue* sQueue = nullptr;

#endif

//============================================================================
// Pool of reusable VertexBuffer state

// batch calls to glGenBuffers
static GLuint gen_buffer()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;

    GLuint ret = 0;
    constexpr U32 pool_size = 4096;

    thread_local static GLuint sNamePool[pool_size];
    thread_local static U32 sIndex = 0;

    if (sIndex == 0)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_VERTEX("gen buffer");
        sIndex = pool_size;
#if !LL_DARWIN
        if (!gGLManager.mIsAMD)
        {
            glGenBuffers(pool_size, sNamePool);
        }
        else
#endif
        { // work around for AMD driver bug
            for (U32 i = 0; i < pool_size; ++i)
            {
                glGenBuffers(1, sNamePool + i);
            }
        }
    }

    ret = sNamePool[--sIndex];
    return ret;
}

static void delete_buffers(S32 count, GLuint* buffers)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    // wait a few frames before actually deleting the buffers to avoid
    // synchronization issues with the GPU
    constexpr U32 BUCKET_COUNT = 4;
    static std::vector<GLuint> sFreeList[BUCKET_COUNT];

    if (gGLManager.mInited)
    {
        if (LLApp::isExiting())
        {
            // wglDeleteContext / context teardown will reclaim all GL buffer objects in one driver call.
            for (U32 i = 0; i < BUCKET_COUNT; ++i)
            {
                sFreeList[i].resize(0);
            }
            return;
        }
        // Move current frame to free list
        U32 idx = LLImageGL::sFrameCount % BUCKET_COUNT;

        for (S32 i = 0; i < count; ++i)
        {
            sFreeList[idx].push_back(buffers[i]);
        }

        // Clear frame -3 (equals +1), this idx will be written over on the next call
        idx = (LLImageGL::sFrameCount + 1) % BUCKET_COUNT;

        if (!sFreeList[idx].empty())
        {
            glDeleteBuffers((GLsizei)sFreeList[idx].size(), sFreeList[idx].data());
            sFreeList[idx].resize(0);
        }
    }
}


#define ANALYZE_VBO_POOL 0

// VBO Pool interface
class LLVBOPool
{
    public:
    virtual ~LLVBOPool() = default;
    virtual void allocate(GLenum type, U32 size, GLuint& name, U8*& data) = 0;
    virtual void free(GLenum type, U32 size, GLuint name, U8* data) = 0;
    virtual U64 getVramBytesUsed() = 0;
};

// VBO Pool for Apple GPUs (as in M1/M2 etc, not Intel macs)
// Effectively disables VBO pooling
class LLAppleVBOPool final: public LLVBOPool
{
public:
    U64 mAllocated = 0;

    U64 getVramBytesUsed() override
    {
        return mAllocated;
    }

    void allocate(GLenum type, U32 size, GLuint& name, U8*& data) override
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        STOP_GLERROR;
        llassert(type == GL_ARRAY_BUFFER || type == GL_ELEMENT_ARRAY_BUFFER);
        llassert(name == 0); // non zero name indicates a gl name that wasn't freed
        llassert(data == nullptr);  // non null data indicates a buffer that wasn't freed
        llassert(size >= 2);  // any buffer size smaller than a single index is nonsensical

        mAllocated += size;

        { //allocate a new buffer
            LL_PROFILE_GPU_ZONE("vbo alloc");
            // ON OS X, we don't allocate a VBO until the last possible moment
            // in unmapBuffer
            data = (U8*) ll_aligned_malloc_16(size);
            STOP_GLERROR;
        }
    }

    void free(GLenum type, U32 size, GLuint name, U8* data) override
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        llassert(type == GL_ARRAY_BUFFER || type == GL_ELEMENT_ARRAY_BUFFER);
        llassert(size >= 2);

        if (data)
        {
            ll_aligned_free_16(data);
        }

        mAllocated -= size;
        STOP_GLERROR;
        if (name)
        {
            delete_buffers(1, &name);
        }
        STOP_GLERROR;
    }
};

// VBO Pool for GPUs that benefit from VBO pooling
class LLDefaultVBOPool final : public LLVBOPool
{
public:
    typedef std::chrono::steady_clock::time_point Time;
    struct Entry
    {
        U8* mData;
        GLuint mGLName;
        Time mAge;
    };

    ~LLDefaultVBOPool() override
    {
        clear();
    }

    typedef std::unordered_map<U32, std::list<Entry>> Pool;

    Pool mVBOPool;
    Pool mIBOPool;

    U32 mTouchCount = 0;

    U64 mDistributed = 0;
    U64 mAllocated = 0;
    U64 mReserved = 0;
    U32 mMisses = 0;
    U32 mHits = 0;

    U64 getVramBytesUsed() override
    {
        return mAllocated + mReserved;
    }

    // increase the size to some common value (e.g. a power of two) to increase hit rate
    void adjustSize(U32& size)
    {
        // size = nhpo2(size);  // (193/303)/580 MB (distributed/allocated)/reserved in VBO Pool. Overhead: 66 percent. Hit rate: 77 percent

        //(245/276)/385 MB (distributed/allocated)/reserved in VBO Pool. Overhead: 57 percent. Hit rate: 69 percent
        //(187/209)/397 MB (distributed/allocated)/reserved in VBO Pool. Overhead: 112 percent. Hit rate: 76 percent
        U32 block_size = llmax(nhpo2(size) / 8, (U32) 16);
        size += block_size - (size % block_size);
    }

    void allocate(GLenum type, U32 size, GLuint& name, U8*& data) override
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        llassert(type == GL_ARRAY_BUFFER || type == GL_ELEMENT_ARRAY_BUFFER);
        llassert(name == 0); // non zero name indicates a gl name that wasn't freed
        llassert(data == nullptr);  // non null data indicates a buffer that wasn't freed
        llassert(size >= 2);  // any buffer size smaller than a single index is nonsensical

        mDistributed += size;
        adjustSize(size);
        mAllocated += size;

        auto& pool = type == GL_ELEMENT_ARRAY_BUFFER ? mIBOPool : mVBOPool;

        Pool::iterator iter = pool.find(size);
        if (iter == pool.end())
        { // cache miss, allocate a new buffer
            LL_PROFILE_ZONE_NAMED_CATEGORY_VERTEX("vbo pool miss");
            LL_PROFILE_GPU_ZONE("vbo alloc");

            mMisses++;
            name = gen_buffer();
            if (type == GL_ELEMENT_ARRAY_BUFFER)
            {
                LLVertexBuffer::bindDefaultVAO();
            }
            glBindBuffer(type, name);
            glBufferData(type, size, nullptr, GL_DYNAMIC_DRAW);
            if (type == GL_ELEMENT_ARRAY_BUFFER)
            {
                LLVertexBuffer::sGLRenderIndices = name;
            }
            else
            {
                LLVertexBuffer::sGLRenderBuffer = name;
            }

            data = (U8*)ll_aligned_malloc_16(size);
        }
        else
        {
            mHits++;
            llassert(mReserved >= size); // assert if accounting gets messed up
            mReserved -= size;

            std::list<Entry>& entries = iter->second;
            Entry& entry = entries.back();
            name = entry.mGLName;
            data = entry.mData;

            entries.pop_back();
            if (entries.empty())
            {
                pool.erase(iter);
            }
        }

        clean();
    }

    void free(GLenum type, U32 size, GLuint name, U8* data) override
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        llassert(type == GL_ARRAY_BUFFER || type == GL_ELEMENT_ARRAY_BUFFER);
        llassert(size >= 2);
        llassert(name != 0);
        llassert(data != nullptr);

        clean();

        llassert(mDistributed >= size);
        mDistributed -= size;
        adjustSize(size);
        llassert(mAllocated >= size);
        mAllocated -= size;
        mReserved += size;

        auto& pool = type == GL_ELEMENT_ARRAY_BUFFER ? mIBOPool : mVBOPool;

        Pool::iterator iter = pool.find(size);

        if (iter == pool.end())
        {
            std::list<Entry> newlist;
            newlist.push_front({ data, name, std::chrono::steady_clock::now() });
            pool[size] = newlist;
        }
        else
        {
            iter->second.push_front({ data, name, std::chrono::steady_clock::now() });
        }

    }

    // clean periodically (clean gets called for every alloc/free)
    void clean()
    {
        mTouchCount++;
        if (mTouchCount < 1024) // clean every 1k touches
        {
            return;
        }
        mTouchCount = 0;

        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;

        std::unordered_map<U32, std::list<Entry>>* pools[] = { &mVBOPool, &mIBOPool };

        using namespace std::chrono_literals;

        Time cutoff = std::chrono::steady_clock::now() - 5s;

        for (auto* pool : pools)
        {
            for (Pool::iterator iter = pool->begin(); iter != pool->end(); )
            {
                auto& entries = iter->second;

                while (!entries.empty() && entries.back().mAge < cutoff)
                {
                    LL_PROFILE_ZONE_NAMED_CATEGORY_VERTEX("vbo cache timeout");
                    auto& entry = entries.back();
                    ll_aligned_free_16(entry.mData);
                    delete_buffers(1, &entry.mGLName);
                    llassert(mReserved >= iter->first);
                    mReserved -= iter->first;
                    entries.pop_back();

                }

                if (entries.empty())
                {
                    iter = pool->erase(iter);
                }
                else
                {
                    ++iter;
                }
            }
        }

#if 0
        LL_INFOS() << llformat("(%d/%d)/%d MB (distributed/allocated)/total in VBO Pool. Overhead: %d percent. Hit rate: %d percent",
            mDistributed / 1000000,
            mAllocated / 1000000,
            (mAllocated + mReserved) / 1000000, // total bytes
            ((mAllocated+mReserved-mDistributed)*100)/llmax(mDistributed, (U64) 1), // overhead percent
            (mHits*100)/llmax(mMisses+mHits, (U32)1)) // hit rate percent
            << LL_ENDL;
#endif
    }

    void clear()
    {
        for (auto& entries : mIBOPool)
        {
            for (auto& entry : entries.second)
            {
                ll_aligned_free_16(entry.mData);
                delete_buffers(1, &entry.mGLName);
            }
        }

        for (auto& entries : mVBOPool)
        {
            for (auto& entry : entries.second)
            {
                ll_aligned_free_16(entry.mData);
                delete_buffers(1, &entry.mGLName);
            }
        }

        mReserved = 0;

        mIBOPool.clear();
        mVBOPool.clear();
    }
};

static LLVBOPool* sVBOPool = nullptr;

void LLVertexBufferData::drawWithMatrix()
{
    if (!mVB)
    {
        llassert(false);
        // Not supposed to happen, check buffer generation
        return;
    }

    if (mTexName)
    {
        gGL.getTexUnit(0)->bindManual(LLTexUnit::TT_TEXTURE, mTexName);
    }
    else
    {
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    }

    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.pushMatrix();
    gGL.loadMatrix(glm::value_ptr(mModelView));
    gGL.matrixMode(LLRender::MM_PROJECTION);
    gGL.pushMatrix();
    gGL.loadMatrix(glm::value_ptr(mProjection));
    gGL.matrixMode(LLRender::MM_TEXTURE0);
    gGL.pushMatrix();
    gGL.loadMatrix(glm::value_ptr(mTexture0));

    mVB->setBuffer();
    mVB->drawArrays(mMode, 0, mCount);

    gGL.popMatrix();
    gGL.matrixMode(LLRender::MM_PROJECTION);
    gGL.popMatrix();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.popMatrix();
}

void LLVertexBufferData::draw()
{
    if (!mVB)
    {
        llassert(false);
        // Not supposed to happen, check buffer generation
        return;
    }

    if (mTexName)
    {
        gGL.getTexUnit(0)->bindManual(LLTexUnit::TT_TEXTURE, mTexName);
    }
    else
    {
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    }

    mVB->setBuffer();
    mVB->drawArrays(mMode, 0, mCount);
}

//============================================================================

//static
U64 LLVertexBuffer::getBytesAllocated()
{
    return sVBOPool ? sVBOPool->getVramBytesUsed() : 0;
}

//============================================================================
//
//static
U32 LLVertexBuffer::sGLRenderBuffer = 0;
U32 LLVertexBuffer::sGLRenderIndices = 0;
U32 LLVertexBuffer::sDefaultVAO = 0;
U32 LLVertexBuffer::sBoundVAO = 0;
U32 LLVertexBuffer::sLastMask = 0;
U32 LLVertexBuffer::sVertexCount = 0;
U32 LLVertexBuffer::sCurrentBoneBaseInstance = 0;

namespace
{
    // Shared SoA Mega-VBO / Mega-IBO Arenas for rigged attachment and static world geometry.
    // Every buffer sub-allocates [baseVertex, baseVertex + nverts) across SoA GPU attribute
    // buffers and [firstIndex, firstIndex + nindices) in a shared U16 index buffer, allowing
    // entire passes to render with 1 bind + baseVertex MDI.
    constexpr U32 kStaticMegaSupportedMask =
        LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_NORMAL |
        LLVertexBuffer::MAP_TEXCOORD0 | LLVertexBuffer::MAP_TEXCOORD1 | LLVertexBuffer::MAP_TEXCOORD2 |
        LLVertexBuffer::MAP_COLOR | LLVertexBuffer::MAP_EMISSIVE |
        LLVertexBuffer::MAP_TANGENT | LLVertexBuffer::MAP_TEXTURE_INDEX;

    constexpr U32 kMegaSupportedMask = kStaticMegaSupportedMask | LLVertexBuffer::MAP_WEIGHT4;

    // Default (8 GB tier) capacities; ensureInit() auto-scales by detected GPU VRAM.
    constexpr U32 kRiggedMegaVertCapacity  = 12582912u; // 12.0M rigged verts (~864 MB across 9 SoA buffers w/ packed 4B normal+tangent)
    constexpr U32 kRiggedMegaIndexCapacity = 62914560u; // 60.0M U16 indices (120 MB)
    constexpr U32 kStaticMegaVertCapacity  = 2097152u;  //  2.0M static verts (~117 MB across 8 SoA buffers w/ packed 4B normal+tangent)
    constexpr U32 kStaticMegaIndexCapacity = 10485760u; // 10.0M U16 indices (20 MB)

    inline void selectMegaArenaTier(bool rigged, U32& outVerts, U32& outIndices)
    {
        const U32 vram_mb = (gGLManager.mVRAM > 0u)
            ? gGLManager.mVRAM
            : (gGLManager.mVRAMDetected > 0 ? static_cast<U32>(gGLManager.mVRAMDetected) : 8192u);
        if (vram_mb >= 11000u)
        {
            outVerts   = rigged ? 14680064u : 3145728u;  // 14M / 3M verts
            outIndices = rigged ? 83886080u : 16777216u; // 80M / 16M indices
        }
        else if (vram_mb >= 7500u)
        {
            outVerts   = rigged ? kRiggedMegaVertCapacity  : kStaticMegaVertCapacity;
            outIndices = rigged ? kRiggedMegaIndexCapacity : kStaticMegaIndexCapacity;
        }
        else if (vram_mb >= 5500u)
        {
            outVerts   = rigged ? 6291456u  : 1572864u;  // 6M / 1.5M verts
            outIndices = rigged ? 37748736u : 8388608u;  // 36M / 8M indices
        }
        else
        {
            outVerts   = rigged ? 3145728u  : 1048576u;  // 3M / 1M verts
            outIndices = rigged ? 18874368u : 5242880u;  // 18M / 5M indices
        }
    }

    struct FreeSpan
    {
        U32 offset;
        U32 count;
    };

    struct PendingFreeSpan
    {
        U32 offset;
        U32 count;
        U32 freeFrame;
    };

#ifndef GL_INT_2_10_10_10_REV
#define GL_INT_2_10_10_10_REV 0x8D9F
#endif

    inline U32 megaAttrStride(U32 loc)
    {
        if (loc == LLVertexBuffer::TYPE_NORMAL || loc == LLVertexBuffer::TYPE_TANGENT)
        {
            return 4u; // GL_INT_2_10_10_10_REV (4x smaller than float4)
        }
        return LLVertexBuffer::sTypeSize[loc];
    }

    inline U32 packSnorm10_10_10_2(F32 x, F32 y, F32 z, F32 w)
    {
        // LLFace::getGeometryVolume transforms normals/tangents by mat_normal = transpose(inverse(scale/bindShape)),
        // which is NOT unit length when prim scale or rigged mBindShapeMatrix has non-unit scale.
        // Normalize before 10-bit SNORM packing so vectors are never clipped to [-1,1] or crushed toward 0.
        const F32 len2 = x * x + y * y + z * z;
        if (len2 > 1e-20f && std::isfinite(len2))
        {
            const F32 inv_len = 1.f / sqrtf(len2);
            x *= inv_len;
            y *= inv_len;
            z *= inv_len;
        }
        else
        {
            x = 0.f;
            y = 0.f;
            z = 0.f;
        }
        auto q10 = [](F32 v) -> U32 {
            F32 c = (v < -1.f) ? -1.f : ((v > 1.f) ? 1.f : v);
            S32 iv = static_cast<S32>(c >= 0.f ? (c * 511.f + 0.5f) : (c * 511.f - 0.5f));
            if (iv < -511) iv = -511;
            else if (iv > 511) iv = 511;
            return static_cast<U32>(iv) & 0x3FFu;
        };
        U32 qw = (w > 0.25f) ? 1u : ((w < -0.25f) ? 3u : 0u);
        return q10(x) | (q10(y) << 10u) | (q10(z) << 20u) | (qw << 30u);
    }

    inline void uploadMegaAttrRange(GLuint buf, U32 loc, S32 base_vert, U32 sub_off, U32 sub_len, const U8* src_ptr)
    {
        if (loc == LLVertexBuffer::TYPE_NORMAL || loc == LLVertexBuffer::TYPE_TANGENT)
        {
            const U32 first_vert = sub_off >> 4u;
            const U32 vert_count = sub_len >> 4u;
            if (vert_count == 0u) return;
            static std::vector<U32> sPackScratch;
            sPackScratch.resize(vert_count);
            const F32* f = reinterpret_cast<const F32*>(src_ptr);
            U32* dst = sPackScratch.data();
            if (loc == LLVertexBuffer::TYPE_NORMAL)
            {
                for (U32 i = 0; i < vert_count; ++i)
                {
                    dst[i] = packSnorm10_10_10_2(f[0], f[1], f[2], 0.f);
                    f += 4;
                }
            }
            else
            {
                for (U32 i = 0; i < vert_count; ++i)
                {
                    dst[i] = packSnorm10_10_10_2(f[0], f[1], f[2], f[3]);
                    f += 4;
                }
            }
            glNamedBufferSubData(
                buf,
                (static_cast<GLintptr>(base_vert) + static_cast<GLintptr>(first_vert)) * 4,
                static_cast<GLsizeiptr>(vert_count) * 4,
                dst);
        }
        else
        {
            const U32 stride = LLVertexBuffer::sTypeSize[loc];
            glNamedBufferSubData(
                buf,
                static_cast<GLintptr>(base_vert) * static_cast<GLintptr>(stride) + static_cast<GLintptr>(sub_off),
                static_cast<GLsizeiptr>(sub_len),
                src_ptr);
        }
    }

    struct MegaArena
    {
        U32 vertCapacity = 0;
        U32 indexCapacity = 0;
        bool hasWeight4 = false;
        const char* label = "";
        bool initialized = false;
        bool failed = false;
        GLuint attrBuf[LLVertexBuffer::TYPE_MAX] = {};
        GLuint indexBuf = 0;
        U32 curFrame = 0;
        U32 usedVerts = 0;
        U32 usedIndices = 0;
        U64 failVerts = 0;
        U64 failIndices = 0;
        std::vector<FreeSpan> freeVerts;
        std::vector<FreeSpan> freeIndices;
        std::vector<PendingFreeSpan> pendingVerts;
        std::vector<PendingFreeSpan> pendingIndices;

        MegaArena(U32 vcap, U32 icap, bool weight4, const char* name)
            : vertCapacity(vcap), indexCapacity(icap), hasWeight4(weight4), label(name)
        {
        }

        bool ensureInit()
        {
            if (initialized) return true;
            if (failed) return false;
            if (gGLManager.mIsApple || !glNamedBufferSubData || !glBufferStorage
                || !glVertexAttribFormat || !glVertexAttribIFormat || !glVertexAttribBinding
                || !glBindVertexBuffer || !glDrawElementsInstancedBaseVertexBaseInstance)
            {
                failed = true;
                return false;
            }

            selectMegaArenaTier(hasWeight4, vertCapacity, indexCapacity);

            static constexpr U32 kStaticAttrLocs[] = {
                LLVertexBuffer::TYPE_VERTEX,
                LLVertexBuffer::TYPE_NORMAL,
                LLVertexBuffer::TYPE_TEXCOORD0,
                LLVertexBuffer::TYPE_TEXCOORD1,
                LLVertexBuffer::TYPE_TEXCOORD2,
                LLVertexBuffer::TYPE_COLOR,
                LLVertexBuffer::TYPE_EMISSIVE,
                LLVertexBuffer::TYPE_TANGENT,
            };

            glGenBuffers(1, &indexBuf);
            if (!indexBuf) { failed = true; return false; }
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indexBuf);
            glBufferStorage(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indexCapacity) * 2, nullptr, GL_DYNAMIC_STORAGE_BIT);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
            LLVertexBuffer::sGLRenderIndices = 0;

            for (U32 loc : kStaticAttrLocs)
            {
                GLuint b = 0;
                glGenBuffers(1, &b);
                if (!b) { cleanup(); failed = true; return false; }
                attrBuf[loc] = b;
                glBindBuffer(GL_ARRAY_BUFFER, b);
                glBufferStorage(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertCapacity) * static_cast<GLsizeiptr>(megaAttrStride(loc)), nullptr, GL_DYNAMIC_STORAGE_BIT);
            }
            if (hasWeight4)
            {
                GLuint b = 0;
                glGenBuffers(1, &b);
                if (!b) { cleanup(); failed = true; return false; }
                attrBuf[LLVertexBuffer::TYPE_WEIGHT4] = b;
                glBindBuffer(GL_ARRAY_BUFFER, b);
                glBufferStorage(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertCapacity) * LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_WEIGHT4], nullptr, GL_DYNAMIC_STORAGE_BIT);
            }
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            LLVertexBuffer::sGLRenderBuffer = 0;

            freeVerts.clear();
            freeVerts.push_back({ 0u, vertCapacity });
            freeIndices.clear();
            freeIndices.push_back({ 0u, indexCapacity });
            pendingVerts.clear();
            pendingIndices.clear();
            initialized = true;
            LL_INFOS("RenderInit") << "Initialized " << label << " Mega-VBO Arena (" << vertCapacity << " verts, " << indexCapacity << " indices)" << LL_ENDL;
            return true;
        }

        static void releaseSpan(std::vector<FreeSpan>& list, U32 off, U32 cnt)
        {
            if (cnt == 0) return;
            auto it = std::lower_bound(list.begin(), list.end(), off, [](const FreeSpan& a, U32 o) { return a.offset < o; });
            if (it != list.begin())
            {
                auto prev = it - 1;
                if (prev->offset + prev->count == off)
                {
                    prev->count += cnt;
                    if (it != list.end() && prev->offset + prev->count == it->offset)
                    {
                        prev->count += it->count;
                        list.erase(it);
                    }
                    return;
                }
            }
            if (it != list.end() && off + cnt == it->offset)
            {
                it->offset = off;
                it->count += cnt;
                return;
            }
            list.insert(it, { off, cnt });
        }

        static bool allocSpan(std::vector<FreeSpan>& list, U32 cnt, U32& out_off)
        {
            // Best-fit span selection minimizes fragmentation when avatars rez/LOD-swap
            size_t best_idx = list.size();
            U32 best_cnt = 0xFFFFFFFFu;
            for (size_t i = 0, n = list.size(); i < n; ++i)
            {
                const U32 c = list[i].count;
                if (c >= cnt && c < best_cnt)
                {
                    best_cnt = c;
                    best_idx = i;
                    if (c == cnt)
                    {
                        break;
                    }
                }
            }
            if (best_idx == list.size())
            {
                return false;
            }
            out_off = list[best_idx].offset;
            if (best_cnt == cnt)
            {
                list.erase(list.begin() + static_cast<ptrdiff_t>(best_idx));
            }
            else
            {
                list[best_idx].offset += cnt;
                list[best_idx].count -= cnt;
            }
            return true;
        }

        bool allocate(U32 nverts, U32 nindices, S32& out_base_vert, U32& out_first_idx)
        {
            if (!ensureInit()) return false;
            U32 v_off = 0, i_off = 0;
            if (!allocSpan(freeVerts, nverts, v_off))
            {
                ++failVerts;
                return false;
            }
            if (!allocSpan(freeIndices, nindices, i_off))
            {
                releaseSpan(freeVerts, v_off, nverts);
                ++failIndices;
                return false;
            }
            usedVerts += nverts;
            usedIndices += nindices;
            out_base_vert = static_cast<S32>(v_off);
            out_first_idx = i_off;
            return true;
        }

        void deferFree(S32 base_vert, U32 nverts, U32 first_idx, U32 nindices)
        {
            if (!initialized) return;
            if (nverts > 0) pendingVerts.push_back({ static_cast<U32>(base_vert), nverts, curFrame });
            if (nindices > 0) pendingIndices.push_back({ first_idx, nindices, curFrame });
        }

        void tick(U32 frame_count)
        {
            curFrame = frame_count;
            if (!initialized) return;
            size_t keep = 0;
            for (size_t i = 0; i < pendingVerts.size(); ++i)
            {
                if ((frame_count - pendingVerts[i].freeFrame) >= 4u)
                {
                    releaseSpan(freeVerts, pendingVerts[i].offset, pendingVerts[i].count);
                    usedVerts = (usedVerts >= pendingVerts[i].count) ? (usedVerts - pendingVerts[i].count) : 0u;
                }
                else
                {
                    pendingVerts[keep++] = pendingVerts[i];
                }
            }
            pendingVerts.resize(keep);

            keep = 0;
            for (size_t i = 0; i < pendingIndices.size(); ++i)
            {
                if ((frame_count - pendingIndices[i].freeFrame) >= 4u)
                {
                    releaseSpan(freeIndices, pendingIndices[i].offset, pendingIndices[i].count);
                    usedIndices = (usedIndices >= pendingIndices[i].count) ? (usedIndices - pendingIndices[i].count) : 0u;
                }
                else
                {
                    pendingIndices[keep++] = pendingIndices[i];
                }
            }
            pendingIndices.resize(keep);
        }

        void cleanup()
        {
            const bool exiting = LLApp::isExiting();
            if (indexBuf)
            {
                if (!exiting)
                {
                    glDeleteBuffers(1, &indexBuf);
                }
                indexBuf = 0;
            }
            for (U32 i = 0; i < LLVertexBuffer::TYPE_MAX; ++i)
            {
                if (attrBuf[i])
                {
                    if (!exiting)
                    {
                        glDeleteBuffers(1, &attrBuf[i]);
                    }
                    attrBuf[i] = 0;
                }
            }
            freeVerts.clear();
            freeIndices.clear();
            pendingVerts.clear();
            pendingIndices.clear();
            usedVerts = 0;
            usedIndices = 0;
            failVerts = 0;
            failIndices = 0;
            initialized = false;
            failed = false;
        }
    };

    MegaArena sRiggedMegaArena(kRiggedMegaVertCapacity, kRiggedMegaIndexCapacity, true, "Rigged");
    MegaArena sStaticMegaArena(kStaticMegaVertCapacity, kStaticMegaIndexCapacity, false, "Static");
    LLVertexBuffer::eMegaArenaKind sBoundMegaArenaKind = LLVertexBuffer::MEGA_NONE;
    U32 sMegaArenaBoundMask = 0u;
    bool sMegaArenaEmissiveBound = false;
    bool sMegaArenaPreSkinnedBound = false;

    // GPU Compute Pre-Skinning state for sRiggedMegaArena (1x per frame -> reused by Shadow/PreZ/GBuf/Alpha)
    GLuint sPreSkinPosBuf = 0;
    GLuint sPreSkinNormBuf = 0;
    GLuint sPreSkinTanBuf = 0;
    GLuint sPreSkinTaskBuf = 0;
    U32    sPreSkinTaskCap = 0;
    GLuint sPreSkinProg = 0;
    GLint  sPreSkinLocNumTasks = -1;
    GLint  sPreSkinLocTotalVerts = -1;
    GLint  sPreSkinLocBatchOffset = -1;
    bool   sPreSkinInited = false;
    bool   sPreSkinFailed = false;
    bool   sRiggedPreSkinActive = false;

    static const char* kPreSkinComputeSrc = R"GLSL(
#version 430 core
layout(local_size_x = 256, local_size_y = 1, local_size_z = 1) in;

layout(std430, binding = 0) readonly buffer AvatarBonePaletteSSBO { vec4 bone_rows[]; };
layout(std430, binding = 1) readonly buffer InPosSSBO    { vec4 in_pos[]; };
layout(std430, binding = 2) readonly buffer InNormSSBO   { uint in_norm[]; };
layout(std430, binding = 3) readonly buffer InTanSSBO    { uint in_tan[]; };
layout(std430, binding = 4) readonly buffer InWeightSSBO { vec4 in_weight[]; };
layout(std430, binding = 5) writeonly buffer OutPosSSBO  { vec4 out_pos[]; };
layout(std430, binding = 6) writeonly buffer OutNormSSBO { uint out_norm[]; };
layout(std430, binding = 7) writeonly buffer OutTanSSBO  { uint out_tan[]; };
// tasks[i] = uvec4(baseVertex, vertCount, boneBaseInstance, vertOffset)
layout(std430, binding = 8) readonly buffer PreSkinTaskSSBO { uvec4 tasks[]; };

uniform uint uNumTasks;
uniform uint uTotalVerts;
uniform uint uBatchVertOffset;

vec3 unpack101010(uint u)
{
    int x = bitfieldExtract(int(u), 0, 10);
    int y = bitfieldExtract(int(u), 10, 10);
    int z = bitfieldExtract(int(u), 20, 10);
    return clamp(vec3(float(x), float(y), float(z)) * (1.0 / 511.0), vec3(-1.0), vec3(1.0));
}

uint pack1010102(vec3 v, uint w_bits)
{
    ivec3 q = ivec3(round(clamp(v, vec3(-1.0), vec3(1.0)) * 511.0));
    return (uint(q.x) & 0x3FFu)
         | ((uint(q.y) & 0x3FFu) << 10u)
         | ((uint(q.z) & 0x3FFu) << 20u)
         | (w_bits & 0xC0000000u);
}

void main()
{
    uint gid = gl_GlobalInvocationID.x + uBatchVertOffset;
    if (gid >= uTotalVerts) return;

    // Binary search task owning gid (tasks[i].w == vertOffset, ascending).
    uint lo = 0u;
    uint hi = uNumTasks;
    while (lo + 1u < hi)
    {
        uint mid = (lo + hi) >> 1u;
        if (tasks[mid].w <= gid) lo = mid;
        else hi = mid;
    }

    uvec4 t = tasks[lo];
    uint local_v = gid - t.w;
    if (local_v >= t.y) return;

    uint v = t.x + local_v;
    uint bone_base = t.z;

    vec4 w4 = in_weight[v];
    vec4 w = fract(w4);
    vec4 idx = clamp(floor(w4), vec4(0.0), vec4(109.0));
    float wsum = w.x + w.y + w.z + w.w;
    w *= (wsum > 1e-6) ? (1.0 / wsum) : 0.25;

    uint b1 = bone_base + uint(idx.x) * 3u;
    uint b2 = bone_base + uint(idx.y) * 3u;
    uint b3 = bone_base + uint(idx.z) * 3u;
    uint b4 = bone_base + uint(idx.w) * 3u;

    vec4 r0 = bone_rows[b1 + 0u] * w.x + bone_rows[b2 + 0u] * w.y + bone_rows[b3 + 0u] * w.z + bone_rows[b4 + 0u] * w.w;
    vec4 r1 = bone_rows[b1 + 1u] * w.x + bone_rows[b2 + 1u] * w.y + bone_rows[b3 + 1u] * w.z + bone_rows[b4 + 1u] * w.w;
    vec4 r2 = bone_rows[b1 + 2u] * w.x + bone_rows[b2 + 2u] * w.y + bone_rows[b3 + 2u] * w.z + bone_rows[b4 + 2u] * w.w;

    vec4 p_in = in_pos[v];
    vec3 p_out = r0.xyz * p_in.x + r1.xyz * p_in.y + r2.xyz * p_in.z + vec3(r0.w, r1.w, r2.w);
    out_pos[v] = vec4(p_out, p_in.w);

    uint n_raw = in_norm[v];
    vec3 n_in = unpack101010(n_raw);
    vec3 n_out = r0.xyz * n_in.x + r1.xyz * n_in.y + r2.xyz * n_in.z;
    float n_len = length(n_out);
    if (n_len > 1e-6) n_out *= (1.0 / n_len);
    out_norm[v] = pack1010102(n_out, n_raw);

    uint t_raw = in_tan[v];
    vec3 t_in = unpack101010(t_raw);
    vec3 t_out = r0.xyz * t_in.x + r1.xyz * t_in.y + r2.xyz * t_in.z;
    float t_len = length(t_out);
    if (t_len > 1e-6) t_out *= (1.0 / t_len);
    out_tan[v] = pack1010102(t_out, t_raw);
}
)GLSL";

    bool ensurePreSkinInit()
    {
        if (sPreSkinInited) return true;
        if (sPreSkinFailed) return false;
        if (!sRiggedMegaArena.initialized || !glDispatchCompute || !glMemoryBarrier
            || !glBindBufferBase || !glBufferStorage || !glNamedBufferSubData)
        {
            sPreSkinFailed = true;
            return false;
        }
        const U32 vram_mb = (gGLManager.mVRAM > 0u)
            ? gGLManager.mVRAM
            : (gGLManager.mVRAMDetected > 0 ? static_cast<U32>(gGLManager.mVRAMDetected) : 8192u);
        if (vram_mb < 5500u)
        {
            sPreSkinFailed = true;
            return false;
        }

        GLuint cs = glCreateShader(GL_COMPUTE_SHADER);
        glShaderSource(cs, 1, &kPreSkinComputeSrc, nullptr);
        glCompileShader(cs);
        GLint ok = 0;
        glGetShaderiv(cs, GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            char log_buf[1024]{};
            glGetShaderInfoLog(cs, sizeof(log_buf), nullptr, log_buf);
            LL_WARNS("RenderInit") << "Compute Pre-Skinning shader compile failed: " << log_buf << LL_ENDL;
            glDeleteShader(cs);
            sPreSkinFailed = true;
            return false;
        }
        sPreSkinProg = glCreateProgram();
        glAttachShader(sPreSkinProg, cs);
        glLinkProgram(sPreSkinProg);
        glDeleteShader(cs);
        glGetProgramiv(sPreSkinProg, GL_LINK_STATUS, &ok);
        if (!ok)
        {
            char log_buf[1024]{};
            glGetProgramInfoLog(sPreSkinProg, sizeof(log_buf), nullptr, log_buf);
            LL_WARNS("RenderInit") << "Compute Pre-Skinning program link failed: " << log_buf << LL_ENDL;
            glDeleteProgram(sPreSkinProg);
            sPreSkinProg = 0;
            sPreSkinFailed = true;
            return false;
        }
        sPreSkinLocNumTasks    = glGetUniformLocation(sPreSkinProg, "uNumTasks");
        sPreSkinLocTotalVerts  = glGetUniformLocation(sPreSkinProg, "uTotalVerts");
        sPreSkinLocBatchOffset = glGetUniformLocation(sPreSkinProg, "uBatchVertOffset");

        const GLsizeiptr vcap = static_cast<GLsizeiptr>(sRiggedMegaArena.vertCapacity);
        glGenBuffers(1, &sPreSkinPosBuf);
        glGenBuffers(1, &sPreSkinNormBuf);
        glGenBuffers(1, &sPreSkinTanBuf);
        glGenBuffers(1, &sPreSkinTaskBuf);
        if (!sPreSkinPosBuf || !sPreSkinNormBuf || !sPreSkinTanBuf || !sPreSkinTaskBuf)
        {
            sPreSkinFailed = true;
            return false;
        }

        glBindBuffer(GL_SHADER_STORAGE_BUFFER, sPreSkinPosBuf);
        glBufferStorage(GL_SHADER_STORAGE_BUFFER, vcap * 16, nullptr, 0);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, sPreSkinNormBuf);
        glBufferStorage(GL_SHADER_STORAGE_BUFFER, vcap * 4, nullptr, 0);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, sPreSkinTanBuf);
        glBufferStorage(GL_SHADER_STORAGE_BUFFER, vcap * 4, nullptr, 0);

        sPreSkinTaskCap = 16384u;
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, sPreSkinTaskBuf);
        glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(sPreSkinTaskCap) * 16, nullptr, GL_STREAM_DRAW);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);

        sPreSkinInited = true;
        LL_INFOS("RenderInit") << "Initialized GPU Compute Pre-Skinning (" << sRiggedMegaArena.vertCapacity
            << " verts, " << ((vcap * 24) >> 20) << " MiB)" << LL_ENDL;
        return true;
    }

    inline MegaArena& getMegaArena(LLVertexBuffer::eMegaArenaKind kind)
    {
        return (kind == LLVertexBuffer::MEGA_STATIC) ? sStaticMegaArena : sRiggedMegaArena;
    }
    bool sAttribFormatReady = false;
    GLsizei sAttribBindingStrides[LLVertexBuffer::TYPE_MAX];

    GLuint sSharedIndirectBO = 0;
    LLVertexBuffer::DrawElementsIndirectCommand* sSharedIndirectMapped = nullptr;
    bool sSharedIndirectPersistent = false;
    size_t sSharedIndirectCursor = 0;
    constexpr size_t kSharedIndirectCapacity = 262144u; // ~5 MB persistent coherent MDI ring (~10+ frames in flight)
    constexpr GLsizeiptr kSharedIndirectBytes = static_cast<GLsizeiptr>(kSharedIndirectCapacity * sizeof(LLVertexBuffer::DrawElementsIndirectCommand));

    GLuint sBindlessDrawSSBO = 0;
    U8* sBindlessDrawMapped = nullptr;
    U32 sBindlessDrawAlign = 256u;
    constexpr size_t kBindlessDrawRingBytes = 16u * 1024u * 1024u; // 16 MB persistent coherent DrawData SSBO ring
    constexpr size_t kBindlessDrawFirstOffset = 64u * sizeof(LLVertexBuffer::RiggedDrawData); // 4096 bytes (64 slots) permanently zeroed for fallback MDI draws
    size_t sBindlessDrawCursor = kBindlessDrawFirstOffset;
    bool sBindlessDrawZeroBound = false;

    bool ensureBindlessDrawSSBO()
    {
        if (sBindlessDrawSSBO != 0)
        {
            return sBindlessDrawMapped != nullptr;
        }
        if (!gGLManager.mHasRiggedSSBO || !gGLManager.mHasBindlessTexture || !glBufferStorage || !glMapBufferRange || !glBindBufferRange)
        {
            return false;
        }
        GLint align = 256;
        glGetIntegerv(GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT, &align);
        sBindlessDrawAlign = (align > 64) ? static_cast<U32>(align) : 64u;
        if (sBindlessDrawAlign < 256u)
        {
            sBindlessDrawAlign = 256u;
        }
        glGenBuffers(1, &sBindlessDrawSSBO);
        if (!sBindlessDrawSSBO)
        {
            return false;
        }
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, sBindlessDrawSSBO);
        const GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
        glBufferStorage(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(kBindlessDrawRingBytes), nullptr, flags);
        sBindlessDrawMapped = static_cast<U8*>(glMapBufferRange(GL_SHADER_STORAGE_BUFFER, 0, static_cast<GLsizeiptr>(kBindlessDrawRingBytes), flags));
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
        if (!sBindlessDrawMapped)
        {
            glDeleteBuffers(1, &sBindlessDrawSSBO);
            sBindlessDrawSSBO = 0;
            return false;
        }
        memset(sBindlessDrawMapped, 0, kBindlessDrawFirstOffset);
        sBindlessDrawCursor = kBindlessDrawFirstOffset;
        glBindBufferRange(GL_SHADER_STORAGE_BUFFER, 1, sBindlessDrawSSBO, 0, static_cast<GLsizeiptr>(kBindlessDrawFirstOffset));
        sBindlessDrawZeroBound = true;
        return true;
    }

    std::atomic<U64> sNextAttributeLayoutID{0};
    // Each rendering thread owns its VAO. New-VAO setup and unbind invalidate
    // this cache; binding a buffer for allocation/uploads must not update it.
    thread_local U64 sConfiguredAttributeLayoutID = 0;
    thread_local U32 sConfiguredAttributeBuffer = 0;
    thread_local U32 sConfiguredAttributeMask = 0;
    thread_local bool sPackedNormalTangentFormat = false;

    U64 nextAttributeLayoutID()
    {
        const U64 id = sNextAttributeLayoutID.fetch_add(1, std::memory_order_relaxed) + 1;
        llassert_always(id != 0);
        return id;
    }

    void ensureAttribFormatReady()
    {
        if (sAttribFormatReady) return;
        glVertexAttribFormat(LLVertexBuffer::TYPE_VERTEX,        3, GL_FLOAT,         GL_FALSE, 0);
        glVertexAttribFormat(LLVertexBuffer::TYPE_NORMAL,        3, GL_FLOAT,         GL_FALSE, 0);
        glVertexAttribFormat(LLVertexBuffer::TYPE_TEXCOORD0,     2, GL_FLOAT,         GL_FALSE, 0);
        glVertexAttribFormat(LLVertexBuffer::TYPE_TEXCOORD1,     2, GL_FLOAT,         GL_FALSE, 0);
        glVertexAttribFormat(LLVertexBuffer::TYPE_TEXCOORD2,     2, GL_FLOAT,         GL_FALSE, 0);
        glVertexAttribFormat(LLVertexBuffer::TYPE_TEXCOORD3,     2, GL_FLOAT,         GL_FALSE, 0);
        glVertexAttribFormat(LLVertexBuffer::TYPE_COLOR,         4, GL_UNSIGNED_BYTE, GL_TRUE,  0);
        glVertexAttribFormat(LLVertexBuffer::TYPE_EMISSIVE,      4, GL_UNSIGNED_BYTE, GL_TRUE,  0);
        glVertexAttribFormat(LLVertexBuffer::TYPE_TANGENT,       4, GL_FLOAT,         GL_FALSE, 0);
        glVertexAttribFormat(LLVertexBuffer::TYPE_WEIGHT,        1, GL_FLOAT,         GL_FALSE, 0);
        glVertexAttribFormat(LLVertexBuffer::TYPE_WEIGHT4,       4, GL_FLOAT,         GL_FALSE, 0);
        glVertexAttribFormat(LLVertexBuffer::TYPE_CLOTHWEIGHT,   4, GL_FLOAT,         GL_TRUE,  0);
        glVertexAttribIFormat(LLVertexBuffer::TYPE_JOINT,        4, GL_UNSIGNED_SHORT,          0);
        glVertexAttribIFormat(LLVertexBuffer::TYPE_TEXTURE_INDEX,1, GL_UNSIGNED_INT,            0);

        for (GLuint i = 0; i < LLVertexBuffer::TYPE_MAX; ++i)
        {
            glVertexAttribBinding(i, i);
            sAttribBindingStrides[i] = static_cast<GLsizei>(LLVertexBuffer::sTypeSize[i]);
        }
        sAttribBindingStrides[LLVertexBuffer::TYPE_TEXTURE_INDEX] = static_cast<GLsizei>(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]);
        sPackedNormalTangentFormat = false;
        sAttribFormatReady = true;
    }
}

bool LLVertexBuffer::isMegaArenaActive()
{
    return sRiggedMegaArena.initialized;
}

bool LLVertexBuffer::isStaticMegaArenaActive()
{
    return sStaticMegaArena.initialized;
}

bool LLVertexBuffer::isRiggedPreSkinSupported()
{
    return sRiggedMegaArena.initialized && !sPreSkinFailed && glDispatchCompute != nullptr;
}

bool LLVertexBuffer::isRiggedPreSkinActive()
{
    return sRiggedPreSkinActive && sPreSkinInited;
}

void LLVertexBuffer::setRiggedPreSkinActive(bool active)
{
    const bool next = active && sPreSkinInited;
    if (sRiggedPreSkinActive != next)
    {
        sRiggedPreSkinActive = next;
        if (sBoundMegaArenaKind == MEGA_RIGGED)
        {
            sMegaArenaBoundMask = 0u;
            sMegaArenaPreSkinnedBound = false;
        }
    }
}

bool LLVertexBuffer::dispatchRiggedPreSkinning(const PreSkinTask* tasks, U32 num_tasks, U32 total_verts)
{
    if (!tasks || num_tasks == 0u || total_verts == 0u)
    {
        setRiggedPreSkinActive(false);
        return false;
    }
    if (!ensurePreSkinInit())
    {
        setRiggedPreSkinActive(false);
        return false;
    }

    if (num_tasks > sPreSkinTaskCap)
    {
        sPreSkinTaskCap = llmax(num_tasks, sPreSkinTaskCap * 2u);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, sPreSkinTaskBuf);
        glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(sPreSkinTaskCap) * 16, nullptr, GL_STREAM_DRAW);
    }
    else
    {
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, sPreSkinTaskBuf);
    }
    glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, static_cast<GLsizeiptr>(num_tasks) * 16, tasks);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);

    glUseProgram(sPreSkinProg);
    LLGLSLShader::sCurBoundShader = 0;
    LLGLSLShader::sCurBoundShaderPtr = nullptr;

    glUniform1ui(sPreSkinLocNumTasks, num_tasks);
    glUniform1ui(sPreSkinLocTotalVerts, total_verts);

    // Binding 0 (AvatarBonePaletteSSBO) is already bound by LLVOAvatar::bindBoneSSBO().
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, sRiggedMegaArena.attrBuf[TYPE_VERTEX]);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, sRiggedMegaArena.attrBuf[TYPE_NORMAL]);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, sRiggedMegaArena.attrBuf[TYPE_TANGENT]);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, sRiggedMegaArena.attrBuf[TYPE_WEIGHT4]);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, sPreSkinPosBuf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, sPreSkinNormBuf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, sPreSkinTanBuf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 8, sPreSkinTaskBuf);

    // Chunk dispatches to <= 65535 workgroups (16.77M verts/batch) to stay within GL_MAX_COMPUTE_WORK_GROUP_COUNT.
    constexpr U32 kMaxGroupsPerBatch = 65535u;
    constexpr U32 kMaxVertsPerBatch = kMaxGroupsPerBatch * 256u;
    for (U32 offset = 0u; offset < total_verts; offset += kMaxVertsPerBatch)
    {
        const U32 remain = total_verts - offset;
        const U32 batch_verts = (remain < kMaxVertsPerBatch) ? remain : kMaxVertsPerBatch;
        const U32 groups = (batch_verts + 255u) >> 8u;
        glUniform1ui(sPreSkinLocBatchOffset, offset);
        glDispatchCompute(groups, 1u, 1u);
    }

    glMemoryBarrier(GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT);
    glUseProgram(0);
    sBindlessDrawZeroBound = false;
    resetBindlessDrawData();
    setRiggedPreSkinActive(true);
    return true;
}

void LLVertexBuffer::getMegaArenaStats(eMegaArenaKind kind, U32& usedVerts, U32& capVerts, U32& usedIndices, U32& capIndices, U64& failVerts, U64& failIndices)
{
    if (kind == MEGA_NONE)
    {
        usedVerts = capVerts = usedIndices = capIndices = 0u;
        failVerts = failIndices = 0ull;
        return;
    }
    const MegaArena& a = getMegaArena(kind);
    usedVerts = a.usedVerts;
    capVerts = a.vertCapacity;
    usedIndices = a.usedIndices;
    capIndices = a.indexCapacity;
    failVerts = a.failVerts;
    failIndices = a.failIndices;
}

void LLVertexBuffer::tickMegaArena(U32 frame_count)
{
    sRiggedMegaArena.tick(frame_count);
    sStaticMegaArena.tick(frame_count);
}

void LLVertexBuffer::cleanupMegaArena()
{
    sBoundMegaArenaKind = MEGA_NONE;
    sMegaArenaBoundMask = 0u;
    sMegaArenaEmissiveBound = false;
    sMegaArenaPreSkinnedBound = false;
    sRiggedPreSkinActive = false;
    if (!LLApp::isExiting())
    {
        if (sPreSkinPosBuf)  { glDeleteBuffers(1, &sPreSkinPosBuf); }
        if (sPreSkinNormBuf) { glDeleteBuffers(1, &sPreSkinNormBuf); }
        if (sPreSkinTanBuf)  { glDeleteBuffers(1, &sPreSkinTanBuf); }
        if (sPreSkinTaskBuf) { glDeleteBuffers(1, &sPreSkinTaskBuf); }
        if (sPreSkinProg)    { glDeleteProgram(sPreSkinProg); }
    }
    sPreSkinPosBuf = sPreSkinNormBuf = sPreSkinTanBuf = sPreSkinTaskBuf = 0;
    sPreSkinProg = 0;
    sPreSkinTaskCap = 0;
    sPreSkinInited = false;
    sPreSkinFailed = false;
    sRiggedMegaArena.cleanup();
    sStaticMegaArena.cleanup();
    if (sSharedIndirectBO)
    {
        if (sSharedIndirectMapped)
        {
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, sSharedIndirectBO);
            glUnmapBuffer(GL_DRAW_INDIRECT_BUFFER);
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
            sSharedIndirectMapped = nullptr;
        }
        glDeleteBuffers(1, &sSharedIndirectBO);
        sSharedIndirectBO = 0;
    }
    sSharedIndirectPersistent = false;
    sSharedIndirectCursor = 0;
    if (sBindlessDrawSSBO)
    {
        if (sBindlessDrawMapped)
        {
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, sBindlessDrawSSBO);
            glUnmapBuffer(GL_SHADER_STORAGE_BUFFER);
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
            sBindlessDrawMapped = nullptr;
        }
        glDeleteBuffers(1, &sBindlessDrawSSBO);
        sBindlessDrawSSBO = 0;
    }
    sBindlessDrawCursor = kBindlessDrawFirstOffset;
    sBindlessDrawZeroBound = false;
}

void LLVertexBuffer::resetBindlessDrawData()
{
    if (!gGLManager.mHasRiggedSSBO || !gGLManager.mHasBindlessTexture)
    {
        return;
    }
    if (!sBindlessDrawZeroBound && ensureBindlessDrawSSBO())
    {
        glBindBufferRange(GL_SHADER_STORAGE_BUFFER, 1, sBindlessDrawSSBO, 0, static_cast<GLsizeiptr>(kBindlessDrawFirstOffset));
        sBindlessDrawZeroBound = true;
    }
}

void LLVertexBuffer::submitBindlessMultiDrawIndirect(
    U32 mode,
    U32 idx_type,
    const DrawElementsIndirectCommand* cmds,
    const RiggedDrawData* draw_data,
    U32 count)
{
    if (!cmds || !draw_data || count == 0 || !ensureBindlessDrawSSBO())
    {
        return;
    }

    const size_t max_chunk_cmds = llmin((kBindlessDrawRingBytes - kBindlessDrawFirstOffset) / sizeof(RiggedDrawData), kSharedIndirectCapacity);
    U32 submitted = 0;
    while (submitted < count)
    {
        const U32 chunk = llmin(count - submitted, static_cast<U32>(max_chunk_cmds));
        const size_t raw_bytes = static_cast<size_t>(chunk) * sizeof(RiggedDrawData);
        const size_t aligned_bytes = (raw_bytes + sBindlessDrawAlign - 1u) & ~(static_cast<size_t>(sBindlessDrawAlign) - 1u);
        if (sBindlessDrawCursor + aligned_bytes > kBindlessDrawRingBytes)
        {
            sBindlessDrawCursor = kBindlessDrawFirstOffset;
        }
        const size_t byte_off = sBindlessDrawCursor;
        memcpy(sBindlessDrawMapped + byte_off, draw_data + submitted, raw_bytes);
        sBindlessDrawCursor += aligned_bytes;

        glBindBufferRange(GL_SHADER_STORAGE_BUFFER, 1, sBindlessDrawSSBO,
            static_cast<GLintptr>(byte_off), static_cast<GLsizeiptr>(raw_bytes));
        sBindlessDrawZeroBound = false;

        submitMultiDrawIndirect(mode, idx_type, cmds + submitted, chunk);
        submitted += chunk;
    }
}

void LLVertexBuffer::submitMultiDrawIndirect(U32 mode, U32 idx_type, const DrawElementsIndirectCommand* cmds, U32 count)
{
    if (!cmds || count == 0)
    {
        return;
    }

    if (glMultiDrawElementsIndirect)
    {
        if (sSharedIndirectBO == 0)
        {
            glGenBuffers(1, &sSharedIndirectBO);
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, sSharedIndirectBO);
            if (glBufferStorage && glMapBufferRange)
            {
                const GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
                glBufferStorage(GL_DRAW_INDIRECT_BUFFER, kSharedIndirectBytes, nullptr, flags);
                sSharedIndirectMapped = static_cast<DrawElementsIndirectCommand*>(
                    glMapBufferRange(GL_DRAW_INDIRECT_BUFFER, 0, kSharedIndirectBytes, flags));
                sSharedIndirectPersistent = (sSharedIndirectMapped != nullptr);
            }
            if (!sSharedIndirectPersistent)
            {
                glBufferData(GL_DRAW_INDIRECT_BUFFER, kSharedIndirectBytes, nullptr, GL_STREAM_DRAW);
            }
            sSharedIndirectCursor = 0;
        }
        else
        {
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, sSharedIndirectBO);
        }

        const GLenum gl_mode = sGLMode[mode];
        U32 submitted = 0;
        while (submitted < count)
        {
            const U32 chunk = llmin(count - submitted, static_cast<U32>(kSharedIndirectCapacity));
            if (sSharedIndirectCursor + chunk > kSharedIndirectCapacity)
            {
                if (!sSharedIndirectPersistent)
                {
                    glBufferData(GL_DRAW_INDIRECT_BUFFER, kSharedIndirectBytes, nullptr, GL_STREAM_DRAW);
                }
                sSharedIndirectCursor = 0;
            }
            const GLintptr byte_off = static_cast<GLintptr>(sSharedIndirectCursor * sizeof(DrawElementsIndirectCommand));
            const size_t copy_bytes = static_cast<size_t>(chunk) * sizeof(DrawElementsIndirectCommand);
            if (sSharedIndirectPersistent)
            {
                memcpy(sSharedIndirectMapped + sSharedIndirectCursor, cmds + submitted, copy_bytes);
            }
            else
            {
                glBufferSubData(GL_DRAW_INDIRECT_BUFFER, byte_off, static_cast<GLsizeiptr>(copy_bytes), cmds + submitted);
            }
            glMultiDrawElementsIndirect(gl_mode, idx_type, reinterpret_cast<const void*>(byte_off), static_cast<GLsizei>(chunk), 0);
            sSharedIndirectCursor += chunk;
            submitted += chunk;
        }
        return;
    }

    const GLenum gl_mode = sGLMode[mode];
    const size_t idx_stride = (idx_type == GL_UNSIGNED_INT) ? 4u : 2u;
    if (glDrawElementsInstancedBaseVertexBaseInstance)
    {
        for (U32 k = 0; k < count; ++k)
        {
            const DrawElementsIndirectCommand& c = cmds[k];
            glDrawElementsInstancedBaseVertexBaseInstance(
                gl_mode,
                static_cast<GLsizei>(c.count),
                idx_type,
                reinterpret_cast<const GLvoid*>(static_cast<size_t>(c.firstIndex) * idx_stride),
                static_cast<GLsizei>(c.instanceCount),
                c.baseVertex,
                c.baseInstance);
        }
    }
    else
    {
        for (U32 k = 0; k < count; ++k)
        {
            const DrawElementsIndirectCommand& c = cmds[k];
            glDrawElements(gl_mode, static_cast<GLsizei>(c.count), idx_type,
                reinterpret_cast<const GLvoid*>(static_cast<size_t>(c.firstIndex) * idx_stride));
        }
    }
}

void LLVertexBuffer::bindMegaArenaForDraw(U32 data_mask, eMegaArenaKind kind)
{
    if (kind == MEGA_NONE) return;
    MegaArena& arena = getMegaArena(kind);
    if (!arena.initialized) return;
    LLRenderTarget::ensureBackbufferBound();
    bindDefaultVAO();
    ensureAttribFormatReady();
    if (!sPackedNormalTangentFormat)
    {
        glVertexAttribFormat(LLVertexBuffer::TYPE_NORMAL,  4, GL_INT_2_10_10_10_REV, GL_TRUE, 0);
        glVertexAttribFormat(LLVertexBuffer::TYPE_TANGENT, 4, GL_INT_2_10_10_10_REV, GL_TRUE, 0);
        sPackedNormalTangentFormat = true;
    }

    U32 mask = data_mask & ((1u << TYPE_MAX) - 1u);
    const bool want_emissive = (mask & MAP_EMISSIVE) != 0u;
    if (want_emissive)
    {
        mask |= MAP_COLOR;
    }

    const bool use_preskinned = (kind == MEGA_RIGGED) && sRiggedPreSkinActive && sPreSkinInited;

    if (sBoundMegaArenaKind != kind || sMegaArenaPreSkinnedBound != use_preskinned)
    {
        sMegaArenaBoundMask = 0u;
        sMegaArenaEmissiveBound = false;
        sMegaArenaPreSkinnedBound = use_preskinned;
    }

    const bool mask_ok = (sBoundMegaArenaKind == kind)
        && (sMegaArenaBoundMask != 0u)
        && ((sMegaArenaBoundMask & mask) == mask)
        && (sMegaArenaEmissiveBound == want_emissive)
        && (sMegaArenaPreSkinnedBound == use_preskinned)
        && (sGLRenderIndices == arena.indexBuf);
    if (mask_ok)
    {
        return;
    }

    U32 to_bind = mask;
    if (sMegaArenaBoundMask != 0u)
    {
        to_bind = mask & ~sMegaArenaBoundMask;
        if (sMegaArenaEmissiveBound != want_emissive)
        {
            to_bind |= MAP_COLOR;
        }
    }

    while (to_bind)
    {
        unsigned long loc = 0;
#ifdef _MSC_VER
        _BitScanForward(&loc, to_bind);
#else
        loc = static_cast<unsigned long>(__builtin_ctz(to_bind));
#endif
        to_bind &= (to_bind - 1u);
        if (loc == TYPE_COLOR && want_emissive)
        {
            glBindVertexBuffer(TYPE_COLOR, arena.attrBuf[TYPE_EMISSIVE], 0, sAttribBindingStrides[TYPE_EMISSIVE]);
        }
        else if (loc == TYPE_TEXTURE_INDEX)
        {
            const GLuint pos_buf = use_preskinned ? sPreSkinPosBuf : arena.attrBuf[TYPE_VERTEX];
            glBindVertexBuffer(TYPE_TEXTURE_INDEX, pos_buf, 12, sAttribBindingStrides[TYPE_VERTEX]);
        }
        else if (use_preskinned && loc == TYPE_VERTEX)
        {
            glBindVertexBuffer(TYPE_VERTEX, sPreSkinPosBuf, 0, static_cast<GLsizei>(megaAttrStride(TYPE_VERTEX)));
        }
        else if (use_preskinned && loc == TYPE_NORMAL)
        {
            glBindVertexBuffer(TYPE_NORMAL, sPreSkinNormBuf, 0, static_cast<GLsizei>(megaAttrStride(TYPE_NORMAL)));
        }
        else if (use_preskinned && loc == TYPE_TANGENT)
        {
            glBindVertexBuffer(TYPE_TANGENT, sPreSkinTanBuf, 0, static_cast<GLsizei>(megaAttrStride(TYPE_TANGENT)));
        }
        else if (arena.attrBuf[loc])
        {
            glBindVertexBuffer(loc, arena.attrBuf[loc], 0, static_cast<GLsizei>(megaAttrStride(loc)));
        }
    }

    if (sGLRenderIndices != arena.indexBuf)
    {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, arena.indexBuf);
        sGLRenderIndices = arena.indexBuf;
    }

    sBoundMegaArenaKind = kind;
    sMegaArenaBoundMask |= mask;
    sMegaArenaEmissiveBound = want_emissive;
    sConfiguredAttributeLayoutID = 0;
    sConfiguredAttributeBuffer = 0;
    sConfiguredAttributeMask = 0;
}

// </FS:Beq>


//NOTE: each component must be AT LEAST 4 bytes in size to avoid a performance penalty on AMD hardware
const U32 LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_MAX] =
{
    sizeof(LLVector4), // TYPE_VERTEX,
    sizeof(LLVector4), // TYPE_NORMAL,
    sizeof(LLVector2), // TYPE_TEXCOORD0,
    sizeof(LLVector2), // TYPE_TEXCOORD1,
    sizeof(LLVector2), // TYPE_TEXCOORD2,
    sizeof(LLVector2), // TYPE_TEXCOORD3,
    sizeof(LLColor4U), // TYPE_COLOR,
    sizeof(LLColor4U), // TYPE_EMISSIVE, only alpha is used currently
    sizeof(LLVector4), // TYPE_TANGENT,
    sizeof(F32),       // TYPE_WEIGHT,
    sizeof(LLVector4), // TYPE_WEIGHT4,
    sizeof(LLVector4), // TYPE_CLOTHWEIGHT,
    sizeof(U64),       // TYPE_JOINT,
    sizeof(LLVector4), // TYPE_TEXTURE_INDEX (actually exists as position.w), no extra data, but stride is 16 bytes
};

static const std::string vb_type_name[] =
{
    "TYPE_VERTEX",
    "TYPE_NORMAL",
    "TYPE_TEXCOORD0",
    "TYPE_TEXCOORD1",
    "TYPE_TEXCOORD2",
    "TYPE_TEXCOORD3",
    "TYPE_COLOR",
    "TYPE_EMISSIVE",
    "TYPE_TANGENT",
    "TYPE_WEIGHT",
    "TYPE_WEIGHT4",
    "TYPE_CLOTHWEIGHT",
    "TYPE_JOINT"
    "TYPE_TEXTURE_INDEX",
    "TYPE_MAX",
    "TYPE_INDEX",
};

const U32 LLVertexBuffer::sGLMode[LLRender::NUM_MODES] =
{
    GL_TRIANGLES,
    GL_TRIANGLE_STRIP,
    GL_TRIANGLE_FAN,
    GL_POINTS,
    GL_LINES,
    GL_LINE_STRIP,
    GL_LINE_LOOP,
};

//static
void LLVertexBuffer::setupClientArrays(U32 data_mask)
{
    if (sLastMask != data_mask)
    {
        bindDefaultVAO();
        for (U32 i = 0; i < TYPE_MAX; ++i)
        {
            S32 loc = i;

            U32 mask = 1 << i;

            if (sLastMask & (1 << i))
            { //was enabled
                if (!(data_mask & mask))
                { //needs to be disabled
                    glDisableVertexAttribArray(loc);
                }
            }
            else
            {   //was disabled
                if (data_mask & mask)
                { //needs to be enabled
                    glEnableVertexAttribArray(loc);
                }
            }
        }
    }

    sLastMask = data_mask;
}

//static
void LLVertexBuffer::drawArrays(U32 mode, const std::vector<LLVector3>& pos)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    gGL.begin(mode);
    for (auto& v : pos)
    {
        gGL.vertex3fv(v.mV);
    }
    gGL.end();
    gGL.flush();
}

//static
void LLVertexBuffer::drawElements(U32 mode, const LLVector4a* pos, const LLVector2* tc, U32 num_indices, const U16* indicesp)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    llassert(LLGLSLShader::sCurBoundShaderPtr != NULL);

    // <FS:Beq> FIRE-29679 trap empty calls that cause crashes when rezzing in OpenSim.
    if(pos == nullptr || indicesp == nullptr )
    {
        LL_WARNS() << "Called drawElements with null pos or null indices" << LL_ENDL;
        return;
    }
    // </FS:Beq>

    // <FS:Ansariel> Crash fix due to invalid calls to drawElements by Drake Arconis
    if (num_indices == 0)
    {
        LL_WARNS() << "Called drawElements with 0 indices" << LL_ENDL;
        return;
    }
    // </FS:Ansariel>

    STOP_GLERROR;

    gGL.syncMatrices();

    unbind();

    gGL.begin(mode);

    if (tc != nullptr)
    {
        for (U32 i = 0; i < num_indices; ++i)
        {
            U16 idx = indicesp[i];
            gGL.texCoord2fv(tc[idx].mV);
            gGL.vertex3fv(pos[idx].getF32ptr());
        }
    }
    else
    {
        for (U32 i = 0; i < num_indices; ++i)
        {
            U16 idx = indicesp[i];
            gGL.vertex3fv(pos[idx].getF32ptr());
        }
    }
    gGL.end();
    gGL.flush();
}

bool LLVertexBuffer::validateRange(U32 start, U32 end, U32 count, U32 indices_offset) const
{
    if (!gDebugGL)
    {
        return true;
    }

    llassert(start < mNumVerts);
    llassert(end < mNumVerts);

    if (start >= mNumVerts ||
        end >= mNumVerts)
    {
        LL_ERRS() << "Bad vertex buffer draw range: [" << start << ", " << end << "] vs " << mNumVerts << LL_ENDL;
    }

    if (indices_offset >= mNumIndices ||
        indices_offset + count > mNumIndices)
    {
        LL_ERRS() << "Bad index buffer draw range: [" << indices_offset << ", " << indices_offset+count << "]" << LL_ENDL;
    }

    {
#if 0  // not a reliable test for VBOs that are not backed by a CPU buffer
        U16* idx = (U16*) mMappedIndexData+indices_offset;
        for (U32 i = 0; i < count; ++i)
        {
            llassert(idx[i] >= start);
            llassert(idx[i] <= end);

            if (idx[i] < start || idx[i] > end)
            {
                LL_ERRS() << "Index out of range: " << idx[i] << " not in [" << start << ", " << end << "]" << LL_ENDL;
            }
        }

        LLVector4a* v = (LLVector4a*)mMappedData;

        for (U32 i = start; i <= end; ++i)
        {
            if (!v[i].isFinite3())
            {
                LL_ERRS() << "Non-finite vertex position data detected." << LL_ENDL;
            }
        }

        LLGLSLShader* shader = LLGLSLShader::sCurBoundShaderPtr;

        if (shader && shader->mFeatures.mIndexedTextureChannels > 1)
        {
            LLVector4a* v = (LLVector4a*) mMappedData;

            for (U32 i = start; i < end; i++)
            {
                U32 idx = (U32) (v[i][3]+0.25f);
                if (idx >= (U32)shader->mFeatures.mIndexedTextureChannels)
                {
                    LL_ERRS() << "Bad texture index found in vertex data stream." << LL_ENDL;
                }
            }
        }
#endif
    }

    return true;
}

#if LL_PROFILER_ENABLE_RENDER_DOC
void LLVertexBuffer::setLabel(const char* label) {
    LL_LABEL_OBJECT_GL(GL_BUFFER, mGLBuffer, strlen(label), label);
}
#endif

void LLVertexBuffer::clone(LLVertexBuffer& target) const
{
    // <FS:Beq> A same-sized clone can still change attribute offsets.
    const bool layout_changed = target.mTypeMask != mTypeMask;
    // </FS:Beq>
    target.mTypeMask = mTypeMask;
    target.mIndicesType = mIndicesType;
    target.mIndicesStride = mIndicesStride;
    // <FS:Beq> Recalculate offsets even when the allocation size stays the same.
    // if (target.getNumVerts() != getNumVerts() ||
    //     target.getNumIndices() != getNumIndices())
    if (layout_changed)
    {
        target.mAttributeLayoutID = nextAttributeLayoutID();
    }
    if (layout_changed || target.getNumVerts() != getNumVerts() ||
        target.getNumIndices() != getNumIndices())
    // </FS:Beq>
    {
        target.allocateBuffer(getNumVerts(), getNumIndices());
    }
}

void LLVertexBuffer::drawRange(U32 mode, U32 start, U32 end, U32 count, U32 indices_offset) const
{
    llassert(validateRange(start, end, count, indices_offset));
    llassert(mMegaArenaKind != MEGA_NONE || mGLBuffer == sConfiguredAttributeBuffer || mGLBuffer == sGLRenderBuffer);
    llassert(mMegaArenaKind != MEGA_NONE || mGLIndices == sGLRenderIndices);
    gGL.syncMatrices();
    STOP_GLERROR;
    const bool use_ssbo_bi = gGLManager.mHasRiggedSSBO
        && LLGLSLShader::sCurBoundShaderPtr
        && ((LLGLSLShader::sCurBoundShaderPtr->mAttributeMask & (MAP_WEIGHT4 | MAP_JOINT)) == MAP_WEIGHT4);
    if ((mMegaArenaKind != MEGA_NONE || use_ssbo_bi) && glDrawElementsInstancedBaseVertexBaseInstance)
    {
        glDrawElementsInstancedBaseVertexBaseInstance(
            sGLMode[mode],
            static_cast<GLsizei>(count),
            mIndicesType,
            reinterpret_cast<const GLvoid*>((static_cast<size_t>(mMegaFirstIndex) + indices_offset) * static_cast<size_t>(mIndicesStride)),
            1,
            mMegaBaseVertex,
            use_ssbo_bi ? sCurrentBoneBaseInstance : 0u);
    }
    else
    {
        glDrawRangeElements(sGLMode[mode], start, end, count, mIndicesType,
            (GLvoid*) (indices_offset * (size_t) mIndicesStride));
    }
    STOP_GLERROR;
}

void LLVertexBuffer::drawRangeFast(U32 mode, U32 start, U32 end, U32 count, U32 indices_offset) const
{
    const bool use_ssbo_bi = gGLManager.mHasRiggedSSBO
        && LLGLSLShader::sCurBoundShaderPtr
        && ((LLGLSLShader::sCurBoundShaderPtr->mAttributeMask & (MAP_WEIGHT4 | MAP_JOINT)) == MAP_WEIGHT4);
    if ((mMegaArenaKind != MEGA_NONE || use_ssbo_bi) && glDrawElementsInstancedBaseVertexBaseInstance)
    {
        glDrawElementsInstancedBaseVertexBaseInstance(
            sGLMode[mode],
            static_cast<GLsizei>(count),
            mIndicesType,
            reinterpret_cast<const GLvoid*>((static_cast<size_t>(mMegaFirstIndex) + indices_offset) * static_cast<size_t>(mIndicesStride)),
            1,
            mMegaBaseVertex,
            use_ssbo_bi ? sCurrentBoneBaseInstance : 0u);
    }
    else
    {
        glDrawRangeElements(sGLMode[mode], start, end, count, mIndicesType,
            (GLvoid*)(indices_offset * (size_t)mIndicesStride));
    }
}


void LLVertexBuffer::draw(U32 mode, U32 count, U32 indices_offset) const
{
    drawRange(mode, 0, mNumVerts-1, count, indices_offset);
}


void LLVertexBuffer::drawArrays(U32 mode, U32 first, U32 count) const
{
    llassert(first + count <= mNumVerts);
    llassert(mGLBuffer == sConfiguredAttributeBuffer || mGLBuffer == sGLRenderBuffer);
    llassert(mGLIndices == sGLRenderIndices);

    gGL.syncMatrices();
    STOP_GLERROR;
    glDrawArrays(sGLMode[mode], first, count);
    STOP_GLERROR;
}

//static
void LLVertexBuffer::initClass(LLWindow* window)
{
    llassert(sVBOPool == nullptr);

#if LL_DARWIN || LL_ARM64
    if (gGLManager.mIsApple)
    {
        LL_INFOS() << "VBO Pooling Disabled" << LL_ENDL;
        sVBOPool = new LLAppleVBOPool();
    }
    else
#endif
    {
        LL_INFOS() << "VBO Pooling Enabled" << LL_ENDL;
        sVBOPool = new LLDefaultVBOPool();
    }

#if ENABLE_GL_WORK_QUEUE
    sQueue = new GLWorkQueue();

    for (int i = 0; i < THREAD_COUNT; ++i)
    {
        sVBOThread[i] = new LLGLWorkerThread("VBO Worker", sQueue, window);
        sVBOThread[i]->start();
    }
#endif
}

//static
void LLVertexBuffer::unbind()
{
    STOP_GLERROR;
    bindDefaultVAO();
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    STOP_GLERROR;
    sGLRenderBuffer = 0;
    sGLRenderIndices = 0;
    invalidateAttributeSetup(); // </FS:Beq> Unbind invalidates the configured layout.
}

//static
void LLVertexBuffer::setDefaultVAO(U32 vao)
{
    sDefaultVAO = vao;
    sBoundVAO = vao;
}

//static
void LLVertexBuffer::bindDefaultVAO()
{
    if (sBoundVAO != sDefaultVAO && sDefaultVAO != 0)
    {
        glBindVertexArray(sDefaultVAO);
        sBoundVAO = sDefaultVAO;
        sGLRenderIndices = 0;
    }
}

void LLVertexBuffer::destroyVAO()
{
    if (mVAO)
    {
        if (sBoundVAO == mVAO)
        {
            bindDefaultVAO();
        }
        if (glDeleteVertexArrays)
        {
            glDeleteVertexArrays(1, &mVAO);
        }
        mVAO = 0;
        mVAOLayoutID = 0;
        mVAOIndices = 0;
    }
}

void LLVertexBuffer::buildVAO()
{
    destroyVAO();
    if (!mGLBuffer || !mGLIndices)
    {
        return;
    }

    GLuint vao = 0;
    glCreateVertexArrays(1, &vao);
    if (!vao)
    {
        return;
    }

    glVertexArrayElementBuffer(vao, mGLIndices);

    const U32 mask = mTypeMask & ((1u << TYPE_MAX) - 1u);
    auto config_float = [&](U32 loc, GLint size, GLenum type, GLboolean normalized)
    {
        if (mask & (1u << loc))
        {
            glEnableVertexArrayAttrib(vao, loc);
            glVertexArrayAttribFormat(vao, loc, size, type, normalized, 0);
            glVertexArrayAttribBinding(vao, loc, loc);
            glVertexArrayVertexBuffer(vao, loc, mGLBuffer, static_cast<GLintptr>(mOffsets[loc]), static_cast<GLsizei>(sTypeSize[loc]));
        }
    };

    config_float(TYPE_VERTEX,      3, GL_FLOAT,         GL_FALSE);
    config_float(TYPE_NORMAL,      3, GL_FLOAT,         GL_FALSE);
    config_float(TYPE_TEXCOORD0,   2, GL_FLOAT,         GL_FALSE);
    config_float(TYPE_TEXCOORD1,   2, GL_FLOAT,         GL_FALSE);
    config_float(TYPE_TEXCOORD2,   2, GL_FLOAT,         GL_FALSE);
    config_float(TYPE_TEXCOORD3,   2, GL_FLOAT,         GL_FALSE);
    config_float(TYPE_COLOR,       4, GL_UNSIGNED_BYTE, GL_TRUE);
    config_float(TYPE_TANGENT,     4, GL_FLOAT,         GL_FALSE);
    config_float(TYPE_WEIGHT,      1, GL_FLOAT,         GL_FALSE);
    config_float(TYPE_WEIGHT4,     4, GL_FLOAT,         GL_FALSE);
    config_float(TYPE_CLOTHWEIGHT, 4, GL_FLOAT,         GL_TRUE);

    if (mask & (1u << TYPE_JOINT))
    {
        glEnableVertexArrayAttrib(vao, TYPE_JOINT);
        glVertexArrayAttribIFormat(vao, TYPE_JOINT, 4, GL_UNSIGNED_SHORT, 0);
        glVertexArrayAttribBinding(vao, TYPE_JOINT, TYPE_JOINT);
        glVertexArrayVertexBuffer(vao, TYPE_JOINT, mGLBuffer, static_cast<GLintptr>(mOffsets[TYPE_JOINT]), static_cast<GLsizei>(sTypeSize[TYPE_JOINT]));
    }
    if (mask & (1u << TYPE_TEXTURE_INDEX))
    {
        glEnableVertexArrayAttrib(vao, TYPE_TEXTURE_INDEX);
        glVertexArrayAttribIFormat(vao, TYPE_TEXTURE_INDEX, 1, GL_UNSIGNED_INT, 0);
        glVertexArrayAttribBinding(vao, TYPE_TEXTURE_INDEX, TYPE_TEXTURE_INDEX);
        glVertexArrayVertexBuffer(vao, TYPE_TEXTURE_INDEX, mGLBuffer, static_cast<GLintptr>(mOffsets[TYPE_VERTEX] + 12), static_cast<GLsizei>(sTypeSize[TYPE_VERTEX]));
    }

    mVAO = vao;
    mVAOLayoutID = mAttributeLayoutID;
    mVAOIndices = mGLIndices;
}

// <FS:Beq> Invalidate cached attribute pointers without changing GL state.
//static
void LLVertexBuffer::invalidateAttributeSetup()
{
    sConfiguredAttributeLayoutID = 0;
    sConfiguredAttributeBuffer = 0;
    sConfiguredAttributeMask = 0;
    sBoundMegaArenaKind = MEGA_NONE;
    sMegaArenaBoundMask = 0u;
    sMegaArenaEmissiveBound = false;
}
// </FS:Beq>

//static
void LLVertexBuffer::cleanupClass()
{
    unbind();
    cleanupMegaArena();

    delete sVBOPool;
    sVBOPool = nullptr;

#if ENABLE_GL_WORK_QUEUE
    sQueue->close();
    for (int i = 0; i < THREAD_COUNT; ++i)
    {
        sVBOThread[i]->shutdown();
        delete sVBOThread[i];
        sVBOThread[i] = nullptr;
    }

    delete sQueue;
    sQueue = nullptr;
#endif
}

//----------------------------------------------------------------------------

LLVertexBuffer::LLVertexBuffer(U32 typemask)
:   LLRefCount(),
    // <FS:Beq> A recycled GL name is not a unique layout identity.
    // mTypeMask(typemask)
    mTypeMask(typemask),
    mAttributeLayoutID(nextAttributeLayoutID())
    // </FS:Beq>
{
    //zero out offsets
    for (U32 i = 0; i < TYPE_MAX; i++)
    {
        mOffsets[i] = 0;
    }
}

// list of mapped buffers
// NOTE: must not be LLPointer<LLVertexBuffer> to avoid breaking non-ref-counted LLVertexBuffer instances
static std::vector<LLVertexBuffer*> sMappedBuffers;

//static
void LLVertexBuffer::flushBuffers()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    // must only be called from main thread
    for (auto& buffer : sMappedBuffers)
    {
        buffer->_unmapBuffer();
        buffer->mMapped = false;
    }

    sMappedBuffers.resize(0);
}

//static
U32 LLVertexBuffer::calcOffsets(const U32& typemask, U32* offsets, U32 num_vertices)
{
    U32 offset = 0;
    for (U32 i=0; i<TYPE_TEXTURE_INDEX; i++)
    {
        U32 mask = 1<<i;
        if (typemask & mask)
        {
            if (offsets && LLVertexBuffer::sTypeSize[i])
            {
                offsets[i] = offset;
                offset += LLVertexBuffer::sTypeSize[i]*num_vertices;
                offset = (offset + 0xF) & ~0xF;
            }
        }
    }

    offsets[TYPE_TEXTURE_INDEX] = offsets[TYPE_VERTEX] + 12;

    return offset;
}

//static
U32 LLVertexBuffer::calcVertexSize(const U32& typemask)
{
    U32 size = 0;
    for (U32 i = 0; i < TYPE_TEXTURE_INDEX; i++)
    {
        U32 mask = 1<<i;
        if (typemask & mask)
        {
            size += LLVertexBuffer::sTypeSize[i];
        }
    }

    return size;
}

// protected, use unref()
//virtual
LLVertexBuffer::~LLVertexBuffer()
{
    if (mMapped)
    { // is on the mapped buffer list but doesn't need to be flushed
        mMapped = false;
        unmapBuffer();
    }

    destroyVAO();
    destroyGLBuffer();
    destroyGLIndices();

    if (mMappedData)
    {
        LL_ERRS() << "Failed to clear vertex buffer's vertices" << LL_ENDL;
    }
    if (mMappedIndexData)
    {
        LL_ERRS() << "Failed to clear vertex buffer's indices" << LL_ENDL;
    }
};

//----------------------------------------------------------------------------

void LLVertexBuffer::genBuffer(U32 size)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    llassert(sVBOPool);

    if (sVBOPool)
    {
        llassert(mSize == 0);
        llassert(mGLBuffer == 0);
        llassert(mMappedData == nullptr);

        mSize = size;
        sVBOPool->allocate(GL_ARRAY_BUFFER, mSize, mGLBuffer, mMappedData);
        mAttributeLayoutID = nextAttributeLayoutID(); // </FS:Beq> New/replaced vertex storage.
    }
}

void LLVertexBuffer::genIndices(U32 size)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    llassert(sVBOPool);

    if (sVBOPool)
    {
        llassert(mIndicesSize == 0);
        llassert(mGLIndices == 0);
        llassert(mMappedIndexData == nullptr);
        mIndicesSize = size;
        sVBOPool->allocate(GL_ELEMENT_ARRAY_BUFFER, mIndicesSize, mGLIndices, mMappedIndexData);
    }
}

bool LLVertexBuffer::createGLBuffer(U32 size)
{
    if (mGLBuffer || mMappedData)
    {
        destroyGLBuffer();
    }

    if (size == 0)
    {
        return true;
    }

    bool success = true;

    genBuffer(size);

    if (!mMappedData)
    {
        success = false;
    }
    return success;
}

bool LLVertexBuffer::createGLIndices(U32 size)
{
    if (mGLIndices)
    {
        destroyGLIndices();
    }

    if (size == 0)
    {
        return true;
    }

    bool success = true;

    genIndices(size);

    if (!mMappedIndexData)
    {
        success = false;
    }
    return success;
}

void LLVertexBuffer::destroyGLBuffer()
{
    destroyVAO();
    if (mMegaArenaKind != MEGA_NONE)
    {
        getMegaArena(mMegaArenaKind).deferFree(mMegaBaseVertex, mNumVerts, mMegaFirstIndex, mNumIndices);
        mMegaArenaKind = MEGA_NONE;
        mMegaBaseVertex = 0;
        mMegaFirstIndex = 0;
        if (mMappedData)
        {
            ll_aligned_free_16(mMappedData);
            mMappedData = nullptr;
        }
        if (mMappedIndexData)
        {
            ll_aligned_free_16(mMappedIndexData);
            mMappedIndexData = nullptr;
        }
        mSize = 0;
        mIndicesSize = 0;
        return;
    }
    if (mGLBuffer || mMappedData)
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        // <FS:Beq> Port secondlife/viewer#6576 (i-doll); keep separate from layout tracking.
        // The pool hands this name straight to the next buffer of the same size, which
        // would then skip binding and setupVertexBuffer() and draw with our attribute offsets.
        if (mGLBuffer && mGLBuffer == sGLRenderBuffer)
        {
            sGLRenderBuffer = 0;
        }
        // </FS:Beq>
        // <FS:Beq> Retire the configured layout independently of the upload binding.
        if (sConfiguredAttributeLayoutID == mAttributeLayoutID)
        {
            invalidateAttributeSetup();
        }
        // </FS:Beq>
        //llassert(sVBOPool);
        if (sVBOPool)
        {
            sVBOPool->free(GL_ARRAY_BUFFER, mSize, mGLBuffer, mMappedData);
        }

        mSize = 0;
        mGLBuffer = 0;
        mMappedData = nullptr;
    }
}

void LLVertexBuffer::destroyGLIndices()
{
    destroyVAO();
    if (mMegaArenaKind != MEGA_NONE)
    {
        if (mMappedIndexData)
        {
            ll_aligned_free_16(mMappedIndexData);
            mMappedIndexData = nullptr;
        }
        mIndicesSize = 0;
        return;
    }
    if (mGLIndices || mMappedIndexData)
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        // <FS:Beq> Port secondlife/viewer#6576 (i-doll); keep separate from layout tracking.
        // Same for indices: the next owner of this name must bind it.
        if (mGLIndices && mGLIndices == sGLRenderIndices)
        {
            sGLRenderIndices = 0;
        }
        // </FS:Beq>
        //llassert(sVBOPool);
        if (sVBOPool)
        {
            sVBOPool->free(GL_ELEMENT_ARRAY_BUFFER, mIndicesSize, mGLIndices, mMappedIndexData);
        }

        mIndicesSize = 0;
        mGLIndices = 0;
        mMappedIndexData = nullptr;
    }
}

bool LLVertexBuffer::updateNumVerts(U32 nverts)
{
    llassert(nverts >= 0);

    bool success = true;

    U32 needed_size = calcOffsets(mTypeMask, mOffsets, nverts);

    if (needed_size != mSize)
    {
        success &= createGLBuffer(needed_size);
    }
    // <FS:Beq> Vertex-count changes can move offsets without replacing storage.
    else if (nverts != mNumVerts)
    {
        mAttributeLayoutID = nextAttributeLayoutID();
    }
    // </FS:Beq>

    llassert(mSize == needed_size);
    mNumVerts = nverts;
    return success;
}

bool LLVertexBuffer::updateNumIndices(U32 nindices)
{
    llassert(nindices >= 0);

    bool success = true;

    U32 needed_size = sizeof(U16) * nindices;

    if (needed_size != mIndicesSize)
    {
        success &= createGLIndices(needed_size);
    }

    llassert(mIndicesSize == needed_size);
    mNumIndices = nindices;
    return success;
}

bool LLVertexBuffer::allocateBuffer(U32 nverts, U32 nindices)
{
    if (nverts < 0 || nindices < 0)
    {
        LL_ERRS() << "Bad vertex buffer allocation: " << nverts << " : " << nindices << LL_ENDL;
    }

    if (mWantMegaArenaKind != MEGA_NONE
        && nverts > 0 && nverts <= 65535u && nindices > 0
        && ((mTypeMask & ((1u << TYPE_MAX) - 1u)) & ~((mWantMegaArenaKind == MEGA_STATIC) ? kStaticMegaSupportedMask : kMegaSupportedMask)) == 0u)
    {
        if (mMegaArenaKind != MEGA_NONE)
        {
            destroyGLBuffer();
        }
        S32 base_vert = 0;
        U32 first_idx = 0;
        if (getMegaArena(mWantMegaArenaKind).allocate(nverts, nindices, base_vert, first_idx))
        {
            mMegaArenaKind = mWantMegaArenaKind;
            mMegaBaseVertex = base_vert;
            mMegaFirstIndex = first_idx;
            mNumVerts = nverts;
            mNumIndices = nindices;
            mIndicesStride = 2;
            mIndicesType = GL_UNSIGNED_SHORT;
            mSize = calcOffsets(mTypeMask, mOffsets, nverts);
            mIndicesSize = sizeof(U16) * nindices;
            mMappedData = static_cast<U8*>(ll_aligned_malloc_16(mSize));
            mMappedIndexData = static_cast<U8*>(ll_aligned_malloc_16(mIndicesSize));
            if (mMappedData)
            {
                memset(mMappedData, 0, mSize);
            }
            if (mMappedIndexData)
            {
                memset(mMappedIndexData, 0, mIndicesSize);
            }
            return (mMappedData != nullptr && mMappedIndexData != nullptr);
        }
    }

    bool success = true;

    success &= updateNumVerts(nverts);
    success &= updateNumIndices(nindices);

    return success;
}

//----------------------------------------------------------------------------

// if no gap between region and given range exists, expand region to cover given range and return true
// otherwise return false
bool expand_region(LLVertexBuffer::MappedRegion& region, U32 start, U32 end)
{

    if (end < region.mStart ||
        start > region.mEnd)
    { //gap exists, do not merge
        return false;
    }

    region.mStart = llmin(region.mStart, start);
    region.mEnd = llmax(region.mEnd, end);

    return true;
}


// Map for data access
U8* LLVertexBuffer::mapVertexBuffer(LLVertexBuffer::AttributeType type, U32 index, S32 count)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    _mapBuffer();
    if (mMegaArenaKind != MEGA_NONE && !mMappedData && mSize > 0)
    {
        mMappedData = static_cast<U8*>(ll_aligned_malloc_16(mSize));
    }

    if (count == -1)
    {
        count = mNumVerts - index;
    }

#if LL_DARWIN || LL_ARM64
    // Region tracking not needed on apple silicon - it recreates entire buffer
    // While mIsApple can be encountered under windows, this is a
    // macOS OpenGL behavior workaround. LL_ARM64 check might be not needed
    if (!gGLManager.mIsApple)
#endif
    {
        U32 start = mOffsets[type] + sTypeSize[type] * index;
        U32 end = start + sTypeSize[type] * count-1;

        bool flagged = false;
        // flag region as mapped
        for (U32 i = 0; i < mMappedVertexRegions.size(); ++i)
        {
            MappedRegion& region = mMappedVertexRegions[i];
            if (expand_region(region, start, end))
            {
                flagged = true;
                break;
            }
        }

        if (!flagged)
        {
            //didn't expand an existing region, make a new one
            mMappedVertexRegions.push_back({ start, end });
        }
    }
    return mMappedData+mOffsets[type]+sTypeSize[type]*index;
}


U8* LLVertexBuffer::mapIndexBuffer(U32 index, S32 count)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    _mapBuffer();
    if (mMegaArenaKind != MEGA_NONE && !mMappedIndexData && mIndicesSize > 0)
    {
        mMappedIndexData = static_cast<U8*>(ll_aligned_malloc_16(mIndicesSize));
    }

    if (count == -1)
    {
        count = mNumIndices-index;
    }

#if LL_DARWIN || LL_ARM64
    if (!gGLManager.mIsApple)
#endif
    {
        U32 start = sizeof(U16) * index;
        U32 end = start + sizeof(U16) * count-1;

        bool flagged = false;
        // flag region as mapped
        for (U32 i = 0; i < mMappedIndexRegions.size(); ++i)
        {
            MappedRegion& region = mMappedIndexRegions[i];
            if (expand_region(region, start, end))
            {
                flagged = true;
                break;
            }
        }

        if (!flagged)
        {
            //didn't expand an existing region, make a new one
            mMappedIndexRegions.push_back({ start, end });
        }
    }

    return mMappedIndexData + sizeof(U16)*index;
}

// flush the given byte range
//  target -- "target" parameter for glBufferSubData
//  start -- first byte to copy
//  end -- last byte to copy (NOT last byte + 1)
//  data -- data to be flushed
//  dst -- mMappedData or mMappedIndexData
void LLVertexBuffer::flush_vbo(GLenum target, U32 start, U32 end, void* data, U8* dst)
{
#if LL_DARWIN || LL_ARM64
    if (gGLManager.mIsApple)
    {
        // on OS X, flush_vbo doesn't actually write to the GL buffer, so be sure to call
        // _mapBuffer to tag the buffer for flushing to GL
        _mapBuffer();
        LL_PROFILE_ZONE_NAMED_CATEGORY_VERTEX("vb memcpy");
        STOP_GLERROR;
        // copy into mapped buffer
        memcpy(dst+start, data, end-start+1);
    }
    else
#endif
    {
        if (mMegaArenaKind != MEGA_NONE)
        {
            MegaArena& arena = getMegaArena(mMegaArenaKind);
            if (end >= start && data)
            {
                const U32 byte_len = end - start + 1u;
                if (target == GL_ELEMENT_ARRAY_BUFFER)
                {
                    if (mMappedIndexData && end < mIndicesSize)
                    {
                        memcpy(mMappedIndexData + start, data, byte_len);
                    }
                    if (arena.indexBuf)
                    {
                        glNamedBufferSubData(
                            arena.indexBuf,
                            static_cast<GLintptr>(mMegaFirstIndex) * 2 + static_cast<GLintptr>(start),
                            static_cast<GLsizeiptr>(byte_len),
                            data);
                    }
                }
                else
                {
                    if (mMappedData && end < mSize)
                    {
                        memcpy(mMappedData + start, data, byte_len);
                    }
                    const U32 attr_mask = mTypeMask & ((1u << TYPE_TEXTURE_INDEX) - 1u);
                    for (U32 loc = 0; loc < TYPE_TEXTURE_INDEX; ++loc)
                    {
                        if ((attr_mask & (1u << loc)) && arena.attrBuf[loc])
                        {
                            const U32 stride = sTypeSize[loc];
                            const U32 loc_start = mOffsets[loc];
                            const U32 loc_end = loc_start + mNumVerts * stride - 1u;
                            if (start <= loc_end && end >= loc_start)
                            {
                                const U32 ov_start = llmax(start, loc_start);
                                const U32 ov_end = llmin(end, loc_end);
                                const U32 sub_off = ov_start - loc_start;
                                const U32 sub_len = ov_end - ov_start + 1u;
                                uploadMegaAttrRange(
                                    arena.attrBuf[loc],
                                    loc,
                                    mMegaBaseVertex,
                                    sub_off,
                                    sub_len,
                                    static_cast<const U8*>(data) + (ov_start - start));
                            }
                        }
                    }
                }
            }
            return;
        }

        const GLuint dsa_buf = (target == GL_ARRAY_BUFFER) ? mGLBuffer : mGLIndices;
        const bool use_dsa = (glNamedBufferSubData != nullptr && dsa_buf != 0);
        if (!use_dsa)
        {
            llassert(target == GL_ARRAY_BUFFER ? sGLRenderBuffer == mGLBuffer : sGLRenderIndices == mGLIndices);
        }

        // skip mapped data and stream to GPU via glNamedBufferSubData (DSA) or glBufferSubData
        if (end != 0)
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_VERTEX("glBufferSubData");
            LL_PROFILE_ZONE_NUM(start);
            LL_PROFILE_ZONE_NUM(end);
            LL_PROFILE_ZONE_NUM(end-start);

            constexpr U32 block_size = 65536;

            for (U32 i = start; i <= end; i += block_size)
            {
                U32 tend = llmin(i + block_size, end);
                U32 size = tend - i + 1;
                if (use_dsa)
                {
                    glNamedBufferSubData(dsa_buf, i, size, (U8*)data + (i - start));
                }
                else
                {
                    glBufferSubData(target, i, size, (U8*) data + (i-start));
                }
            }
        }
    }
}

void LLVertexBuffer::unmapBuffer()
{
    flushBuffers();
}

void LLVertexBuffer::_mapBuffer()
{
    if (!mMapped)
    {
        mMapped = true;
        sMappedBuffers.push_back(this);
    }
}

void LLVertexBuffer::_unmapBuffer()
{
    STOP_GLERROR;
    if (!mMapped)
    {
        return;
    }

    struct SortMappedRegion
    {
        bool operator()(const MappedRegion& lhs, const MappedRegion& rhs)
        {
            return lhs.mStart < rhs.mStart;
        }
    };

#if LL_DARWIN || LL_ARM64
    if (gGLManager.mIsApple)
    {
        STOP_GLERROR;
        if (mMappedData)
        {
            if (mGLBuffer)
            {
                delete_buffers(1, &mGLBuffer);
            }
            mGLBuffer = gen_buffer();
            mAttributeLayoutID = nextAttributeLayoutID(); // </FS:Beq> Apple uploads replace the GL object.
            glBindBuffer(GL_ARRAY_BUFFER, mGLBuffer);
            sGLRenderBuffer = mGLBuffer;
            glBufferData(GL_ARRAY_BUFFER, mSize, mMappedData, GL_STATIC_DRAW);
        }
        else if (mGLBuffer != sGLRenderBuffer)
        {
            glBindBuffer(GL_ARRAY_BUFFER, mGLBuffer);
            sGLRenderBuffer = mGLBuffer;
        }
        STOP_GLERROR;

        if (mMappedIndexData)
        {
            if (mGLIndices)
            {
                delete_buffers(1, &mGLIndices);
            }

            mGLIndices = gen_buffer();
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mGLIndices);
            sGLRenderIndices = mGLIndices;

            glBufferData(GL_ELEMENT_ARRAY_BUFFER, mIndicesSize, mMappedIndexData, GL_STATIC_DRAW);
        }
        else if (mGLIndices != sGLRenderIndices)
        {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mGLIndices);
            sGLRenderIndices = mGLIndices;
        }
        STOP_GLERROR;
    }
    else
#endif // LL_DARWIN || LL_ARM64
    {
        if (mMegaArenaKind != MEGA_NONE)
        {
            MegaArena& arena = getMegaArena(mMegaArenaKind);
            if (!mMappedVertexRegions.empty() && mMappedData)
            {
                const U32 attr_mask = mTypeMask & ((1u << TYPE_TEXTURE_INDEX) - 1u);
                for (const MappedRegion& region : mMappedVertexRegions)
                {
                    if (region.mEnd < region.mStart)
                    {
                        continue;
                    }
                    for (U32 loc = 0; loc < TYPE_TEXTURE_INDEX; ++loc)
                    {
                        if ((attr_mask & (1u << loc)) && arena.attrBuf[loc])
                        {
                            const U32 stride = sTypeSize[loc];
                            const U32 loc_start = mOffsets[loc];
                            const U32 loc_end = loc_start + mNumVerts * stride - 1u;
                            if (region.mStart <= loc_end && region.mEnd >= loc_start)
                            {
                                const U32 ov_start = llmax(region.mStart, loc_start);
                                const U32 ov_end = llmin(region.mEnd, loc_end);
                                const U32 sub_off = ov_start - loc_start;
                                const U32 sub_len = ov_end - ov_start + 1u;
                                uploadMegaAttrRange(
                                    arena.attrBuf[loc],
                                    loc,
                                    mMegaBaseVertex,
                                    sub_off,
                                    sub_len,
                                    mMappedData + ov_start);
                            }
                        }
                    }
                }
                mMappedVertexRegions.clear();
            }
            if (!mMappedIndexRegions.empty() && mMappedIndexData && arena.indexBuf)
            {
                for (const MappedRegion& region : mMappedIndexRegions)
                {
                    if (region.mEnd < region.mStart)
                    {
                        continue;
                    }
                    const U32 sub_len = region.mEnd - region.mStart + 1u;
                    glNamedBufferSubData(
                        arena.indexBuf,
                        static_cast<GLintptr>(mMegaFirstIndex) * 2 + static_cast<GLintptr>(region.mStart),
                        static_cast<GLsizeiptr>(sub_len),
                        mMappedIndexData + region.mStart);
                }
                mMappedIndexRegions.clear();
            }
            return;
        }
        if (!mMappedVertexRegions.empty())
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_VERTEX("unmapBuffer - vertex");

            if (!glNamedBufferSubData && sGLRenderBuffer != mGLBuffer)
            {
                glBindBuffer(GL_ARRAY_BUFFER, mGLBuffer);
                sGLRenderBuffer = mGLBuffer;
            }

            U32 start = 0;
            U32 end = 0;

            std::sort(mMappedVertexRegions.begin(), mMappedVertexRegions.end(), SortMappedRegion());

            for (U32 i = 0; i < mMappedVertexRegions.size(); ++i)
            {
                const MappedRegion& region = mMappedVertexRegions[i];
                if (region.mStart == end + 1)
                {
                    end = region.mEnd;
                }
                else
                {
                    flush_vbo(GL_ARRAY_BUFFER, start, end, (U8*)mMappedData + start, mMappedData);
                    start = region.mStart;
                    end = region.mEnd;
                }
            }

            flush_vbo(GL_ARRAY_BUFFER, start, end, (U8*)mMappedData + start, mMappedData);
            mMappedVertexRegions.clear();
        }

        if (!mMappedIndexRegions.empty())
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_VERTEX("unmapBuffer - index");

            if (!glNamedBufferSubData)
            {
                bindDefaultVAO();
                if (mGLIndices != sGLRenderIndices)
                {
                    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mGLIndices);
                    sGLRenderIndices = mGLIndices;
                }
            }
            U32 start = 0;
            U32 end = 0;

            std::sort(mMappedIndexRegions.begin(), mMappedIndexRegions.end(), SortMappedRegion());

            for (U32 i = 0; i < mMappedIndexRegions.size(); ++i)
            {
                const MappedRegion& region = mMappedIndexRegions[i];
                if (region.mStart == end + 1)
                {
                    end = region.mEnd;
                }
                else
                {
                    flush_vbo(GL_ELEMENT_ARRAY_BUFFER, start, end, (U8*)mMappedIndexData + start, mMappedIndexData);
                    start = region.mStart;
                    end = region.mEnd;
                }
            }

            flush_vbo(GL_ELEMENT_ARRAY_BUFFER, start, end, (U8*)mMappedIndexData + start, mMappedIndexData);
            mMappedIndexRegions.clear();
        }
    }
}

//----------------------------------------------------------------------------

template <class T,LLVertexBuffer::AttributeType type> struct VertexBufferStrider
{
    typedef LLStrider<T> strider_t;
    static bool get(LLVertexBuffer& vbo,
                    strider_t& strider,
                    S32 index, S32 count)
    {
        if (type == LLVertexBuffer::TYPE_INDEX)
        {
            U8* ptr = vbo.mapIndexBuffer(index, count);

            if (ptr == NULL)
            {
                LL_WARNS() << "mapIndexBuffer failed!" << LL_ENDL;
                return false;
            }

            strider = (T*)ptr;
            strider.setStride(0);
            return true;
        }
        else if (vbo.hasDataType(type))
        {
            U32 stride = LLVertexBuffer::sTypeSize[type];

            U8* ptr = vbo.mapVertexBuffer(type, index, count);

            if (ptr == NULL)
            {
                LL_WARNS() << "mapVertexBuffer failed!" << LL_ENDL;
                return false;
            }

            strider = (T*)ptr;
            strider.setStride(stride);
            return true;
        }
        else
        {
            LL_ERRS() << "VertexBufferStrider could not find valid vertex data." << LL_ENDL;
        }
        return false;
    }
};

bool LLVertexBuffer::getVertexStrider(LLStrider<LLVector3>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector3,TYPE_VERTEX>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getVertexStrider(LLStrider<LLVector4a>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector4a,TYPE_VERTEX>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getIndexStrider(LLStrider<U16>& strider, U32 index, S32 count)
{
    llassert(mIndicesStride == 2); // cannot access 32-bit indices with U16 strider
    llassert(mIndicesType == GL_UNSIGNED_SHORT);
    return VertexBufferStrider<U16,TYPE_INDEX>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getTexCoord0Strider(LLStrider<LLVector2>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector2,TYPE_TEXCOORD0>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getTexCoord1Strider(LLStrider<LLVector2>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector2,TYPE_TEXCOORD1>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getTexCoord2Strider(LLStrider<LLVector2>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector2,TYPE_TEXCOORD2>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getNormalStrider(LLStrider<LLVector3>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector3,TYPE_NORMAL>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getNormalStrider(LLStrider<LLVector4a>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector4a, TYPE_NORMAL>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getTangentStrider(LLStrider<LLVector3>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector3,TYPE_TANGENT>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getTangentStrider(LLStrider<LLVector4a>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector4a,TYPE_TANGENT>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getColorStrider(LLStrider<LLColor4U>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLColor4U,TYPE_COLOR>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getEmissiveStrider(LLStrider<LLColor4U>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLColor4U,TYPE_EMISSIVE>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getWeightStrider(LLStrider<F32>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<F32,TYPE_WEIGHT>::get(*this, strider, index, count);
}

// <FS:Ansariel> Vectorized Weight4Strider and ClothWeightStrider by Drake Arconis
//bool LLVertexBuffer::getWeight4Strider(LLStrider<LLVector4>& strider, U32 index, S32 count)
//{
//  return VertexBufferStrider<LLVector4,TYPE_WEIGHT4>::get(*this, strider, index, count);
//}
//
//bool LLVertexBuffer::getClothWeightStrider(LLStrider<LLVector4>& strider, U32 index, S32 count)
//{
//  return VertexBufferStrider<LLVector4,TYPE_CLOTHWEIGHT>::get(*this, strider, index, count);
//}
bool LLVertexBuffer::getWeight4Strider(LLStrider<LLVector4a>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector4a,TYPE_WEIGHT4>::get(*this, strider, index, count);
}

bool LLVertexBuffer::getClothWeightStrider(LLStrider<LLVector4a>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector4a,TYPE_CLOTHWEIGHT>::get(*this, strider, index, count);
}
// </FS:Ansariel>

//----------------------------------------------------------------------------


// Set for rendering
void LLVertexBuffer::setBuffer()
{
    STOP_GLERROR;

    LLRenderTarget::ensureBackbufferBound();

    const U32 data_mask = LLGLSLShader::sCurBoundShaderPtr->mAttributeMask;

    if (mMegaArenaKind != MEGA_NONE)
    {
        if (mMapped)
        {
            _unmapBuffer();
            mMapped = false;
        }
        bindMegaArenaForDraw(data_mask, mMegaArenaKind);
        STOP_GLERROR;
        return;
    }

    // NOTE: Per-VBO glBindVertexArray() switches cause severe threaded-driver sync stalls on NVIDIA OpenGL
    // (nvoglv64.dll!0x1805ad2b5, dropping 40 FPS -> 14 FPS). Stay on the single shared VAO + ARB_vertex_attrib_binding.
    constexpr bool sUsePerBufferVAO = false;
    if (sUsePerBufferVAO && sDefaultVAO != 0 && !mMapped && mGLBuffer != 0 && mGLIndices != 0 && !(data_mask & MAP_EMISSIVE))
    {
        if (mVAO == 0 || mVAOLayoutID != mAttributeLayoutID || mVAOIndices != mGLIndices)
        {
            buildVAO();
        }
        if (mVAO != 0)
        {
            if (sBoundVAO != mVAO)
            {
                glBindVertexArray(mVAO);
                sBoundVAO = mVAO;
            }
            STOP_GLERROR;
            return;
        }
    }

    bindDefaultVAO();

    static const bool sSkipArrayBufferBind = (glVertexAttribFormat && glVertexAttribIFormat && glVertexAttribBinding && glBindVertexBuffer && glNamedBufferSubData);

    const bool mask_compatible = (sConfiguredAttributeMask == data_mask)
        || (((sConfiguredAttributeMask & data_mask) == data_mask)
            && !((sConfiguredAttributeMask | data_mask) & MAP_EMISSIVE));
    if (!mMapped
        && (sSkipArrayBufferBind || sGLRenderBuffer == mGLBuffer)
        && sGLRenderIndices == mGLIndices
        && sConfiguredAttributeBuffer == mGLBuffer
        && sConfiguredAttributeLayoutID == mAttributeLayoutID
        && mask_compatible)
    {
        return;
    }

    if (mMapped)
    {
        LL_WARNS_ONCE() << "Missing call to unmapBuffer or flushBuffers" << LL_ENDL;
        _unmapBuffer();
    }

    // no data may be pending
    llassert(mMappedVertexRegions.empty());
    llassert(mMappedIndexRegions.empty());

    // a shader must be bound
    llassert(LLGLSLShader::sCurBoundShaderPtr);

    // this Vertex Buffer must provide all necessary attributes for currently bound shader
    llassert_msg((data_mask & mTypeMask) == data_mask,
        "Attribute mask mismatch! mTypeMask should be a superset of data_mask.  data_mask: 0x"
                << std::hex << data_mask << " mTypeMask: 0x" << mTypeMask << " Missing: 0x" << (data_mask & ~mTypeMask) <<  std::dec);

    // <FS:Beq> Do not mistake allocation/upload bindings for configured draw pointers.
    // if (sGLRenderBuffer != mGLBuffer)
    // {
    //     glBindBuffer(GL_ARRAY_BUFFER, mGLBuffer);
    //     sGLRenderBuffer = mGLBuffer;
    //
    //     setupVertexBuffer();
    // }
    // else if (sLastMask != data_mask)
    // {
    //     setupVertexBuffer();
    //     sLastMask = data_mask;
    // }
    if (!sSkipArrayBufferBind && sGLRenderBuffer != mGLBuffer)
    {
        glBindBuffer(GL_ARRAY_BUFFER, mGLBuffer);
        sGLRenderBuffer = mGLBuffer;
    }

    // Upload binding, attribute enables and attribute pointers are independent
    // state. Only setupVertexBuffer() can mark this layout/mask as configured.
    if (sConfiguredAttributeLayoutID != mAttributeLayoutID
        || sConfiguredAttributeBuffer != mGLBuffer
        || !mask_compatible)
    {
        setupVertexBuffer();
    }
    // </FS:Beq>

    if (mGLIndices != sGLRenderIndices)
    {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mGLIndices);
        sGLRenderIndices = mGLIndices;
    }

    STOP_GLERROR;
}


// virtual (default)
void LLVertexBuffer::setupVertexBuffer()
{
    STOP_GLERROR;
    U8* base = nullptr;

    U32 data_mask = LLGLSLShader::sCurBoundShaderPtr->mAttributeMask;

    static const bool sUseAttribBinding = (glVertexAttribFormat && glVertexAttribIFormat && glVertexAttribBinding && glBindVertexBuffer);

    if ((sUseAttribBinding || sGLRenderBuffer == mGLBuffer)
        && sGLRenderIndices == mGLIndices
        && sConfiguredAttributeBuffer == mGLBuffer
        && sConfiguredAttributeLayoutID == mAttributeLayoutID
        && sConfiguredAttributeMask == data_mask)
    {
        return;
    }

    if (sUseAttribBinding)
    {
        ensureAttribFormatReady();
        if (sPackedNormalTangentFormat)
        {
            glVertexAttribFormat(LLVertexBuffer::TYPE_NORMAL,  3, GL_FLOAT, GL_FALSE, 0);
            glVertexAttribFormat(LLVertexBuffer::TYPE_TANGENT, 4, GL_FLOAT, GL_FALSE, 0);
            sPackedNormalTangentFormat = false;
        }
        sBoundMegaArenaKind = MEGA_NONE;
        sMegaArenaBoundMask = 0u;
        sMegaArenaEmissiveBound = false;

        U32 mask = data_mask & ((1u << TYPE_MAX) - 1u);
        if ((data_mask & MAP_EMISSIVE) && !(data_mask & MAP_COLOR))
        {
            mask |= MAP_COLOR;
        }
        static const bool sUseMultiBind = (glBindVertexBuffers != nullptr);
        bool used_multi_bind = false;
        if (sUseMultiBind && mask)
        {
            unsigned long first_loc = 0;
            unsigned long last_loc = 0;
            U32 bit_count = 0;
#ifdef _MSC_VER
            _BitScanForward(&first_loc, mask);
            _BitScanReverse(&last_loc, mask);
            bit_count = __popcnt(mask);
#else
            first_loc = static_cast<unsigned long>(__builtin_ctz(mask));
            last_loc = static_cast<unsigned long>(31 - __builtin_clz(mask));
            bit_count = static_cast<U32>(__builtin_popcount(mask));
#endif
            const GLsizei count = static_cast<GLsizei>(last_loc - first_loc + 1);
            // Only use ranged glBindVertexBuffers when the active attribute span is dense.
            // Sparse rigged shaders (e.g. shadow pass: VERTEX=0, WEIGHT4=11, JOINT=13 -> 3 bits across span 14)
            // are much cheaper via 3 direct glBindVertexBuffer calls than validating 11 unused slots in the driver.
            if (bit_count > 1 && static_cast<U32>(count) <= bit_count + 2u)
            {
                GLuint buffers[TYPE_MAX];
                GLintptr offsets[TYPE_MAX];
                for (unsigned long loc = first_loc; loc <= last_loc; ++loc)
                {
                    const unsigned long slot = loc - first_loc;
                    buffers[slot] = mGLBuffer;
                    GLintptr off = static_cast<GLintptr>(mOffsets[loc]);
                    if (loc == TYPE_COLOR && (data_mask & MAP_EMISSIVE))
                    {
                        off = static_cast<GLintptr>(mOffsets[TYPE_EMISSIVE]);
                    }
                    else if (loc == TYPE_TEXTURE_INDEX)
                    {
                        off = static_cast<GLintptr>(mOffsets[TYPE_VERTEX] + 12);
                    }
                    offsets[slot] = off;
                }
                glBindVertexBuffers(first_loc, count, buffers, offsets, sAttribBindingStrides + first_loc);
                used_multi_bind = true;
            }
        }
        if (!used_multi_bind)
        {
            while (mask)
            {
                unsigned long loc = 0;
#ifdef _MSC_VER
                _BitScanForward(&loc, mask);
#else
                loc = static_cast<unsigned long>(__builtin_ctz(mask));
#endif
                mask &= (mask - 1u);
                GLintptr off = static_cast<GLintptr>(mOffsets[loc]);
                if (loc == TYPE_COLOR && (data_mask & MAP_EMISSIVE))
                {
                    off = static_cast<GLintptr>(mOffsets[TYPE_EMISSIVE]);
                }
                else if (loc == TYPE_TEXTURE_INDEX)
                {
                    off = static_cast<GLintptr>(mOffsets[TYPE_VERTEX] + 12);
                }
                glBindVertexBuffer(loc, mGLBuffer, off, sAttribBindingStrides[loc]);
            }
        }

        sConfiguredAttributeLayoutID = mAttributeLayoutID;
        sConfiguredAttributeBuffer = mGLBuffer;
        sConfiguredAttributeMask = data_mask;
        STOP_GLERROR;
        return;
    }

    if (data_mask & MAP_NORMAL)
    {
        AttributeType loc = TYPE_NORMAL;
        void* ptr = (void*)(base + mOffsets[TYPE_NORMAL]);
        glVertexAttribPointer(loc, 3, GL_FLOAT, GL_FALSE, LLVertexBuffer::sTypeSize[TYPE_NORMAL], ptr);
    }
    if (data_mask & MAP_TEXCOORD3)
    {
        AttributeType loc = TYPE_TEXCOORD3;
        void* ptr = (void*)(base + mOffsets[TYPE_TEXCOORD3]);
        glVertexAttribPointer(loc, 2, GL_FLOAT, GL_FALSE, LLVertexBuffer::sTypeSize[TYPE_TEXCOORD3], ptr);
    }
    if (data_mask & MAP_TEXCOORD2)
    {
        AttributeType loc = TYPE_TEXCOORD2;
        void* ptr = (void*)(base + mOffsets[TYPE_TEXCOORD2]);
        glVertexAttribPointer(loc, 2, GL_FLOAT, GL_FALSE, LLVertexBuffer::sTypeSize[TYPE_TEXCOORD2], ptr);
    }
    if (data_mask & MAP_TEXCOORD1)
    {
        AttributeType loc = TYPE_TEXCOORD1;
        void* ptr = (void*)(base + mOffsets[TYPE_TEXCOORD1]);
        glVertexAttribPointer(loc, 2, GL_FLOAT, GL_FALSE, LLVertexBuffer::sTypeSize[TYPE_TEXCOORD1], ptr);
    }
    if (data_mask & MAP_TANGENT)
    {
        AttributeType loc = TYPE_TANGENT;
        void* ptr = (void*)(base + mOffsets[TYPE_TANGENT]);
        glVertexAttribPointer(loc, 4, GL_FLOAT, GL_FALSE, LLVertexBuffer::sTypeSize[TYPE_TANGENT], ptr);
    }
    if (data_mask & MAP_TEXCOORD0)
    {
        AttributeType loc = TYPE_TEXCOORD0;
        void* ptr = (void*)(base + mOffsets[TYPE_TEXCOORD0]);
        glVertexAttribPointer(loc, 2, GL_FLOAT, GL_FALSE, LLVertexBuffer::sTypeSize[TYPE_TEXCOORD0], ptr);
    }
    if (data_mask & MAP_COLOR)
    {
        AttributeType loc = TYPE_COLOR;
        //bind emissive instead of color pointer if emissive is present
        void* ptr = (data_mask & MAP_EMISSIVE) ? (void*)(base + mOffsets[TYPE_EMISSIVE]) : (void*)(base + mOffsets[TYPE_COLOR]);
        glVertexAttribPointer(loc, 4, GL_UNSIGNED_BYTE, GL_TRUE, LLVertexBuffer::sTypeSize[TYPE_COLOR], ptr);
    }
    if (data_mask & MAP_EMISSIVE)
    {
        AttributeType loc = TYPE_EMISSIVE;
        void* ptr = (void*)(base + mOffsets[TYPE_EMISSIVE]);
        glVertexAttribPointer(loc, 4, GL_UNSIGNED_BYTE, GL_TRUE, LLVertexBuffer::sTypeSize[TYPE_EMISSIVE], ptr);

        if (!(data_mask & MAP_COLOR))
        { //map emissive to color channel when color is not also being bound to avoid unnecessary shader swaps
            loc = TYPE_COLOR;
            glVertexAttribPointer(loc, 4, GL_UNSIGNED_BYTE, GL_TRUE, LLVertexBuffer::sTypeSize[TYPE_EMISSIVE], ptr);
        }
    }
    if (data_mask & MAP_WEIGHT)
    {
        AttributeType loc = TYPE_WEIGHT;
        void* ptr = (void*)(base + mOffsets[TYPE_WEIGHT]);
        glVertexAttribPointer(loc, 1, GL_FLOAT, GL_FALSE, LLVertexBuffer::sTypeSize[TYPE_WEIGHT], ptr);
    }
    if (data_mask & MAP_WEIGHT4)
    {
        AttributeType loc = TYPE_WEIGHT4;
        void* ptr = (void*)(base + mOffsets[TYPE_WEIGHT4]);
        glVertexAttribPointer(loc, 4, GL_FLOAT, GL_FALSE, LLVertexBuffer::sTypeSize[TYPE_WEIGHT4], ptr);
    }
    if (data_mask & MAP_JOINT)
    {
        AttributeType loc = TYPE_JOINT;
        void* ptr = (void*)(base + mOffsets[TYPE_JOINT]);
        glVertexAttribIPointer(loc, 4, GL_UNSIGNED_SHORT, LLVertexBuffer::sTypeSize[TYPE_JOINT], ptr);
    }
    if (data_mask & MAP_CLOTHWEIGHT)
    {
        AttributeType loc = TYPE_CLOTHWEIGHT;
        void* ptr = (void*)(base + mOffsets[TYPE_CLOTHWEIGHT]);
        glVertexAttribPointer(loc, 4, GL_FLOAT, GL_TRUE, LLVertexBuffer::sTypeSize[TYPE_CLOTHWEIGHT], ptr);
    }
    if (data_mask & MAP_TEXTURE_INDEX)
    {
        AttributeType loc = TYPE_TEXTURE_INDEX;
        void* ptr = (void*)(base + mOffsets[TYPE_VERTEX] + 12);
        glVertexAttribIPointer(loc, 1, GL_UNSIGNED_INT, LLVertexBuffer::sTypeSize[TYPE_VERTEX], ptr);
    }
    if (data_mask & MAP_VERTEX)
    {
        AttributeType loc = TYPE_VERTEX;
        void* ptr = (void*)(base + mOffsets[TYPE_VERTEX]);
        glVertexAttribPointer(loc, 3, GL_FLOAT, GL_FALSE, LLVertexBuffer::sTypeSize[TYPE_VERTEX], ptr);
    }
    // <FS:Beq> Record only the layout whose pointers were actually submitted.
    sConfiguredAttributeLayoutID = mAttributeLayoutID;
    sConfiguredAttributeBuffer = mGLBuffer;
    sConfiguredAttributeMask = data_mask;
    // </FS:Beq>
    STOP_GLERROR;
}

void LLVertexBuffer::setPositionData(const LLVector4a* data)
{
    flush_vbo(GL_ARRAY_BUFFER, 0, sizeof(LLVector4a) * getNumVerts()-1, (U8*) data, mMappedData);
}

void LLVertexBuffer::setTexCoord0Data(const LLVector2* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_TEXCOORD0], mOffsets[TYPE_TEXCOORD0] + sTypeSize[TYPE_TEXCOORD0] * getNumVerts() - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setTexCoord1Data(const LLVector2* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_TEXCOORD1], mOffsets[TYPE_TEXCOORD1] + sTypeSize[TYPE_TEXCOORD1] * getNumVerts() - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setColorData(const LLColor4U* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_COLOR], mOffsets[TYPE_COLOR] + sTypeSize[TYPE_COLOR] * getNumVerts() - 1, (U8*) data, mMappedData);
}

void LLVertexBuffer::setNormalData(const LLVector4a* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_NORMAL], mOffsets[TYPE_NORMAL] + sTypeSize[TYPE_NORMAL] * getNumVerts() - 1, (U8*) data, mMappedData);
}

void LLVertexBuffer::setTangentData(const LLVector4a* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_TANGENT], mOffsets[TYPE_TANGENT] + sTypeSize[TYPE_TANGENT] * getNumVerts() - 1, (U8*) data, mMappedData);
}

void LLVertexBuffer::setWeight4Data(const LLVector4a* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_WEIGHT4], mOffsets[TYPE_WEIGHT4] + sTypeSize[TYPE_WEIGHT4] * getNumVerts() - 1, (U8*) data, mMappedData);
}

void LLVertexBuffer::setJointData(const U64* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_JOINT], mOffsets[TYPE_JOINT] + sTypeSize[TYPE_JOINT] * getNumVerts() - 1, (U8*) data, mMappedData);
}

void LLVertexBuffer::setIndexData(const U16* data)
{
    flush_vbo(GL_ELEMENT_ARRAY_BUFFER, 0, sizeof(U16) * getNumIndices() - 1, (U8*) data, mMappedIndexData);
}

void LLVertexBuffer::setIndexData(const U32* data)
{
    if (mIndicesType != GL_UNSIGNED_INT)
    { // HACK -- vertex buffers are initialized as 16-bit indices, but can be switched to 32-bit indices
        mIndicesType = GL_UNSIGNED_INT;
        mIndicesStride = 4;
        mNumIndices /= 2;
    }
    flush_vbo(GL_ELEMENT_ARRAY_BUFFER, 0, sizeof(U32) * getNumIndices() - 1, (U8*)data, mMappedIndexData);
}

void LLVertexBuffer::setPositionData(const LLVector4a* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, offset * sizeof(LLVector4a), (offset + count) * sizeof(LLVector4a) - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setNormalData(const LLVector4a* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_NORMAL] + offset * sTypeSize[TYPE_NORMAL], mOffsets[TYPE_NORMAL] + (offset + count) * sTypeSize[TYPE_NORMAL] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setTexCoord0Data(const LLVector2* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_TEXCOORD0] + offset * sTypeSize[TYPE_TEXCOORD0], mOffsets[TYPE_TEXCOORD0] + (offset + count) * sTypeSize[TYPE_TEXCOORD0] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setTexCoord1Data(const LLVector2* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_TEXCOORD1] + offset * sTypeSize[TYPE_TEXCOORD1], mOffsets[TYPE_TEXCOORD1] + (offset + count) * sTypeSize[TYPE_TEXCOORD1] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setColorData(const LLColor4U* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_COLOR] + offset * sTypeSize[TYPE_COLOR], mOffsets[TYPE_COLOR] + (offset + count) * sTypeSize[TYPE_COLOR] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setTangentData(const LLVector4a* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_TANGENT] + offset * sTypeSize[TYPE_TANGENT], mOffsets[TYPE_TANGENT] + (offset + count) * sTypeSize[TYPE_TANGENT] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setWeight4Data(const LLVector4a* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_WEIGHT4] + offset * sTypeSize[TYPE_WEIGHT4], mOffsets[TYPE_WEIGHT4] + (offset + count) * sTypeSize[TYPE_WEIGHT4] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setJointData(const U64* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_JOINT] + offset * sTypeSize[TYPE_JOINT], mOffsets[TYPE_JOINT] + (offset + count) * sTypeSize[TYPE_JOINT] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setIndexData(const U16* data, U32 offset, U32 count)
{
    flush_vbo(GL_ELEMENT_ARRAY_BUFFER, offset * sizeof(U16), (offset + count) * sizeof(U16) - 1, (U8*)data, mMappedIndexData);
}

void LLVertexBuffer::setIndexData(const U32* data, U32 offset, U32 count)
{
    if (mIndicesType != GL_UNSIGNED_INT)
    { // HACK -- vertex buffers are initialized as 16-bit indices, but can be switched to 32-bit indices
        mIndicesType = GL_UNSIGNED_INT;
        mIndicesStride = 4;
        mNumIndices /= 2;
    }
    flush_vbo(GL_ELEMENT_ARRAY_BUFFER, offset * sizeof(U32), (offset + count) * sizeof(U32) - 1, (U8*)data, mMappedIndexData);
}




