#ifndef LL_LLBC7COMPRESSOR_H
#define LL_LLBC7COMPRESSOR_H

#include "llgltypes.h"

#ifndef GL_COMPRESSED_RGBA_BPTC_UNORM
#define GL_COMPRESSED_RGBA_BPTC_UNORM 0x8E8C
#endif

// Real-time OpenGL 4.3 GPU Compute BC7 (Mode 6) Texture Compressor.
// Compresses RGBA8 / RGB8 2D textures + full mipchain on the GPU into
// GL_COMPRESSED_RGBA_BPTC_UNORM (1 byte/pixel = 4x lower VRAM, zero CPU readback).
class LLBC7Compressor
{
public:
    // Returns true if the active OpenGL context supports Compute Shaders,
    // glCopyImageSubData, and ARB_texture_compression_bptc.
    static bool isSupported();

    // Compresses `data_in` (width x height, format `src_format` = GL_RGBA or GL_RGB,
    // type GL_UNSIGNED_BYTE) into `dst_tex_name` as GL_COMPRESSED_RGBA_BPTC_UNORM.
    // Generates mipmaps on the GPU when `generate_mips` is true and sets `out_mip_levels`.
    // Returns true on success; on false, caller falls back to standard uncompressed upload.
    static bool compress2D(
        LLGLuint dst_tex_name,
        S32 width,
        S32 height,
        LLGLenum src_format,
        const U8* data_in,
        bool generate_mips,
        S32& out_mip_levels);

    // Downscales an existing BC7-compressed texture by copying lower mip levels
    // directly into a caller-allocated BC7 texture via glCopyImageSubData (zero decompression).
    static bool downscaleBC7(
        LLGLuint src_tex_name,
        LLGLuint dst_tex_name,
        S32 src_mip_levels,
        S32 src_mip_start,
        S32 dst_width,
        S32 dst_height,
        bool generate_mips,
        S32& out_dst_mip_levels);

    static void cleanupGL();

    // Lightweight diagnostic counters (lock-free atomics)
    static U64 getCompressCount();
    static U64 getCompressErrorCount();
    static U64 getDownscaleCount();
    static U64 getDownscaleErrorCount();
    static U32 getLastGLError();
};

#endif // LL_LLBC7COMPRESSOR_H
