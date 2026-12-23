/**
 * @file llprofiler.h
 * @brief Wrapper for Tracy and/or other profilers
 *
 * $LicenseInfo:firstyear=2021&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2021, Linden Research, Inc.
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

#ifndef LL_PROFILER_H
#define LL_PROFILER_H

// If you use the default macros LL_PROFILE_ZONE_SCOPED and LL_PROFILE_ZONE_NAMED to profile code ...
//
//     void foo()
//     {
//         LL_PROFILE_ZONE_SCOPED;
//         :
//
//         {
//             LL_PROFILE_ZONE_NAMED("widget bar");
//             :
//         }
//         {
//             LL_PROFILE_ZONE_NAMED("widget qux");
//             :
//         }
//     }
//
// ... please be aware that ALL these will show up in a Tracy capture which can quickly exhaust memory.
// Instead, use LL_PROFILE_ZONE_SCOPED_CATEGORY_* and LL_PROFILE_ZONE_NAMED_CATEGORY_* to profile code ...
//
//     void foo()
//     {
//         LL_PROFILE_ZONE_SCOPED_CATEGORY_UI;
//         :
//
//         {
//             LL_PROFILE_ZONE_NAMED_CATEGORY_UI("widget bar");
//             :
//         }
//         {
//             LL_PROFILE_ZONE_NAMED_CATEGORY_UI("widget qux");
//             :
//         }
//     }
//
// ... as these can be selectively turned on/off.  This will minimize memory usage and visual clutter in a Tracy capture.
// See llprofiler_categories.h for more details on profiling categories.

#define LL_PROFILER_CONFIG_NONE             0  // No profiling
#define LL_PROFILER_CONFIG_FAST_TIMER       1  // Profiling on: Only Fast Timers
#define LL_PROFILER_CONFIG_TRACY            2  // Profiling on: Only Tracy
#define LL_PROFILER_CONFIG_TRACY_FAST_TIMER 3  // Profiling on: Fast Timers + Tracy

#ifndef LL_PROFILER_CONFIGURATION
#define LL_PROFILER_CONFIGURATION           LL_PROFILER_CONFIG_FAST_TIMER
#endif

// <FS:Beq> We use the active flag to control deferred profiling. 
// It is functionally separate to the (poorly named) gProfilerEnabled flag
namespace LLProfiler 
{
    extern bool active;
}
// </FS:Beq>

#if defined(LL_PROFILER_CONFIGURATION) && (LL_PROFILER_CONFIGURATION > LL_PROFILER_CONFIG_NONE)
    #if LL_PROFILER_CONFIGURATION == LL_PROFILER_CONFIG_TRACY || LL_PROFILER_CONFIGURATION == LL_PROFILER_CONFIG_TRACY_FAST_TIMER
    #include "llpreprocessor.h"

#if defined(LL_GNUC) && GCC_VERSION >= 130000
#   pragma GCC diagnostic push
#   pragma GCC diagnostic ignored "-Wnonnull"
#endif
        #include "tracy/Tracy.hpp"
#if defined(LL_GNUC) && GCC_VERSION >= 130000
#   pragma GCC diagnostic push
#endif
// <FS:Beq> Fixed mutual exclusion issues with RAM and GPU. NOTE: This might still break on Apple in which case we'll need to restrict that platform
        //// GPU Mutually exclusive with detailed memory tracing
        // #define LL_PROFILER_ENABLE_TRACY_OPENGL 0
        #define LL_PROFILER_ENABLE_TRACY_MEMORY 0
        #define LL_PROFILER_ENABLE_TRACY_OPENGL 1

        // Enable RenderDoc labeling
        //#define LL_PROFILER_ENABLE_RENDER_DOC 0

    #endif

    #if LL_PROFILER_CONFIGURATION == LL_PROFILER_CONFIG_TRACY
        #define LL_PROFILER_FRAME_END                   FrameMark;
        // <FS:Beq> Note: this threadlocal forces memory colelction enabled from the start. It conflicts with deferred profiling.
        #define LL_PROFILER_SET_THREAD_NAME( name )     tracy::SetThreadName( name );
        // </FS:Beq>
        #define LL_PROFILER_THREAD_BEGIN(name)          FrameMarkStart( name ); // C string
        #define LL_PROFILER_THREAD_END(name)            FrameMarkEnd( name );   // C string
        // <FS:Beq> revert change that obscures custom FTM zones. We may want to may FTM Zones unique in future.
        // #define LL_RECORD_BLOCK_TIME(name)              ZoneScoped // Want descriptive names; was: ZoneNamedN( ___tracy_scoped_zone, #name, LLProfiler::active );
        #define LL_RECORD_BLOCK_TIME(name)              ZoneNamedN( ___tracy_scoped_zone, #name, LLProfiler::active );
        // </FS:Beq>

        // <FS:Beq>
        // #define LL_PROFILE_ZONE_NAMED(name)             ZoneNamedN( ___tracy_scoped_zone, name, true )
        // #define LL_PROFILE_ZONE_NAMED_COLOR(name,color) ZoneNamedNC( ___tracy_scopped_zone, name, color, true ) // RGB
        // #define LL_PROFILE_ZONE_SCOPED                  ZoneScoped
        #define LL_PROFILE_ZONE_NAMED(name)             ZoneNamedN( ___tracy_scoped_zone, name, LLProfiler::active );
        #define LL_PROFILE_ZONE_NAMED_COLOR(name,color) ZoneNamedNC( ___tracy_scopped_zone, name, color, LLProfiler::active ); // RGB
        #define LL_PROFILE_ZONE_SCOPED                  ZoneNamed( ___tracy_scoped_zone, LLProfiler::active ); // <FS:Beq/> Enable deferred collection through filters
        // </FS:Beq>

        #define LL_PROFILE_ZONE_NUM( val )              ZoneValue( val );
        #define LL_PROFILE_ZONE_TEXT( text, size )      ZoneText( text, size );

        #define LL_PROFILE_ZONE_ERR(name)               LL_PROFILE_ZONE_NAMED_COLOR( name, 0XFF0000  )  // RGB yellow
        #define LL_PROFILE_ZONE_INFO(name)              LL_PROFILE_ZONE_NAMED_COLOR( name, 0X00FFFF  )  // RGB cyan
        #define LL_PROFILE_ZONE_WARN(name)              LL_PROFILE_ZONE_NAMED_COLOR( name, 0x0FFFF00 )  // RGB red

        #define LL_PROFILE_MUTEX(type, varname)                     TracyLockable(type, varname)
        #define LL_PROFILE_MUTEX_NAMED(type, varname, desc)         TracyLockableN(type, varname, desc)
        #define LL_PROFILE_MUTEX_SHARED(type, varname)              TracySharedLockable(type, varname)
        #define LL_PROFILE_MUTEX_SHARED_NAMED(type, varname, desc)  TracySharedLockableN(type, varname, desc)
        #define LL_PROFILE_MUTEX_LOCK(varname) { auto& mutex = varname; LockMark(mutex); }

        // <FS:Beq> Additional FS Tracy macros
        #define LL_PROFILE_ZONE_COLOR(color)            ZoneNamedC( ___tracy_scoped_zone, color, LLProfiler::active );
        #define LL_PROFILE_PLOT( name, value )          TracyPlot( name, value);
        #define LL_PROFILE_PLOT_CONFIG_SQUARE(name)     TracyPlotConfig(name, tracy::PlotFormatType::Number, true, false, 0);
        #define LL_PROFILE_IS_CONNECTED                 TracyIsConnected
        // </FS:Beq>
    #endif
    #if LL_PROFILER_CONFIGURATION == LL_PROFILER_CONFIG_FAST_TIMER
        #define LL_PROFILER_FRAME_END
        #define LL_PROFILER_SET_THREAD_NAME( name )     (void)(name);
        #define LL_PROFILER_THREAD_BEGIN(name)          (void)(name); // Not supported
        #define LL_PROFILER_THREAD_END(name)            (void)(name); // Not supported

        #define LL_RECORD_BLOCK_TIME(name)                                                                  const LLTrace::BlockTimer& LL_GLUE_TOKENS(block_time_recorder, __LINE__)(LLTrace::timeThisBlock(name)); (void)LL_GLUE_TOKENS(block_time_recorder, __LINE__);
        #define LL_PROFILE_ZONE_NAMED(name)             // LL_PROFILE_ZONE_NAMED is a no-op when Tracy is disabled
        #define LL_PROFILE_ZONE_NAMED_COLOR(name,color) // LL_PROFILE_ZONE_NAMED_COLOR is a no-op when Tracy is disabled
        #define LL_PROFILE_ZONE_SCOPED                  // LL_PROFILE_ZONE_SCOPED is a no-op when Tracy is disabled

        #define LL_PROFILE_ZONE_NUM( val )              (void)( val );                // Not supported
        #define LL_PROFILE_ZONE_TEXT( text, size )      (void)( text ); void( size ); // Not supported

        #define LL_PROFILE_ZONE_ERR(name)               (void)(name); // Not supported
        #define LL_PROFILE_ZONE_INFO(name)              (void)(name); // Not supported
        #define LL_PROFILE_ZONE_WARN(name)              (void)(name); // Not supported

        #define LL_PROFILE_MUTEX(type, varname) type varname
        #define LL_PROFILE_MUTEX_NAMED(type, varname, desc) type varname
        #define LL_PROFILE_MUTEX_SHARED(type, varname) type varname
        #define LL_PROFILE_MUTEX_SHARED_NAMED(type, varname, desc) type varname
        #define LL_PROFILE_MUTEX_LOCK(varname) // LL_PROFILE_MUTEX_LOCK is a no-op when Tracy is disabled

        // <FS:Beq> Additional FS Tracy macros
        #define LL_PROFILE_ZONE_COLOR(color)
        #define LL_PROFILE_PLOT( name, value )
        #define LL_PROFILE_PLOT_CONFIG_SQUARE(name)
        #define LL_PROFILE_IS_CONNECTED
        // </FS:Beq>
    #endif
    #if LL_PROFILER_CONFIGURATION == LL_PROFILER_CONFIG_TRACY_FAST_TIMER
        #define LL_PROFILER_FRAME_END                   FrameMark;
        #define LL_PROFILER_SET_THREAD_NAME( name )     tracy::SetThreadName( name );
        #define LL_PROFILER_THREAD_BEGIN(name)          FrameMarkStart( name ); // C string
        #define LL_PROFILER_THREAD_END(name)            FrameMarkEnd( name );   // C string

        // <FS:Beq> revert change that obscures custom FTM zones.
        // #define LL_RECORD_BLOCK_TIME(name)              ZoneScoped                                          const LLTrace::BlockTimer& LL_GLUE_TOKENS(block_time_recorder, __LINE__)(LLTrace::timeThisBlock(name)); (void)LL_GLUE_TOKENS(block_time_recorder, __LINE__);
        #define LL_RECORD_BLOCK_TIME(name)              ZoneNamedN( ___tracy_scoped_zone, #name, LLProfiler::active );    const LLTrace::BlockTimer& LL_GLUE_TOKENS(block_time_recorder, __LINE__)(LLTrace::timeThisBlock(name)); (void)LL_GLUE_TOKENS(block_time_recorder, __LINE__);
        // </FS:Beq>
        // <FS:Beq>
        // #define LL_PROFILE_ZONE_NAMED(name)             ZoneNamedN( ___tracy_scoped_zone, name, true )
        // #define LL_PROFILE_ZONE_NAMED_COLOR(name,color) ZoneNamedNC( ___tracy_scopped_zone, name, color, true ) // RGB
        // #define LL_PROFILE_ZONE_SCOPED                  ZoneScoped
        #define LL_PROFILE_ZONE_NAMED(name)             ZoneNamedN( ___tracy_scoped_zone, name, LLProfiler::active );
        #define LL_PROFILE_ZONE_NAMED_COLOR(name,color) ZoneNamedNC( ___tracy_scopped_zone, name, color, LLProfiler::active ); // RGB
        #define LL_PROFILE_ZONE_SCOPED                  ZoneNamed( ___tracy_scoped_zone, LLProfiler::active ); // <FS:Beq/> Enable deferred collection through filters
        // </FS:Beq>

        #define LL_PROFILE_ZONE_NUM( val )              ZoneValue( val );
        #define LL_PROFILE_ZONE_TEXT( text, size )      ZoneText( text, size );

        #define LL_PROFILE_ZONE_ERR(name)               LL_PROFILE_ZONE_NAMED_COLOR( name, 0XFF0000  )  // RGB yellow
        #define LL_PROFILE_ZONE_INFO(name)              LL_PROFILE_ZONE_NAMED_COLOR( name, 0X00FFFF  )  // RGB cyan
        #define LL_PROFILE_ZONE_WARN(name)              LL_PROFILE_ZONE_NAMED_COLOR( name, 0x0FFFF00 )  // RGB red

        #define LL_PROFILE_MUTEX(type, varname)                     TracyLockable(type, varname)
        #define LL_PROFILE_MUTEX_NAMED(type, varname, desc)         TracyLockableN(type, varname, desc)
        #define LL_PROFILE_MUTEX_SHARED(type, varname)              TracySharedLockable(type, varname)
        #define LL_PROFILE_MUTEX_SHARED_NAMED(type, varname, desc)  TracySharedLockableN(type, varname, desc)
        #define LL_PROFILE_MUTEX_LOCK(varname) { auto& mutex = varname; LockMark(mutex); } // see https://github.com/wolfpld/tracy/issues/575

        // <FS:Beq> Additional FS Tracy macros
        #define LL_PROFILE_ZONE_COLOR(color)            ZoneNamedC( ___tracy_scoped_zone, color, LLProfiler::active );
        #define LL_PROFILE_PLOT( name, value )          TracyPlot( name, value);
        #define LL_PROFILE_PLOT_CONFIG_SQUARE(name)     TracyPlotConfig(name, tracy::PlotFormatType::Number, true, false, 0);
        #define LL_PROFILE_IS_CONNECTED                 TracyIsConnected
        // </FS:Beq>
    #endif
#else
    #define LL_PROFILER_FRAME_END
    #define LL_PROFILER_SET_THREAD_NAME(name)
    #define LL_PROFILER_THREAD_BEGIN(name)
    #define LL_PROFILER_THREAD_END(name)

    #define LL_RECORD_BLOCK_TIME(name)
    #define LL_PROFILE_ZONE_NAMED(name)
    #define LL_PROFILE_ZONE_NAMED_COLOR(name,color)
    #define LL_PROFILE_ZONE_SCOPED

    #define LL_PROFILE_ZONE_NUM(val)
    #define LL_PROFILE_ZONE_TEXT(text, size)

    #define LL_PROFILE_ZONE_ERR(name)
    #define LL_PROFILE_ZONE_INFO(name)
    #define LL_PROFILE_ZONE_WARN(name)

    // <FS:Ansariel> Additional FS Tracy macros
    #define LL_PROFILE_ZONE_COLOR(color)
    #define LL_PROFILE_PLOT( name, value )
    #define LL_PROFILE_PLOT_CONFIG_SQUARE(name)
    #define LL_PROFILE_IS_CONNECTED
    // </FS:Ansariel>
#endif // LL_PROFILER

#if LL_PROFILER_ENABLE_TRACY_OPENGL
#define LL_PROFILE_GPU_ZONE(name)         TracyGpuZone(name);
#define LL_PROFILE_GPU_ZONEC(name,color)  TracyGpuZoneC(name,color);
#define LL_PROFILER_GPU_COLLECT           TracyGpuCollect;
#define LL_PROFILER_GPU_CONTEXT           TracyGpuContext;
#define LL_PROFILER_GPU_CONTEXT_NS(name, size)           TracyGpuContext;TracyGpuContextName(name,size);
#define LL_PROFILER_GPU_CONTEXT_NAMED     TracyGpuContextName
#else
#include <atomic>
namespace LLProfiler
{
    // Optional GL debug-group hooks (glPushDebugGroup / glPopDebugGroup) that label render passes for
    // external GPU timeline tools. gpuLabelPush is null while disabled (one relaxed load per zone).
    // gpuLabelPop is never cleared once installed so scopes opened before a disable still pop cleanly.
    using GpuLabelPushFn = bool (*)(const char* name);
    using GpuLabelPopFn  = void (*)();
    inline std::atomic<GpuLabelPushFn> gpuLabelPush{ nullptr };
    inline std::atomic<GpuLabelPopFn>  gpuLabelPop{ nullptr };

    class GpuLabelScope
    {
    public:
        explicit GpuLabelScope(const char* name)
        {
            GpuLabelPushFn push = gpuLabelPush.load(std::memory_order_relaxed);
            mPushed = push != nullptr && push(name);
        }
        ~GpuLabelScope()
        {
            if (mPushed)
            {
                gpuLabelPop.load(std::memory_order_relaxed)();
            }
        }
        GpuLabelScope(const GpuLabelScope&) = delete;
        GpuLabelScope& operator=(const GpuLabelScope&) = delete;
    private:
        bool mPushed = false;
    };
}
#define LL_GPU_LABEL_CAT_IMPL(a, b) a##b
#define LL_GPU_LABEL_CAT(a, b)      LL_GPU_LABEL_CAT_IMPL(a, b)
#define LL_PROFILE_GPU_ZONE(name)           LLProfiler::GpuLabelScope LL_GPU_LABEL_CAT(ll_gpu_label_scope_, __LINE__)(name);
#define LL_PROFILE_GPU_ZONEC(name,color)    LLProfiler::GpuLabelScope LL_GPU_LABEL_CAT(ll_gpu_label_scope_, __LINE__)(name); (void)color;
#define LL_PROFILER_GPU_COLLECT
#define LL_PROFILER_GPU_CONTEXT
#define LL_PROFILER_GPU_CONTEXT_NAMED(name) (void)name;
#define LL_PROFILER_GPU_CONTEXT_NS(name, size)           (void)name;(void)size;
#endif // LL_PROFILER_ENABLE_TRACY_OPENGL

#if LL_PROFILER_CONFIGURATION >= LL_PROFILER_CONFIG_TRACY
#define LL_PROFILE_ALLOC(ptr, size)             TracyAlloc(ptr, size);
#define LL_PROFILE_FREE(ptr)                    TracyFree(ptr);
#else
#define LL_PROFILE_ALLOC(ptr, size)             (void)(ptr); (void)(size);
#define LL_PROFILE_FREE(ptr)                    (void)(ptr);
#endif

#if LL_PROFILER_ENABLE_RENDER_DOC
#define LL_LABEL_OBJECT_GL(type, name, length, label) glObjectLabel(type, name, length, label);
#else
#define LL_LABEL_OBJECT_GL(type, name, length, label)
#endif

#include "llprofilercategories.h"

#endif // LL_PROFILER_H
