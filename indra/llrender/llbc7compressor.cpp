#include "linden_common.h"
#include "llbc7compressor.h"
#include "llgl.h"
#include "llglheaders.h"
#include "llrender.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace
{
    GLuint sBC7Program = 0;
    GLint  sLocMip = -1;
    GLint  sLocSz = -1;

    static constexpr U32 SCRATCH_RING_SIZE = 4;
    struct ScratchSrcBucket
    {
        GLuint tex[2] = { 0, 0 };
        S32 levels = 0;
        U32 cursor = 0;
    };
    struct ScratchOutSlot { GLuint tex = 0; S32 dim = 0; S32 levels = 0; };
    std::unordered_map<U64, ScratchSrcBucket> sScratchSrcBuckets;
    ScratchOutSlot sScratchOutPool[SCRATCH_RING_SIZE];
    GLuint sUploadPBO[SCRATCH_RING_SIZE] = { 0, 0, 0, 0 };
    U32 sScratchRingCursor = 0;

    S32    sSupportedState = -1; // -1 = untested, 0 = unsupported, 1 = supported

    // OpenGL 4.3 Compute Shader: Fast BC7 Mode 6 Encoder (1 thread = one 4x4 block -> 16-byte uvec4)
    // Mode 6 layout (128 bits):
    //   [0..6]    : 0b1000000 (mode 6 = 0x40)
    //   [7..13]   : R0 (7 bits)
    //   [14..20]  : R1 (7 bits)
    //   [21..27]  : G0 (7 bits)
    //   [28..34]  : G1 (7 bits)
    //   [35..41]  : B0 (7 bits)
    //   [42..48]  : B1 (7 bits)
    //   [49..55]  : A0 (7 bits)
    //   [56..62]  : A1 (7 bits)
    //   [63]      : P0 (1 bit)
    //   [64]      : P1 (1 bit)
    //   [65..67]  : anchor index 0 (3 bits, MSB implicitly 0)
    //   [68..127] : indices 1..15 (15 x 4 bits = 60 bits)
    const char* sBC7ComputeSource = R"GLSL(
#version 430 core
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(binding = 0) uniform sampler2D uSrcTex;
layout(binding = 0, rgba32ui) writeonly uniform uimage2D uOutBlocks;

uniform int uMipLevel;
uniform ivec2 uMipSize;

const float BC7_WEIGHTS4[16] = float[16](
    0.0/64.0,  4.0/64.0,  9.0/64.0, 13.0/64.0,
   17.0/64.0, 21.0/64.0, 26.0/64.0, 30.0/64.0,
   34.0/64.0, 38.0/64.0, 43.0/64.0, 47.0/64.0,
   51.0/64.0, 55.0/64.0, 60.0/64.0, 64.0/64.0
);

void putBits(inout uvec4 blk, uint bitPos, uint numBits, uint val)
{
    uint word = bitPos >> 5u;
    uint shift = bitPos & 31u;
    uint mask = (numBits == 32u) ? 0xFFFFFFFFu : ((1u << numBits) - 1u);
    uint v = val & mask;
    blk[word] |= (v << shift);
    if (shift + numBits > 32u)
    {
        blk[word + 1u] |= (v >> (32u - shift));
    }
}

void main()
{
    ivec2 blkCoord = ivec2(gl_GlobalInvocationID.xy);
    ivec2 numBlocks = (uMipSize + ivec2(3)) >> 2;
    if (blkCoord.x >= numBlocks.x || blkCoord.y >= numBlocks.y)
    {
        return;
    }

    ivec2 basePx = blkCoord * 4;
    vec4 px[16];
    vec4 minC = vec4(255.0);
    vec4 maxC = vec4(0.0);
    vec4 meanC = vec4(0.0);

    for (int y = 0; y < 4; ++y)
    {
        int py = min(basePx.y + y, uMipSize.y - 1);
        for (int x = 0; x < 4; ++x)
        {
            int px_x = min(basePx.x + x, uMipSize.x - 1);
            vec4 c = texelFetch(uSrcTex, ivec2(px_x, py), uMipLevel) * 255.0;
            int k = y * 4 + x;
            px[k] = c;
            minC = min(minC, c);
            maxC = max(maxC, c);
            meanC += c;
        }
    }
    meanC *= (1.0 / 16.0);

    // Covariance-guided principal axis refinement starting from bounding-box diagonal
    vec4 axis = maxC - minC;
    float axisLenSq = dot(axis, axis);
    if (axisLenSq > 1e-4)
    {
        vec4 cov = vec4(0.0);
        for (int k = 0; k < 16; ++k)
        {
            vec4 d = px[k] - meanC;
            float proj = dot(d, axis);
            cov += d * proj;
        }
        float covLenSq = dot(cov, cov);
        if (covLenSq > 1e-4)
        {
            axis = cov * inversesqrt(covLenSq);
            float tMin = 1e9;
            float tMax = -1e9;
            for (int k = 0; k < 16; ++k)
            {
                float t = dot(px[k] - meanC, axis);
                tMin = min(tMin, t);
                tMax = max(tMax, t);
            }
            minC = clamp(meanC + axis * tMin, vec4(0.0), vec4(255.0));
            maxC = clamp(meanC + axis * tMax, vec4(0.0), vec4(255.0));
        }
    }

    // Quantize endpoints to 8-bit, then derive 7-bit endpoints + optimal shared p-bit per endpoint
    ivec4 e0i = ivec4(round(minC));
    ivec4 e1i = ivec4(round(maxC));

    uint p0 = uint(((e0i.r & 1) + (e0i.g & 1) + (e0i.b & 1) + (e0i.a & 1)) >= 2);
    uint p1 = uint(((e1i.r & 1) + (e1i.g & 1) + (e1i.b & 1) + (e1i.a & 1)) >= 2);

    uvec4 ep0_7 = uvec4(clamp(e0i, ivec4(0), ivec4(255))) >> 1u;
    uvec4 ep1_7 = uvec4(clamp(e1i, ivec4(0), ivec4(255))) >> 1u;

    vec4 q0 = vec4((ep0_7 << 1u) | uvec4(p0));
    vec4 q1 = vec4((ep1_7 << 1u) | uvec4(p1));

    vec4 dir = q1 - q0;
    float denom = dot(dir, dir);
    float invDenom = (denom > 1e-5) ? (1.0 / denom) : 0.0;

    uint idx[16];
    for (int k = 0; k < 16; ++k)
    {
        float t = clamp(dot(px[k] - q0, dir) * invDenom, 0.0, 1.0);
        uint best = uint(clamp(round(t * 15.0), 0.0, 15.0));
        // Local neighbor refinement against exact BC7 4-bit weights
        vec4 cBest = mix(q0, q1, BC7_WEIGHTS4[best]);
        vec4 dBest = px[k] - cBest;
        float errBest = dot(dBest, dBest);
        if (best > 0u)
        {
            vec4 dL = px[k] - mix(q0, q1, BC7_WEIGHTS4[best - 1u]);
            float errL = dot(dL, dL);
            if (errL < errBest) { errBest = errL; best = best - 1u; }
        }
        if (best < 15u)
        {
            vec4 dR = px[k] - mix(q0, q1, BC7_WEIGHTS4[best + 1u]);
            float errR = dot(dR, dR);
            if (errR < errBest) { best = best + 1u; }
        }
        idx[k] = best;
    }

    // Ensure anchor index 0 has MSB == 0 (value 0..7)
    if (idx[0] >= 8u)
    {
        uvec4 tmpE = ep0_7; ep0_7 = ep1_7; ep1_7 = tmpE;
        uint tmpP = p0; p0 = p1; p1 = tmpP;
        for (int k = 0; k < 16; ++k)
        {
            idx[k] = 15u - idx[k];
        }
    }

    uvec4 blk = uvec4(0u);
    putBits(blk,  0u, 7u, 0x40u); // Mode 6
    putBits(blk,  7u, 7u, ep0_7.r);
    putBits(blk, 14u, 7u, ep1_7.r);
    putBits(blk, 21u, 7u, ep0_7.g);
    putBits(blk, 28u, 7u, ep1_7.g);
    putBits(blk, 35u, 7u, ep0_7.b);
    putBits(blk, 42u, 7u, ep1_7.b);
    putBits(blk, 49u, 7u, ep0_7.a);
    putBits(blk, 56u, 7u, ep1_7.a);
    putBits(blk, 63u, 1u, p0);
    putBits(blk, 64u, 1u, p1);
    putBits(blk, 65u, 3u, idx[0]);

    uint bitPos = 68u;
    for (int k = 1; k < 16; ++k)
    {
        putBits(blk, bitPos, 4u, idx[k]);
        bitPos += 4u;
    }

    imageStore(uOutBlocks, blkCoord, blk);
}
)GLSL";

    bool ensureProgram()
    {
        if (sBC7Program != 0)
        {
            return true;
        }
        GLuint cs = glCreateShader(GL_COMPUTE_SHADER);
        if (!cs) return false;
        glShaderSource(cs, 1, &sBC7ComputeSource, nullptr);
        glCompileShader(cs);
        GLint ok = 0;
        glGetShaderiv(cs, GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            char log[1024] = {};
            glGetShaderInfoLog(cs, sizeof(log), nullptr, log);
            LL_WARNS("LLBC7Compressor") << "BC7 compute shader compile failed: " << log << LL_ENDL;
            glDeleteShader(cs);
            return false;
        }
        GLuint prog = glCreateProgram();
        glAttachShader(prog, cs);
        glLinkProgram(prog);
        glDeleteShader(cs);
        glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok)
        {
            char log[1024] = {};
            glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
            LL_WARNS("LLBC7Compressor") << "BC7 compute program link failed: " << log << LL_ENDL;
            glDeleteProgram(prog);
            return false;
        }
        sBC7Program = prog;
        sLocMip = glGetUniformLocation(sBC7Program, "uMipLevel");
        sLocSz  = glGetUniformLocation(sBC7Program, "uMipSize");
        LL_INFOS("LLBC7Compressor") << "Initialized OpenGL 4.3 GPU Compute BC7 Mode-6 encoder." << LL_ENDL;
        return true;
    }
}

bool LLBC7Compressor::isSupported()
{
    if (sSupportedState >= 0)
    {
        return sSupportedState == 1;
    }

    if (!glDispatchCompute || !glCopyImageSubData || !glBindImageTexture || !glMemoryBarrier || !glTexStorage2D)
    {
        sSupportedState = 0;
        return false;
    }

    bool has_bptc = false;
    GLint num_ext = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &num_ext);
    for (GLint i = 0; i < num_ext; ++i)
    {
        const char* ext = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (ext && (strcmp(ext, "GL_ARB_texture_compression_bptc") == 0 || strcmp(ext, "GL_EXT_texture_compression_bptc") == 0))
        {
            has_bptc = true;
            break;
        }
    }

    if (!has_bptc)
    {
        LL_INFOS("LLBC7Compressor") << "ARB_texture_compression_bptc not supported; GPU BC7 disabled." << LL_ENDL;
        sSupportedState = 0;
        return false;
    }

    sSupportedState = ensureProgram() ? 1 : 0;
    return sSupportedState == 1;
}

bool LLBC7Compressor::compress2D(
    LLGLuint dst_tex_name,
    S32 width,
    S32 height,
    LLGLenum src_format,
    const U8* data_in,
    bool generate_mips,
    S32& out_mip_levels)
{
    if (!data_in || dst_tex_name == 0 || width < 4 || height < 4 || (width & 3) != 0 || (height & 3) != 0)
    {
        return false;
    }
    if (src_format != GL_RGBA && src_format != GL_RGB)
    {
        return false;
    }
    if (!isSupported())
    {
        return false;
    }

    // Save minimal GL state we touch
    GLint prev_prog = 0;
    GLint prev_active_unit = 0;
    GLint prev_tex0 = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prev_prog);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_active_unit);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex0);

    // 1. Pick size-keyed immutable ping-pong scratch source texture + ring PBO/output slot
    const U32 slot_idx = (sScratchRingCursor++) & (SCRATCH_RING_SIZE - 1u);
    ScratchOutSlot& out_slot = sScratchOutPool[slot_idx];

    S32 num_mips = 1;
    if (generate_mips)
    {
        S32 max_dim = std::max(width, height);
        while (max_dim > 1)
        {
            max_dim >>= 1;
            ++num_mips;
        }
    }
    out_mip_levels = num_mips;

    const U64 size_key = (static_cast<U64>(static_cast<U32>(width)) << 32) | static_cast<U64>(static_cast<U32>(height));
    ScratchSrcBucket& bucket = sScratchSrcBuckets[size_key];
    const U32 ping = (bucket.cursor++) & 1u;
    if (bucket.tex[ping] == 0)
    {
        S32 full_mips = 1;
        for (S32 d = std::max(width, height); d > 1; d >>= 1) ++full_mips;
        bucket.levels = full_mips;
        glGenTextures(1, &bucket.tex[ping]);
        glBindTexture(GL_TEXTURE_2D, bucket.tex[ping]);
        glTexStorage2D(GL_TEXTURE_2D, full_mips, GL_RGBA8, width, height);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    else
    {
        glBindTexture(GL_TEXTURE_2D, bucket.tex[ping]);
    }
    const GLuint src_tex = bucket.tex[ping];

    // Stage via orphaned PBO so glTexSubImage2D + glGenerateMipmap never stall waiting on CPU memory copy
    if (sUploadPBO[slot_idx] == 0)
    {
        glGenBuffers(1, &sUploadPBO[slot_idx]);
    }
    GLint prev_pbo = 0;
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &prev_pbo);
    const GLsizeiptr upload_bytes = static_cast<GLsizeiptr>(width) * static_cast<GLsizeiptr>(height)
        * (src_format == GL_RGBA ? 4 : 3);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, sUploadPBO[slot_idx]);
    glBufferData(GL_PIXEL_UNPACK_BUFFER, upload_bytes, data_in, GL_STREAM_DRAW);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, src_format, GL_UNSIGNED_BYTE, nullptr);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(prev_pbo));

    if (generate_mips)
    {
        glGenerateMipmap(GL_TEXTURE_2D);
    }

    // 2. Ensure ring slot's mipmapped RGBA32UI scratch texture fits all mip levels concurrently
    const S32 req_dim = std::max((width + 3) >> 2, (height + 3) >> 2);
    if (out_slot.tex == 0 || out_slot.dim < req_dim)
    {
        if (out_slot.tex != 0)
        {
            glDeleteTextures(1, &out_slot.tex);
        }
        S32 pow2_dim = std::max(256, out_slot.dim);
        while (pow2_dim < req_dim)
        {
            pow2_dim <<= 1;
        }
        S32 levels = 1;
        for (S32 d = pow2_dim; d > 1; d >>= 1) ++levels;
        out_slot.dim = pow2_dim;
        out_slot.levels = levels;
        glGenTextures(1, &out_slot.tex);
        glBindTexture(GL_TEXTURE_2D, out_slot.tex);
        glTexStorage2D(GL_TEXTURE_2D, levels, GL_RGBA32UI, pow2_dim, pow2_dim);
    }

    // 3. Allocate destination BC7 mipchain (mutable glCompressedTexImage2D so later scaleDown/reuploads remain compatible)
    glBindTexture(GL_TEXTURE_2D, dst_tex_name);
    S32 mw = width;
    S32 mh = height;
    for (S32 mip = 0; mip < num_mips; ++mip)
    {
        const S32 bw = std::max(1, (mw + 3) >> 2);
        const S32 bh = std::max(1, (mh + 3) >> 2);
        const GLsizei byte_size = static_cast<GLsizei>(bw * bh * 16);
        glCompressedTexImage2D(GL_TEXTURE_2D, mip, GL_COMPRESSED_RGBA_BPTC_UNORM, mw, mh, 0, byte_size, nullptr);
        mw = std::max(1, mw >> 1);
        mh = std::max(1, mh >> 1);
    }

    // 4. Batch-dispatch BC7 compute shader across distinct mip levels of out_slot.tex with ONE barrier
    glUseProgram(sBC7Program);
    glBindTexture(GL_TEXTURE_2D, src_tex);

    const S32 batched_mips = std::min(num_mips, out_slot.levels);
    mw = width;
    mh = height;
    for (S32 mip = 0; mip < batched_mips; ++mip)
    {
        const S32 bw = std::max(1, (mw + 3) >> 2);
        const S32 bh = std::max(1, (mh + 3) >> 2);
        glBindImageTexture(0, out_slot.tex, mip, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32UI);
        glUniform1i(sLocMip, mip);
        glUniform2i(sLocSz, mw, mh);
        glDispatchCompute(static_cast<GLuint>((bw + 7) >> 3), static_cast<GLuint>((bh + 7) >> 3), 1u);
        mw = std::max(1, mw >> 1);
        mh = std::max(1, mh >> 1);
    }

    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT);

    mw = width;
    mh = height;
    for (S32 mip = 0; mip < batched_mips; ++mip)
    {
        const S32 bw = std::max(1, (mw + 3) >> 2);
        const S32 bh = std::max(1, (mh + 3) >> 2);
        glCopyImageSubData(
            out_slot.tex, GL_TEXTURE_2D, mip, 0, 0, 0,
            dst_tex_name, GL_TEXTURE_2D, mip, 0, 0, 0,
            bw, bh, 1);
        mw = std::max(1, mw >> 1);
        mh = std::max(1, mh >> 1);
    }

    // Handle any trailing 1x1 mips (2x2 and 1x1 on full mipchains) using the 1x1 tail level
    for (S32 mip = batched_mips; mip < num_mips; ++mip)
    {
        glBindImageTexture(0, out_slot.tex, out_slot.levels - 1, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32UI);
        glUniform1i(sLocMip, mip);
        glUniform2i(sLocSz, mw, mh);
        glDispatchCompute(1u, 1u, 1u);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT);
        glCopyImageSubData(
            out_slot.tex, GL_TEXTURE_2D, out_slot.levels - 1, 0, 0, 0,
            dst_tex_name, GL_TEXTURE_2D, mip, 0, 0, 0,
            1, 1, 1);
        mw = std::max(1, mw >> 1);
        mh = std::max(1, mh >> 1);
    }

    // Restore GL state
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prev_tex0));
    glActiveTexture(static_cast<GLenum>(prev_active_unit));
    glUseProgram(static_cast<GLuint>(prev_prog));
    return true;
}

bool LLBC7Compressor::downscaleBC7(
    LLGLuint& tex_name,
    S32 src_width,
    S32 src_height,
    S32 src_mip_start,
    S32 dst_width,
    S32 dst_height,
    S32 dst_mip_levels)
{
    if (!glCopyImageSubData || tex_name == 0 || src_mip_start <= 0 || dst_width < 4 || dst_height < 4)
    {
        return false;
    }

    GLuint new_tex = 0;
    glGenTextures(1, &new_tex);
    if (!new_tex) return false;

    GLint prev_tex = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
    glBindTexture(GL_TEXTURE_2D, new_tex);

    S32 mw = dst_width;
    S32 mh = dst_height;
    for (S32 mip = 0; mip < dst_mip_levels; ++mip)
    {
        const S32 bw = std::max(1, (mw + 3) >> 2);
        const S32 bh = std::max(1, (mh + 3) >> 2);
        const GLsizei byte_size = static_cast<GLsizei>(bw * bh * 16);
        glCompressedTexImage2D(GL_TEXTURE_2D, mip, GL_COMPRESSED_RGBA_BPTC_UNORM, mw, mh, 0, byte_size, nullptr);

        // For compressed->compressed glCopyImageSubData, srcWidth/srcHeight are in TEXELS
        // (multiple of 4 for mip >= 4, or exact mip dimension for 2x2 / 1x1 mips)
        glCopyImageSubData(
            tex_name, GL_TEXTURE_2D, src_mip_start + mip, 0, 0, 0,
            new_tex,  GL_TEXTURE_2D, mip, 0, 0, 0,
            mw, mh, 1);

        mw = std::max(1, mw >> 1);
        mh = std::max(1, mh >> 1);
    }

    glDeleteTextures(1, &tex_name);
    tex_name = new_tex;
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prev_tex));
    return true;
}

void LLBC7Compressor::cleanupGL()
{
    if (sBC7Program) { glDeleteProgram(sBC7Program); sBC7Program = 0; }
    sLocMip = -1;
    sLocSz = -1;
    for (auto& kv : sScratchSrcBuckets)
    {
        for (U32 j = 0; j < 2; ++j)
        {
            if (kv.second.tex[j]) { glDeleteTextures(1, &kv.second.tex[j]); }
        }
    }
    sScratchSrcBuckets.clear();
    for (U32 i = 0; i < SCRATCH_RING_SIZE; ++i)
    {
        if (sScratchOutPool[i].tex) { glDeleteTextures(1, &sScratchOutPool[i].tex); sScratchOutPool[i] = {}; }
        if (sUploadPBO[i]) { glDeleteBuffers(1, &sUploadPBO[i]); sUploadPBO[i] = 0; }
    }
    sScratchRingCursor = 0;
    sSupportedState = -1;
}
