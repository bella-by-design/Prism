#include "llviewerprecompiledheaders.h"

#include "prismmcplisteners.h"
#include "prismmcpbridge.h"

#include "fscommon.h"
#include "fsfloaterim.h"
#include "fsnearbychathub.h"
#include "lggcontactsets.h"
#include "llagent.h"
#include "llagentcamera.h"
#include "llagentui.h"
#include "llappviewer.h"
#include "llassetstorage.h"
#include "llavataractions.h"
#include "llavatarname.h"
#include "llavatarnamecache.h"
#include "llavatarpropertiesprocessor.h"
#include "llbc7compressor.h"
#include "llcallingcard.h"
#include "llcharacter.h"
#include "llchat.h"
#include "llcorehttputil.h"
#include "llcoros.h"
#include "lldate.h"
#include "lleventapi.h"
#include "llevents.h"
#include "lleventtimer.h"
#include "llfilesystem.h"
#include "llfloaterperms.h"
#include "llfloaterreg.h"
#include "llgiveinventory.h"
#include "llgl.h"
#include "llgroupactions.h"
#include "llgroupmgr.h"
#include "llhudtext.h"
#include "llimagegl.h"
#include "llimview.h"
#include "llinventorydefines.h"
#include "llinventoryfunctions.h"
#include "llinventorymodel.h"
#include "lllogchat.h"
#include "llnotecard.h"
#include "llnotifications.h"
#include "llnotificationsutil.h"
#include "llparcel.h"
#include "llpreviewscript.h"
#include "llregex.h"
#include "llsdjson.h"
#include "llsdutil.h"
#include "llsdutil_math.h"
#include "llselectmgr.h"
#include "llslurl.h"
#include "lltextureentry.h"
#include "lltimer.h"
#include "lluri.h"
#include "lluuid.h"
#include "llvertexbuffer.h"
#include "llviewerassetstorage.h"
#include "llviewerassettype.h"
#include "llviewerassetupload.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewerdisplay.h"
#include "llviewerinventory.h"
#include "llviewermessage.h"
#include "llviewernetwork.h"
#include "llviewerobject.h"
#include "llviewerobjectlist.h"
#include "llviewerparcelmgr.h"
#include "llviewerregion.h"
#include "llviewerstats.h"
#include "llviewerwindow.h"
#include "llvoavatar.h"
#include "llvoinventorylistener.h"
#include "llvolumemessage.h"
#include "llworld.h"
#include "pipeline.h"
#include "rlvactions.h"
#include "rlvcommon.h"
#include "rlvdefines.h"
#include "rlvhandler.h"
#include "rlvhelper.h"
#include "roles_constants.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <deque>
#include <functional>
#include <memory>
#include <numeric>
#include <set>
#include <sstream>
#include <vector>

extern bool gShaderProfileFrame;
extern F64 gPrismIdleNonAvatarMs;
extern F64 gPrismIdleAvPhase1Ms;
extern F64 gPrismIdleAvParallelMs;
extern F64 gPrismIdleAvPhase2Ms;

namespace
{
    static const boost::regex kLslErrorLocationPattern(R"(\((\d+), (\d+)\) : ([^:]+) : (.+))");

    struct ScriptChatRecord
    {
        std::string mTimestampUtc;
        LLUUID      mFromId;
        LLUUID      mOwnerId;
        std::string mFromName;
        S32         mChatType{ 0 };
        S32         mSourceType{ 0 };
        std::string mText;
    };

    constexpr size_t kMaxScriptChatRecords = 256;
    std::deque<ScriptChatRecord> sScriptChatBuffer;

    constexpr size_t kMaxNearbyChatRecords = 512;
    std::deque<ScriptChatRecord> sNearbyChatBuffer;

    std::vector<std::function<void(const boost::json::value&, const std::string&)>> sShaderProfileCallbacks;

    LLSD vec3ToLlsd(const LLVector3& v)
    {
        LLSD arr = LLSD::emptyArray();
        arr.append(static_cast<F64>(v.mV[0]));
        arr.append(static_cast<F64>(v.mV[1]));
        arr.append(static_cast<F64>(v.mV[2]));
        return arr;
    }

    LLSD vec3dToLlsd(const LLVector3d& v)
    {
        LLSD arr = LLSD::emptyArray();
        arr.append(v.mdV[0]);
        arr.append(v.mdV[1]);
        arr.append(v.mdV[2]);
        return arr;
    }

    LLSD quatToLlsd(const LLQuaternion& q)
    {
        LLSD arr = LLSD::emptyArray();
        arr.append(static_cast<F64>(q.mQ[0]));
        arr.append(static_cast<F64>(q.mQ[1]));
        arr.append(static_cast<F64>(q.mQ[2]));
        arr.append(static_cast<F64>(q.mQ[3]));
        return arr;
    }

    bool parseVec3(const LLSD& val, LLVector3& out)
    {
        if (val.isArray() && val.size() >= 3)
        {
            out.set(
                static_cast<F32>(val[0].asReal()),
                static_cast<F32>(val[1].asReal()),
                static_cast<F32>(val[2].asReal()));
            return true;
        }
        if (val.isMap() && val.has("x") && val.has("y") && val.has("z"))
        {
            out.set(
                static_cast<F32>(val["x"].asReal()),
                static_cast<F32>(val["y"].asReal()),
                static_cast<F32>(val["z"].asReal()));
            return true;
        }
        return false;
    }

    std::string getObjectNvString(LLViewerObject* obj, const char* key)
    {
        if (!obj)
        {
            return std::string();
        }
        LLNameValue* nv = obj->getNVPair(key);
        if (!nv)
        {
            return std::string();
        }
        const char* s = nv->getString();
        return (s && s[0] != '\0') ? std::string(s) : std::string();
    }

    LLSD formatCompilerDiagnostics(const LLSD& cb_result)
    {
        LLSD diagnostics = LLSD::emptyArray();
        if (!cb_result.has("errors") || !cb_result["errors"].isArray())
        {
            return diagnostics;
        }
        for (const auto& err : llsd::inArray(cb_result["errors"]))
        {
            const std::string raw = err.asString();
            boost::smatch match;
            LLSD diag;
            S32 line_num = 0;
            S32 col_num = 0;
            if (boost::regex_match(raw, match, kLslErrorLocationPattern) &&
                LLStringUtil::convertToS32(match[1].str(), line_num) &&
                LLStringUtil::convertToS32(match[2].str(), col_num))
            {
                diag["line"] = line_num + 1;
                diag["column"] = col_num + 1;
                diag["level"] = match[3].str();
                diag["message"] = match[4].str();
            }
            else
            {
                diag["line"] = 0;
                diag["column"] = 0;
                diag["level"] = "ERROR";
                diag["message"] = raw;
            }
            diagnostics.append(diag);
        }
        return diagnostics;
    }

    //=========================================================================
    // 1. PrismProfiler LLEventAPI
    //=========================================================================
    class PrismProfilerListener final : public LLEventAPI
    {
    public:
        PrismProfilerListener()
            : LLEventAPI("PrismProfiler", "GPU shader frame profiling, automated A/B benchmarks, and render/VRAM diagnostics")
        {
            add("captureFrameProfile",
                "Trigger a 1-frame OpenGL shader profile (GL_TIME_ELAPSED, samples, triangles, binds) and reply with the complete JSON report.",
                &PrismProfilerListener::captureFrameProfile);
            add("runABBenchmark",
                "Run an automated multi-frame A/B benchmark toggling a control setting between value_a and value_b, restoring the original setting afterward.",
                &PrismProfilerListener::runABBenchmark);
            add("getRenderDiagnostics",
                "Return GPU/OpenGL info, VRAM usage, Mega-Arena capacities, BC7 compressor/disk-cache counters, reflection probe counts, and active frame limiters.",
                &PrismProfilerListener::getRenderDiagnostics);
        }

        ~PrismProfilerListener() override
        {
            if (mBenchmarkSession)
            {
                mBenchmarkSession->abortAndRestore();
                mBenchmarkSession.reset();
            }
        }

        void captureFrameProfile(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            if (reply_pump.empty())
            {
                gShaderProfileFrame = true;
                return;
            }

            PrismMCPBridge::markReplyAsync(reply_pump, 15.0);
            sShaderProfileCallbacks.push_back(
                [reply_pump](const boost::json::value& stats, const std::string& report_path)
                {
                    LLSD reply;
                    reply["ok"] = true;
                    reply["report_path"] = report_path;
                    reply["profile"] = LlsdFromJson(stats);
                    LLEventPumps::instance().obtain(reply_pump).post(reply);
                });
            gShaderProfileFrame = true;
        }

        void getRenderDiagnostics(const LLSD& req)
        {
            Response response(LLSD(), req);

            LLSD gpu;
            gpu["vendor"] = gGLManager.mGLVendor;
            gpu["renderer"] = gGLManager.mGLRenderer;
            gpu["gl_version_string"] = gGLManager.mGLVersionString;
            gpu["gl_version"] = static_cast<F64>(gGLManager.mGLVersion);
            gpu["vram_detected_mb"] = static_cast<S32>(gGLManager.mVRAM);
            gpu["has_rigged_ssbo"] = gGLManager.mHasRiggedSSBO;
            gpu["has_bindless_texture"] = gGLManager.mHasBindlessTexture;
            gpu["has_shader_ballot"] = gGLManager.mHasShaderBallot;
            gpu["is_nvidia"] = gGLManager.mIsNVIDIA;
            gpu["is_amd"] = gGLManager.mIsAMD;
            gpu["is_intel"] = gGLManager.mIsIntel;
            response["gpu"] = gpu;

            if (gViewerWindow)
            {
                LLSD win;
                win["width_raw"] = gViewerWindow->getWindowWidthRaw();
                win["height_raw"] = gViewerWindow->getWindowHeightRaw();
                response["window"] = win;
            }

            auto packArena = [](LLVertexBuffer::eMegaArenaKind kind) -> LLSD
            {
                U32 usedV = 0, capV = 0, usedI = 0, capI = 0;
                U64 failV = 0, failI = 0;
                LLVertexBuffer::getMegaArenaStats(kind, usedV, capV, usedI, capI, failV, failI);
                LLSD m;
                m["used_verts"] = static_cast<S32>(usedV);
                m["cap_verts"] = static_cast<S32>(capV);
                m["used_indices"] = static_cast<S32>(usedI);
                m["cap_indices"] = static_cast<S32>(capI);
                m["fail_verts"] = static_cast<S32>(failV);
                m["fail_indices"] = static_cast<S32>(failI);
                return m;
            };

            LLSD arenas;
            arenas["static"] = packArena(LLVertexBuffer::MEGA_STATIC);
            arenas["rigged"] = packArena(LLVertexBuffer::MEGA_RIGGED);
            response["mega_arenas"] = arenas;

            LLSD bc7;
            bc7["supported"] = LLBC7Compressor::isSupported();
            bc7["compress_count"] = static_cast<S32>(LLBC7Compressor::getCompressCount());
            bc7["compress_errors"] = static_cast<S32>(LLBC7Compressor::getCompressErrorCount());
            bc7["downscale_count"] = static_cast<S32>(LLBC7Compressor::getDownscaleCount());
            bc7["downscale_errors"] = static_cast<S32>(LLBC7Compressor::getDownscaleErrorCount());
            bc7["disk_cache_hits"] = static_cast<S32>(LLBC7Compressor::getCacheHitCount());
            bc7["disk_cache_saves"] = static_cast<S32>(LLBC7Compressor::getCacheSaveCount());
            bc7["last_gl_error"] = static_cast<S32>(LLBC7Compressor::getLastGLError());
            response["bc7_compressor"] = bc7;

            LLSD probes;
            probes["enabled"] = LLPipeline::sReflectionProbesEnabled;
            probes["active_count"] = static_cast<S32>(gPipeline.mReflectionMapManager.probeCount());
            probes["vram_mb"] = static_cast<S32>(gPipeline.mReflectionMapManager.probeMemory());
            probes["mirrors_enabled"] = gSavedSettings.getBOOL("RenderMirrors");
            probes["ssr_enabled"] = gSavedSettings.getBOOL("RenderScreenSpaceReflections");
            response["reflection_probes"] = probes;

            LLSD limiters;
            limiters["FSLimitFramerate"] = gSavedSettings.getBOOL("FSLimitFramerate");
            limiters["FramePerSecondLimit"] = static_cast<S32>(gSavedSettings.getU32("FramePerSecondLimit"));
            limiters["RenderVSyncEnable"] = gSavedSettings.getBOOL("RenderVSyncEnable");
            limiters["BackgroundYieldTime"] = gSavedSettings.getS32("BackgroundYieldTime");
            limiters["RenderMegaDepthPrePass"] = gSavedSettings.getBOOL("RenderMegaDepthPrePass");
            limiters["PrismFastDepthCopy"] = gSavedSettings.getBOOL("PrismFastDepthCopy");
            limiters["PrismEarlyZSky"] = gSavedSettings.getBOOL("PrismEarlyZSky");
            limiters["PrismGLDebugGroups"] = gSavedSettings.getBOOL("PrismGLDebugGroups");
            response["frame_and_pipeline_settings"] = limiters;

            const PrismCpuPhaseStats cpu = prism_get_cpu_phase_averages();
            LLSD cpu_llsd;
            cpu_llsd["sample_count"] = static_cast<S32>(cpu.sample_count);
            cpu_llsd["idle_network_ui_ms"] = cpu.idle_network_ui_ms;
            cpu_llsd["idle_objectlist_ms"] = cpu.idle_objectlist_ms;
            cpu_llsd["idle_obj_non_avatar_ms"] = gPrismIdleNonAvatarMs;
            cpu_llsd["idle_obj_av_phase1_ms"] = gPrismIdleAvPhase1Ms;
            cpu_llsd["idle_obj_av_parallel_ms"] = gPrismIdleAvParallelMs;
            cpu_llsd["idle_obj_av_phase2_ms"] = gPrismIdleAvPhase2Ms;
            cpu_llsd["idle_move_particles_ms"] = cpu.idle_move_particles_ms;
            cpu_llsd["idle_lod_audio_ms"] = cpu.idle_lod_audio_ms;
            cpu_llsd["idle_total_ms"] = cpu.idle_total_ms;
            cpu_llsd["pick_setup_ms"] = cpu.pick_setup_ms;
            cpu_llsd["geom_update_ms"] = cpu.geom_update_ms;
            cpu_llsd["cull_ms"] = cpu.cull_ms;
            cpu_llsd["shadows_impostors_ms"] = cpu.shadows_impostors_ms;
            cpu_llsd["image_update_ms"] = cpu.image_update_ms;
            cpu_llsd["statesort_postsort_ms"] = cpu.statesort_postsort_ms;
            cpu_llsd["ss_occ_bridges_ms"] = cpu.ss_occ_bridges_ms;
            cpu_llsd["ss_vis_groups_drawables_ms"] = cpu.ss_vis_groups_drawables_ms;
            cpu_llsd["ps_rebuild_ms"] = cpu.ps_rebuild_ms;
            cpu_llsd["ps_map_and_sort_ms"] = cpu.ps_map_and_sort_ms;
            cpu_llsd["prepass_gbuffer_ms"] = cpu.prepass_gbuffer_ms;
            cpu_llsd["deferred_light_alpha_post_ms"] = cpu.deferred_light_alpha_post_ms;
            cpu_llsd["ui_and_swap_ms"] = cpu.ui_and_swap_ms;
            cpu_llsd["post_display_probes_ms"] = cpu.post_display_probes_ms;
            cpu_llsd["display_total_ms"] = cpu.display_total_ms;
            cpu_llsd["frame_cpu_total_ms"] = cpu.idle_total_ms + cpu.display_total_ms + cpu.post_display_probes_ms;
            response["cpu_phase_ms"] = cpu_llsd;
        }

        void runABBenchmark(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string key = req["key"].asString();
            std::string group_name = req.has("group") ? req["group"].asString() : std::string("Global");
            if (group_name == "SavedSettings" || group_name == "savedsettings")
            {
                group_name = "Global";
            }
            else if (group_name == "WarningSettings" || group_name == "warningsettings")
            {
                group_name = "Warnings";
            }

            if (key.empty() || !req.has("value_a") || !req.has("value_b"))
            {
                Response resp(LLSD(), req);
                resp.error("runABBenchmark requires 'key', 'value_a', and 'value_b'.");
                return;
            }
            if (PrismMCPBridge::isSensitiveControlKey(key))
            {
                Response resp(LLSD(), req);
                resp.error("Security policy: sensitive control '" + key + "' cannot be benchmarked.");
                return;
            }
            if (RlvHandler::isEnabled() && gRlvHandler.hasBehaviour(RLV_BHVR_SETDEBUG))
            {
                Response resp(LLSD(), req);
                resp.error("RLVa restriction active (@setdebug): benchmark setting changes are blocked.");
                return;
            }

            LLControlGroup::ptr_t group = LLControlGroup::getInstance(group_name);
            LLControlVariable* control = group ? group->getControl(key).get() : nullptr;
            if (!control)
            {
                Response resp(LLSD(), req);
                resp.error("Control '" + key + "' not found in group '" + group_name + "'.");
                return;
            }
            if (mBenchmarkSession && !mBenchmarkSession->isDone())
            {
                Response resp(LLSD(), req);
                resp.error("Another runABBenchmark session is already in progress.");
                return;
            }

            const S32 warmup_frames = llclamp(req.has("warmup_frames") ? req["warmup_frames"].asInteger() : 60, 5, 1200);
            const S32 sample_frames = llclamp(req.has("sample_frames") ? req["sample_frames"].asInteger() : 120, 10, 2400);
            const bool capture_profiles = req.has("capture_profiles") ? req["capture_profiles"].asBoolean() : true;

            const F64 est_timeout = std::max(30.0, (warmup_frames + sample_frames) * 2.0 * 0.1 + 15.0);
            PrismMCPBridge::markReplyAsync(reply_pump, est_timeout);

            mBenchmarkSession = std::make_shared<ABBenchmarkSession>(
                group_name, key, control, req["value_a"], req["value_b"],
                warmup_frames, sample_frames, capture_profiles, reply_pump);
            mBenchmarkSession->start();
        }

    private:
        class ABBenchmarkSession : public std::enable_shared_from_this<ABBenchmarkSession>
        {
        public:
            ABBenchmarkSession(
                std::string group_name,
                std::string key,
                LLControlVariable* control,
                LLSD val_a,
                LLSD val_b,
                S32 warmup_frames,
                S32 sample_frames,
                bool capture_profiles,
                std::string reply_pump)
                : mGroupName(std::move(group_name))
                , mKey(std::move(key))
                , mControl(control)
                , mOriginalValue(control->get())
                , mValA(std::move(val_a))
                , mValB(std::move(val_b))
                , mWarmupFrames(warmup_frames)
                , mSampleFrames(sample_frames)
                , mCaptureProfiles(capture_profiles)
                , mReplyPump(std::move(reply_pump))
            {
            }

            bool isDone() const { return mDone; }

            void start()
            {
                mControl->set(mValA);
                mStage = Stage::WARMUP_A;
                mFrameCounter = 0;
                auto self = shared_from_this();
                mConn = LLEventPumps::instance().obtain("mainloop").listen(
                    "PrismABBenchmark_" + LLUUID::generateNewID().asString(),
                    [self](const LLSD&) -> bool
                    {
                        self->onFrame();
                        return false;
                    });
            }

            void abortAndRestore()
            {
                if (!mDone)
                {
                    mConn.disconnect();
                    if (mControl)
                    {
                        mControl->set(mOriginalValue);
                    }
                    mDone = true;
                }
            }

        private:
            enum class Stage
            {
                WARMUP_A,
                SAMPLE_A,
                WAIT_PROFILE_A,
                WARMUP_B,
                SAMPLE_B,
                WAIT_PROFILE_B,
                FINISHED
            };

            static LLSD summarizeSamples(const std::vector<F64>& ms_samples)
            {
                LLSD out;
                if (ms_samples.empty())
                {
                    return out;
                }
                std::vector<F64> sorted = ms_samples;
                std::sort(sorted.begin(), sorted.end());
                const F64 sum_ms = std::accumulate(sorted.begin(), sorted.end(), 0.0);
                const F64 mean_ms = sum_ms / static_cast<F64>(sorted.size());
                const size_t p95_idx = std::min(sorted.size() - 1, static_cast<size_t>(sorted.size() * 0.95));
                out["sample_count"] = static_cast<S32>(sorted.size());
                out["mean_frame_ms"] = mean_ms;
                out["mean_fps"] = (mean_ms > 1e-6) ? (1000.0 / mean_ms) : 0.0;
                out["min_frame_ms"] = sorted.front();
                out["max_frame_ms"] = sorted.back();
                out["p95_frame_ms"] = sorted[p95_idx];
                return out;
            }

            void onFrame()
            {
                if (mDone)
                {
                    return;
                }
                const F64 dt_ms = static_cast<F64>(gFrameIntervalSeconds.value()) * 1000.0;

                switch (mStage)
                {
                case Stage::WARMUP_A:
                    if (++mFrameCounter >= mWarmupFrames)
                    {
                        mFrameCounter = 0;
                        mSamplesA.clear();
                        mSamplesA.reserve(mSampleFrames);
                        mStage = Stage::SAMPLE_A;
                    }
                    break;

                case Stage::SAMPLE_A:
                    if (dt_ms > 0.0 && std::isfinite(dt_ms))
                    {
                        mSamplesA.push_back(dt_ms);
                    }
                    if (++mFrameCounter >= mSampleFrames)
                    {
                        if (mCaptureProfiles)
                        {
                            mStage = Stage::WAIT_PROFILE_A;
                            auto self = shared_from_this();
                            sShaderProfileCallbacks.push_back(
                                [self](const boost::json::value& stats, const std::string& path)
                                {
                                    self->mProfileA = LlsdFromJson(stats);
                                    self->mProfilePathA = path;
                                    self->beginPhaseB();
                                });
                            gShaderProfileFrame = true;
                        }
                        else
                        {
                            beginPhaseB();
                        }
                    }
                    break;

                case Stage::WAIT_PROFILE_A:
                    break;

                case Stage::WARMUP_B:
                    if (++mFrameCounter >= mWarmupFrames)
                    {
                        mFrameCounter = 0;
                        mSamplesB.clear();
                        mSamplesB.reserve(mSampleFrames);
                        mStage = Stage::SAMPLE_B;
                    }
                    break;

                case Stage::SAMPLE_B:
                    if (dt_ms > 0.0 && std::isfinite(dt_ms))
                    {
                        mSamplesB.push_back(dt_ms);
                    }
                    if (++mFrameCounter >= mSampleFrames)
                    {
                        if (mCaptureProfiles)
                        {
                            mStage = Stage::WAIT_PROFILE_B;
                            auto self = shared_from_this();
                            sShaderProfileCallbacks.push_back(
                                [self](const boost::json::value& stats, const std::string& path)
                                {
                                    self->mProfileB = LlsdFromJson(stats);
                                    self->mProfilePathB = path;
                                    self->finish();
                                });
                            gShaderProfileFrame = true;
                        }
                        else
                        {
                            finish();
                        }
                    }
                    break;

                case Stage::WAIT_PROFILE_B:
                case Stage::FINISHED:
                    break;
                }
            }

            void beginPhaseB()
            {
                mControl->set(mValB);
                mFrameCounter = 0;
                mStage = Stage::WARMUP_B;
            }

            void finish()
            {
                mConn.disconnect();
                mControl->set(mOriginalValue);
                mStage = Stage::FINISHED;
                mDone = true;

                LLSD sumA = summarizeSamples(mSamplesA);
                LLSD sumB = summarizeSamples(mSamplesB);

                LLSD reply;
                reply["ok"] = true;
                reply["group"] = mGroupName;
                reply["key"] = mKey;
                reply["restored_value"] = mOriginalValue;

                LLSD phaseA;
                phaseA["value"] = mValA;
                phaseA["timing"] = sumA;
                if (mCaptureProfiles)
                {
                    phaseA["profile_path"] = mProfilePathA;
                    phaseA["profile"] = mProfileA;
                }
                reply["phase_a"] = phaseA;

                LLSD phaseB;
                phaseB["value"] = mValB;
                phaseB["timing"] = sumB;
                if (mCaptureProfiles)
                {
                    phaseB["profile_path"] = mProfilePathB;
                    phaseB["profile"] = mProfileB;
                }
                reply["phase_b"] = phaseB;

                const F64 fpsA = sumA["mean_fps"].asReal();
                const F64 fpsB = sumB["mean_fps"].asReal();
                const F64 msA  = sumA["mean_frame_ms"].asReal();
                const F64 msB  = sumB["mean_frame_ms"].asReal();
                LLSD delta;
                delta["fps_b_minus_a"] = fpsB - fpsA;
                delta["fps_pct_change"] = (fpsA > 1e-6) ? ((fpsB - fpsA) / fpsA * 100.0) : 0.0;
                delta["frame_ms_b_minus_a"] = msB - msA;
                reply["delta"] = delta;

                if (!mReplyPump.empty())
                {
                    LLEventPumps::instance().obtain(mReplyPump).post(reply);
                }
            }

            std::string                        mGroupName;
            std::string                        mKey;
            LLControlVariable*                 mControl{ nullptr };
            LLSD                               mOriginalValue;
            LLSD                               mValA;
            LLSD                               mValB;
            S32                                mWarmupFrames{ 60 };
            S32                                mSampleFrames{ 120 };
            bool                               mCaptureProfiles{ true };
            std::string                        mReplyPump;
            Stage                              mStage{ Stage::WARMUP_A };
            S32                                mFrameCounter{ 0 };
            bool                               mDone{ false };
            std::vector<F64>                   mSamplesA;
            std::vector<F64>                   mSamplesB;
            LLSD                               mProfileA;
            LLSD                               mProfileB;
            std::string                        mProfilePathA;
            std::string                        mProfilePathB;
            boost::signals2::scoped_connection mConn;
        };

        std::shared_ptr<ABBenchmarkSession> mBenchmarkSession;
    };

    //=========================================================================
    // 2. PrismCamera LLEventAPI
    //=========================================================================
    class PrismCameraListener final : public LLEventAPI
    {
    public:
        PrismCameraListener()
            : LLEventAPI("PrismCamera", "Deterministic zero-lag camera pose inspection, placement, and avatar reset")
        {
            add("getPose",
                "Return current camera position (agent/global), look/up/left axes, quaternion, FOV, and camera mode.",
                &PrismCameraListener::getPose);
            add("setPose",
                "Deterministically place camera at position [x,y,z] aimed at look_at [x,y,z] (or direction [dx,dy,dz]) with zero animation lag.",
                &PrismCameraListener::setPose);
            add("resetToAvatar",
                "Release deterministic camera placement and restore standard avatar follow camera.",
                &PrismCameraListener::resetToAvatar);
        }

        void getPose(const LLSD& req) const
        {
            Response response(LLSD(), req);
            LLViewerCamera* cam = LLViewerCamera::getInstance();
            if (!cam)
            {
                response.error("LLViewerCamera is not initialized.");
                return;
            }

            const LLVector3 origin_agent = cam->getOrigin();
            const bool redact_loc = RlvHandler::isEnabled() && gRlvHandler.hasBehaviour(RLV_BHVR_SHOWLOC);
            if (!redact_loc)
            {
                response["position_agent"] = vec3ToLlsd(origin_agent);
                response["position_global"] = vec3dToLlsd(gAgent.getPosGlobalFromAgent(origin_agent));
            }
            response["look_dir"] = vec3ToLlsd(cam->getAtAxis());
            response["up_dir"] = vec3ToLlsd(cam->getUpAxis());
            response["left_dir"] = vec3ToLlsd(cam->getLeftAxis());
            response["quaternion"] = quatToLlsd(cam->getQuaternion());
            response["fov_rad"] = static_cast<F64>(cam->getView());
            response["fov_deg"] = static_cast<F64>(cam->getView() * RAD_TO_DEG);
            response["default_fov_deg"] = static_cast<F64>(cam->getDefaultFOV() * RAD_TO_DEG);
            response["aspect"] = static_cast<F64>(cam->getAspect());
            response["near_clip"] = static_cast<F64>(cam->getNear());
            response["far_clip"] = static_cast<F64>(cam->getFar());
            response["focus_on_avatar"] = gAgentCamera.getFocusOnAvatar();
            response["camera_mode"] = static_cast<S32>(gAgentCamera.getCameraMode());
        }

        void setPose(const LLSD& req)
        {
            Response response(LLSD(), req);
            LLViewerCamera* cam = LLViewerCamera::getInstance();
            if (!cam)
            {
                response.error("LLViewerCamera is not initialized.");
                return;
            }

            LLVector3 pos_agent;
            if (!req.has("position") || !parseVec3(req["position"], pos_agent))
            {
                response.error("setPose requires 'position' as [x, y, z].");
                return;
            }

            LLVector3 focus_agent;
            if (req.has("look_at") && parseVec3(req["look_at"], focus_agent))
            {
                // Explicit focus target provided
            }
            else if (req.has("direction"))
            {
                LLVector3 dir;
                if (!parseVec3(req["direction"], dir) || dir.magVecSquared() < 1e-8f)
                {
                    response.error("'direction' must be a non-zero [dx, dy, dz] vector.");
                    return;
                }
                dir.normVec();
                focus_agent = pos_agent + dir * 10.0f;
            }
            else
            {
                focus_agent = pos_agent + cam->getAtAxis() * 10.0f;
            }

            if (req.has("fov_deg"))
            {
                const F32 fov_deg = llclamp(static_cast<F32>(req["fov_deg"].asReal()), 10.0f, 140.0f);
                cam->setView(fov_deg * DEG_TO_RAD);
            }

            const LLVector3d pos_global = gAgent.getPosGlobalFromAgent(pos_agent);
            const LLVector3d focus_global = gAgent.getPosGlobalFromAgent(focus_agent);

            gAgentCamera.setFocusOnAvatar(false, false, false);
            gAgentCamera.setCameraPosAndFocusGlobal(pos_global, focus_global, LLUUID::null);
            gAgentCamera.stopCameraAnimation();
            cam->lookAt(pos_agent, focus_agent, LLVector3::z_axis);

            response["ok"] = true;
            response["position_agent"] = vec3ToLlsd(cam->getOrigin());
            response["look_dir"] = vec3ToLlsd(cam->getAtAxis());
            response["fov_deg"] = static_cast<F64>(cam->getView() * RAD_TO_DEG);
        }

        void resetToAvatar(const LLSD& req)
        {
            Response response(LLSD(), req);
            if (LLViewerCamera* cam = LLViewerCamera::getInstance())
            {
                cam->setView(cam->getDefaultFOV());
            }
            gAgentCamera.resetView(true, true);
            gAgentCamera.stopCameraAnimation();
            response["ok"] = true;
        }
    };

    //=========================================================================
    // 3. PrismScene LLEventAPI
    //=========================================================================
    class PrismSceneListener final : public LLEventAPI
    {
    public:
        PrismSceneListener()
            : LLEventAPI("PrismScene", "Live 3D scene, region, parcel, avatar complexity, and linkset object inspection")
        {
            add("getRegionAndParcel",
                "Return current simulator region metrics (dilation, sim/physics FPS, script EPS, object count) and agent parcel details.",
                &PrismSceneListener::getRegionAndParcel);
            add("listNearbyAvatars",
                "List nearby avatars with distance, visual complexity (ARC), impostor/jellydoll state, triangle count, and attachment count.",
                &PrismSceneListener::listNearbyAvatars);
            add("listNearbyObjects",
                "Query nearby in-world objects/linksets filtered and sorted by triangle count, prim count, or distance.",
                &PrismSceneListener::listNearbyObjects);
            add("inspectObject",
                "Return full linkset prim breakdown, per-face textures/GLTF materials, permissions, and cached task inventory for an object UUID.",
                &PrismSceneListener::inspectObject);
        }

        void getRegionAndParcel(const LLSD& req) const
        {
            Response response(LLSD(), req);
            LLViewerRegion* region = gAgent.getRegion();
            if (!region)
            {
                response.error("Agent is not currently connected to a simulator region.");
                return;
            }

            const bool redact_loc = RlvHandler::isEnabled() && gRlvHandler.hasBehaviour(RLV_BHVR_SHOWLOC);

            LLSD reg;
            reg["grid"] = LLGridManager::getInstance()->getGridLabel();
            reg["name"] = redact_loc ? std::string("(RLVa hidden)") : region->getName();
            reg["sim_access"] = region->getSimAccessString();
            reg["max_tasks"] = static_cast<S32>(region->getMaxTasks());

            LLTrace::Recording& last_rec = LLTrace::get_frame_recording().getLastRecording();
            reg["time_dilation"] = static_cast<F64>(last_rec.getLastValue(LLStatViewer::SIM_TIME_DILATION));
            reg["sim_fps"] = static_cast<F64>(last_rec.getLastValue(LLStatViewer::SIM_FPS));
            reg["physics_fps"] = static_cast<F64>(last_rec.getLastValue(LLStatViewer::SIM_PHYSICS_FPS));
            reg["script_eps"] = static_cast<F64>(last_rec.getLastValue(LLStatViewer::SIM_SCRIPT_EPS));
            reg["main_agents"] = static_cast<S32>(last_rec.getLastValue(LLStatViewer::SIM_MAIN_AGENTS));
            reg["child_agents"] = static_cast<S32>(last_rec.getLastValue(LLStatViewer::SIM_CHILD_AGENTS));
            reg["total_objects"] = static_cast<S32>(last_rec.getLastValue(LLStatViewer::SIM_OBJECTS));
            reg["active_scripts"] = static_cast<S32>(last_rec.getLastValue(LLStatViewer::SIM_ACTIVE_SCRIPTS));
            response["region"] = reg;

            LLParcel* parcel = LLViewerParcelMgr::getInstance()->getAgentParcel();
            if (parcel && !redact_loc)
            {
                LLSD par;
                par["local_id"] = parcel->getLocalID();
                par["name"] = parcel->getName();
                par["description"] = parcel->getDesc();
                par["owner_id"] = parcel->getOwnerID();
                par["group_id"] = parcel->getGroupID();
                par["area_sqm"] = parcel->getArea();
                par["max_prims"] = parcel->getMaxPrimCapacity();
                par["total_prims"] = parcel->getPrimCount();
                par["owner_prims"] = parcel->getOwnerPrimCount();
                par["group_prims"] = parcel->getGroupPrimCount();
                par["other_prims"] = parcel->getOtherPrimCount();
                par["allow_modify"] = parcel->getAllowModify();
                par["allow_scripts"] = parcel->getAllowOtherScripts();
                par["allow_fly"] = parcel->getAllowFly();
                par["allow_damage"] = parcel->getAllowDamage();
                response["parcel"] = par;
            }
        }

        void listNearbyAvatars(const LLSD& req) const
        {
            Response response(LLSD(), req);
            if (RlvHandler::isEnabled() && gRlvHandler.hasBehaviour(RLV_BHVR_SHOWNEARBY))
            {
                response.error("RLVa restriction active (@shownearby): nearby avatar queries are blocked.");
                return;
            }

            const F64 max_dist = req.has("max_distance") ? req["max_distance"].asReal() : 256.0;
            const bool hide_names = RlvHandler::isEnabled() && gRlvHandler.hasBehaviour(RLV_BHVR_SHOWNAMES);
            const bool hide_loc = RlvHandler::isEnabled() && gRlvHandler.hasBehaviour(RLV_BHVR_SHOWLOC);
            const LLVector3 self_pos = gAgent.getPositionAgent();

            LLSD avatars = LLSD::emptyArray();
            for (LLCharacter* character : LLCharacter::sInstances)
            {
                LLVOAvatar* av = dynamic_cast<LLVOAvatar*>(character);
                if (!av || av->isDead() || av->mIsDummy)
                {
                    continue;
                }
                if (av->isControlAvatar())
                {
                    continue;
                }

                const LLVector3 pos = av->getPositionAgent();
                const F64 dist = static_cast<F64>((pos - self_pos).magVec());
                if (dist > max_dist && !av->isSelf())
                {
                    continue;
                }

                LLSD entry;
                entry["avatar_id"] = av->getID();
                entry["is_self"] = av->isSelf();
                if (hide_names && !av->isSelf())
                {
                    entry["name"] = "(RLVa anonymized)";
                }
                else
                {
                    LLAvatarName av_name;
                    if (LLAvatarNameCache::get(av->getID(), &av_name))
                    {
                        entry["name"] = av_name.getCompleteName();
                        entry["display_name"] = av_name.getDisplayName();
                        entry["username"] = av_name.getAccountName();
                    }
                    else
                    {
                        entry["name"] = av->getFullname();
                    }
                }
                entry["distance_m"] = dist;
                if (!hide_loc)
                {
                    entry["position_agent"] = vec3ToLlsd(pos);
                }
                entry["visual_complexity"] = static_cast<S32>(av->getVisualComplexity());
                entry["is_impostor"] = av->isImpostor();
                entry["is_jellydoll"] = av->isTooComplex();

                S32 attached_count = 0;
                S32 attached_tris = 0;
                for (const auto& kv : av->mAttachmentPoints)
                {
                    const LLViewerJointAttachment* att = kv.second;
                    if (!att) continue;
                    for (LLViewerObject* obj : att->mAttachedObjects)
                    {
                        if (!obj || obj->isDead()) continue;
                        ++attached_count;
                        attached_tris += obj->getNumIndices() / 3;
                        for (LLViewerObject* child : obj->getChildren())
                        {
                            if (child && !child->isDead())
                            {
                                attached_tris += child->getNumIndices() / 3;
                            }
                        }
                    }
                }
                entry["attachment_roots"] = attached_count;
                entry["attachment_triangles"] = attached_tris;
                avatars.append(entry);
            }

            response["count"] = static_cast<S32>(avatars.size());
            response["avatars"] = avatars;
        }

        void listNearbyObjects(const LLSD& req) const
        {
            Response response(LLSD(), req);
            const F32 radius = req.has("radius") ? static_cast<F32>(req["radius"].asReal()) : 64.0f;
            const S32 limit = llclamp(req.has("limit") ? req["limit"].asInteger() : 50, 1, 500);
            const bool roots_only = req.has("roots_only") ? req["roots_only"].asBoolean() : true;
            const bool modifiable_only = req.has("modifiable_only") ? req["modifiable_only"].asBoolean() : false;
            const bool scripted_only = req.has("scripted_only") ? req["scripted_only"].asBoolean() : false;
            const bool include_attachments = req.has("include_attachments") ? req["include_attachments"].asBoolean() : false;
            const std::string sort_by = req.has("sort_by") ? req["sort_by"].asString() : std::string("triangles");
            const bool hide_loc = RlvHandler::isEnabled() && gRlvHandler.hasBehaviour(RLV_BHVR_SHOWLOC);

            const LLVector3 self_pos = gAgent.getPositionAgent();
            const F32 radius_sq = radius * radius;

            struct ObjRow
            {
                LLViewerObject* obj{ nullptr };
                F32             dist{ 0.0f };
                S32             prims{ 1 };
                S32             tris{ 0 };
                bool            has_pbr{ false };
            };
            std::vector<ObjRow> rows;
            rows.reserve(256);

            const S32 num_objs = gObjectList.getNumObjects();
            for (S32 i = 0; i < num_objs; ++i)
            {
                LLViewerObject* obj = gObjectList.getObject(i);
                if (!obj || obj->isDead() || obj->isAvatar())
                {
                    continue;
                }
                if (roots_only && !obj->isRootEdit())
                {
                    continue;
                }
                if (!include_attachments && obj->isAttachment())
                {
                    continue;
                }
                if (modifiable_only && !obj->permModify())
                {
                    continue;
                }

                const LLVector3 pos = obj->getPositionAgent();
                const F32 dsq = (pos - self_pos).magVecSquared();
                if (dsq > radius_sq)
                {
                    continue;
                }

                bool any_scripted = obj->flagScripted();
                S32 tris = obj->getNumIndices() / 3;
                S32 prims = 1;
                bool has_pbr = false;
                for (U8 te = 0; te < obj->getNumTEs(); ++te)
                {
                    if (obj->getRenderMaterialID(te).notNull())
                    {
                        has_pbr = true;
                        break;
                    }
                }

                if (roots_only)
                {
                    for (LLViewerObject* child : obj->getChildren())
                    {
                        if (!child || child->isDead() || child->isAvatar())
                        {
                            continue;
                        }
                        ++prims;
                        tris += child->getNumIndices() / 3;
                        any_scripted = any_scripted || child->flagScripted();
                        if (!has_pbr)
                        {
                            for (U8 te = 0; te < child->getNumTEs(); ++te)
                            {
                                if (child->getRenderMaterialID(te).notNull())
                                {
                                    has_pbr = true;
                                    break;
                                }
                            }
                        }
                    }
                }

                if (scripted_only && !any_scripted)
                {
                    continue;
                }

                rows.push_back({ obj, std::sqrt(dsq), prims, tris, has_pbr });
            }

            if (sort_by == "distance")
            {
                std::sort(rows.begin(), rows.end(), [](const ObjRow& a, const ObjRow& b) { return a.dist < b.dist; });
            }
            else if (sort_by == "prims")
            {
                std::sort(rows.begin(), rows.end(), [](const ObjRow& a, const ObjRow& b) { return a.prims > b.prims; });
            }
            else
            {
                std::sort(rows.begin(), rows.end(), [](const ObjRow& a, const ObjRow& b) { return a.tris > b.tris; });
            }

            LLSD list = LLSD::emptyArray();
            const size_t count = std::min<size_t>(rows.size(), static_cast<size_t>(limit));
            for (size_t i = 0; i < count; ++i)
            {
                const ObjRow& r = rows[i];
                LLViewerObject* obj = r.obj;
                LLSD item;
                item["object_id"] = obj->getID();
                item["local_id"] = static_cast<S32>(obj->getLocalID());
                item["pcode"] = LLPrimitive::pCodeToString(obj->getPCode());
                const std::string title = getObjectNvString(obj, "Title");
                if (!title.empty())
                {
                    item["name"] = title;
                }
                item["prim_count"] = r.prims;
                item["triangle_count"] = r.tris;
                item["has_pbr_material"] = r.has_pbr;
                item["distance_m"] = static_cast<F64>(r.dist);
                item["is_attachment"] = obj->isAttachment();
                item["is_scripted"] = obj->flagScripted();
                item["is_physical"] = obj->flagUsePhysics();
                item["you_owner"] = obj->permYouOwner();
                item["can_modify"] = obj->permModify();
                item["can_copy"] = obj->permCopy();
                if (!hide_loc)
                {
                    item["position_region"] = vec3ToLlsd(obj->getPositionRegion());
                }
                item["scale"] = vec3ToLlsd(obj->getScale());
                list.append(item);
            }

            response["total_matched"] = static_cast<S32>(rows.size());
            response["returned_count"] = static_cast<S32>(list.size());
            response["objects"] = list;
        }

        void inspectObject(const LLSD& req) const
        {
            Response response(LLSD(), req);
            const LLUUID object_id = req["object_id"].asUUID();
            if (object_id.isNull())
            {
                response.error("inspectObject requires a valid 'object_id' UUID.");
                return;
            }

            LLViewerObject* obj = gObjectList.findObject(object_id);
            if (!obj || obj->isDead())
            {
                response.error("Object " + object_id.asString() + " not found in current scene.");
                return;
            }

            LLViewerObject* root = obj->getRootEdit() ? obj->getRootEdit() : obj;
            const bool hide_loc = RlvHandler::isEnabled() && gRlvHandler.hasBehaviour(RLV_BHVR_SHOWLOC);

            std::vector<LLViewerObject*> linkset;
            linkset.push_back(root);
            for (LLViewerObject* child : root->getChildren())
            {
                if (child && !child->isDead() && !child->isAvatar())
                {
                    linkset.push_back(child);
                }
            }

            LLSD prims_arr = LLSD::emptyArray();
            S32 link_num = 1;
            S32 total_tris = 0;

            for (LLViewerObject* prim : linkset)
            {
                LLSD p;
                p["link_number"] = link_num++;
                p["prim_id"] = prim->getID();
                p["local_id"] = static_cast<S32>(prim->getLocalID());
                p["pcode"] = LLPrimitive::pCodeToString(prim->getPCode());
                const S32 tris = prim->getNumIndices() / 3;
                total_tris += tris;
                p["triangles"] = tris;
                p["scale"] = vec3ToLlsd(prim->getScale());
                p["rotation"] = quatToLlsd(prim->getRotation());
                if (!hide_loc)
                {
                    p["position_region"] = vec3ToLlsd(prim->getPositionRegion());
                }
                p["you_owner"] = prim->permYouOwner();
                p["can_modify"] = prim->permModify();
                p["can_copy"] = prim->permCopy();
                p["is_scripted"] = prim->flagScripted();
                p["is_physical"] = prim->flagUsePhysics();

                LLSD faces = LLSD::emptyArray();
                for (U8 te_idx = 0; te_idx < prim->getNumTEs(); ++te_idx)
                {
                    const LLTextureEntry* te = prim->getTE(te_idx);
                    if (!te) continue;
                    LLSD f;
                    f["face"] = static_cast<S32>(te_idx);
                    f["texture_id"] = te->getID();
                    f["gltf_material_id"] = prim->getRenderMaterialID(te_idx);
                    f["fullbright"] = (te->getFullbright() != 0);
                    f["glow"] = static_cast<F64>(te->getGlow());
                    f["alpha"] = static_cast<F64>(te->getColor().mV[3]);
                    faces.append(f);
                }
                p["faces"] = faces;
                prims_arr.append(p);
            }

            response["root_id"] = root->getID();
            response["requested_id"] = object_id;
            response["prim_count"] = static_cast<S32>(linkset.size());
            response["total_triangles"] = total_tris;
            response["prims"] = prims_arr;
        }
    };

    //=========================================================================
    // 4. PrismLSL LLEventAPI
    //=========================================================================
    class PendingTaskInvListRequest final : public LLVOInventoryListener
    {
    public:
        PendingTaskInvListRequest(LLViewerObject* obj, std::string reply_pump)
            : mObjectId(obj->getID())
            , mReplyPump(std::move(reply_pump))
        {
            registerVOInventoryListener(obj, nullptr);
            requestVOInventory();
        }

        void inventoryChanged(
            LLViewerObject* object,
            LLInventoryObject::object_list_t* inventory,
            S32 serial_num,
            void*) override
        {
            removeVOInventoryListener();

            LLSD items = LLSD::emptyArray();
            if (inventory)
            {
                for (const auto& inv_obj : *inventory)
                {
                    LLInventoryItem* item = dynamic_cast<LLInventoryItem*>(inv_obj.get());
                    if (!item)
                    {
                        continue;
                    }
                    LLSD entry;
                    entry["item_id"] = item->getUUID();
                    entry["name"] = item->getName();
                    entry["description"] = item->getDescription();
                    entry["asset_type"] = LLAssetType::lookup(item->getType());
                    entry["inventory_type"] = LLInventoryType::lookup(item->getInventoryType());
                    entry["can_modify"] = gAgent.allowOperation(PERM_MODIFY, item->getPermissions(), GP_OBJECT_MANIPULATE);
                    entry["can_copy"] = gAgent.allowOperation(PERM_COPY, item->getPermissions(), GP_OBJECT_MANIPULATE);
                    if (const auto* vitem = dynamic_cast<const LLViewerInventoryItem*>(item))
                    {
                        if (item->getType() == LLAssetType::AT_LSL_TEXT)
                        {
                            entry["is_running"] = vitem->getIsRunning();
                        }
                    }
                    items.append(entry);
                }
            }

            LLSD reply;
            reply["ok"] = true;
            reply["object_id"] = mObjectId;
            reply["serial"] = serial_num;
            reply["count"] = static_cast<S32>(items.size());
            reply["items"] = items;
            if (!mReplyPump.empty())
            {
                LLEventPumps::instance().obtain(mReplyPump).post(reply);
            }
            delete this;
        }

    private:
        LLUUID      mObjectId;
        std::string mReplyPump;
    };

    class AgentScriptCreatedCallback final : public LLInventoryCallback
    {
    public:
        AgentScriptCreatedCallback(
            std::string reply_pump,
            std::string initial_source,
            std::string compile_target)
            : mReplyPump(std::move(reply_pump))
            , mInitialSource(std::move(initial_source))
            , mCompileTarget(std::move(compile_target))
        {
        }

        void fire(const LLUUID& inv_item_id) override
        {
            if (mInitialSource.empty())
            {
                LLSD reply;
                reply["ok"] = true;
                reply["item_id"] = inv_item_id;
                reply["compiled"] = false;
                LLEventPumps::instance().obtain(mReplyPump).post(reply);
                return;
            }

            LLViewerRegion* region = gAgent.getRegion();
            const std::string url = region ? region->getCapability("UpdateScriptAgent") : std::string();
            if (url.empty())
            {
                LLSD reply;
                reply["ok"] = false;
                reply["item_id"] = inv_item_id;
                reply["error"] = "Created script item, but UpdateScriptAgent capability is unavailable.";
                LLEventPumps::instance().obtain(mReplyPump).post(reply);
                return;
            }

            const std::string pump = mReplyPump;
            LLResourceUploadInfo::ptr_t upload_info = std::make_shared<LLScriptAssetUpload>(
                inv_item_id,
                mCompileTarget,
                mInitialSource,
                [pump, inv_item_id](LLUUID item_id, LLUUID, LLUUID new_asset_id, LLSD response)
                {
                    LLSD reply;
                    reply["ok"] = true;
                    reply["item_id"] = item_id.notNull() ? item_id : inv_item_id;
                    reply["new_asset_id"] = new_asset_id;
                    reply["compiled"] = response["compiled"].asBoolean();
                    reply["errors"] = formatCompilerDiagnostics(response);
                    LLEventPumps::instance().obtain(pump).post(reply);
                },
                [pump, inv_item_id](LLUUID, LLUUID, LLSD, std::string reason) -> bool
                {
                    LLSD reply;
                    reply["ok"] = false;
                    reply["item_id"] = inv_item_id;
                    reply["error"] = "Initial script compile upload failed: " + reason;
                    LLEventPumps::instance().obtain(pump).post(reply);
                    return false;
                });
            LLViewerAssetUpload::EnqueueInventoryUpload(url, upload_info);
        }

    private:
        std::string mReplyPump;
        std::string mInitialSource;
        std::string mCompileTarget;
    };

    class PrismLSLListener final : public LLEventAPI
    {
    public:
        PrismLSLListener()
            : LLEventAPI("PrismLSL", "In-world and inventory LSL script inspection, reading, Mono/LSO compilation, execution control, and DEBUG_CHANNEL capture")
        {
            add("listObjectInventory",
                "Request and list all inventory items (including scripts and running states) inside a rezzed in-world prim.",
                &PrismLSLListener::listObjectInventory);
            add("readScript",
                "Fetch UTF-8 LSL source code from an agent inventory script or modifiable in-world prim script.",
                &PrismLSLListener::readScript);
            add("saveAndCompileScript",
                "Upload and compile LSL source ('mono' or 'lsl2') into an agent inventory script or modifiable in-world prim script, returning structured compiler diagnostics.",
                &PrismLSLListener::saveAndCompileScript);
            add("createScript",
                "Create a new LSL script inside an agent inventory folder or modifiable in-world prim and optionally compile initial source.",
                &PrismLSLListener::createScript);
            add("setScriptRunning",
                "Start or stop an LSL script inside a modifiable in-world prim.",
                &PrismLSLListener::setScriptRunning);
            add("resetScript",
                "Reset an LSL script inside a modifiable in-world prim.",
                &PrismLSLListener::resetScript);
            add("getScriptOutput",
                "Read recent DEBUG_CHANNEL errors, llOwnerSay messages, and object chat captured by Prism.",
                &PrismLSLListener::getScriptOutput);
        }

        void listObjectInventory(const LLSD& req)
        {
            const LLUUID object_id = req["object_id"].asUUID();
            const std::string reply_pump = req["reply"].asString();
            if (object_id.isNull())
            {
                Response resp(LLSD(), req);
                resp.error("listObjectInventory requires 'object_id' UUID.");
                return;
            }
            LLViewerObject* obj = gObjectList.findObject(object_id);
            if (!obj || obj->isDead())
            {
                Response resp(LLSD(), req);
                resp.error("Object " + object_id.asString() + " not found in scene.");
                return;
            }

            PrismMCPBridge::markReplyAsync(reply_pump, 20.0);
            new PendingTaskInvListRequest(obj, reply_pump);
        }

        void readScript(const LLSD& req)
        {
            const LLUUID item_id = req["item_id"].asUUID();
            const LLUUID object_id = req.has("object_id") ? req["object_id"].asUUID() : LLUUID::null;
            const std::string reply_pump = req["reply"].asString();

            if (item_id.isNull())
            {
                Response resp(LLSD(), req);
                resp.error("readScript requires 'item_id' UUID.");
                return;
            }
            if (!gAssetStorage || !gAgent.getRegion())
            {
                Response resp(LLSD(), req);
                resp.error("Asset storage or simulator region is unavailable.");
                return;
            }

            LLHost host = gAgent.getRegion()->getHost();
            LLUUID owner_id = gAgent.getID();
            LLUUID asset_id;
            std::string script_name;

            if (object_id.notNull())
            {
                LLViewerObject* prim = gObjectList.findObject(object_id);
                if (!prim || prim->isDead() || !prim->getRegion())
                {
                    Response resp(LLSD(), req);
                    resp.error("Target prim " + object_id.asString() + " not found.");
                    return;
                }
                LLInventoryItem* item = dynamic_cast<LLInventoryItem*>(prim->getInventoryObject(item_id));
                if (!item)
                {
                    Response resp(LLSD(), req);
                    resp.error("Script item not found in prim cache (call PrismLSL_listObjectInventory first to populate task inventory).");
                    return;
                }
                if (item->getType() != LLAssetType::AT_LSL_TEXT)
                {
                    Response resp(LLSD(), req);
                    resp.error("Specified task item is not an LSL script.");
                    return;
                }
                if (!gAgent.allowOperation(PERM_MODIFY | PERM_COPY, item->getPermissions(), GP_OBJECT_MANIPULATE))
                {
                    Response resp(LLSD(), req);
                    resp.error("Insufficient permissions: reading a script requires both Modify and Copy permissions.");
                    return;
                }
                host = prim->getRegion()->getHost();
                owner_id = item->getPermissions().getOwner();
                asset_id = item->getAssetUUID();
                script_name = item->getName();
            }
            else
            {
                LLViewerInventoryItem* item = gInventory.getItem(item_id);
                if (!item)
                {
                    Response resp(LLSD(), req);
                    resp.error("Agent inventory item " + item_id.asString() + " not found.");
                    return;
                }
                if (item->getType() != LLAssetType::AT_LSL_TEXT)
                {
                    Response resp(LLSD(), req);
                    resp.error("Specified inventory item is not an LSL script.");
                    return;
                }
                if (!gAgent.allowOperation(PERM_MODIFY | PERM_COPY, item->getPermissions(), GP_OBJECT_MANIPULATE))
                {
                    Response resp(LLSD(), req);
                    resp.error("Insufficient permissions: reading a script requires both Modify and Copy permissions.");
                    return;
                }
                owner_id = item->getPermissions().getOwner();
                asset_id = item->getAssetUUID();
                script_name = item->getName();
            }

            PrismMCPBridge::markReplyAsync(reply_pump, 30.0);

            struct ReadContext
            {
                std::string reply_pump;
                LLUUID      item_id;
                LLUUID      object_id;
                std::string name;
            };
            auto* ctx = new ReadContext{ reply_pump, item_id, object_id, script_name };

            gAssetStorage->getInvItemAsset(
                host,
                gAgent.getID(),
                gAgent.getSessionID(),
                owner_id,
                object_id,
                item_id,
                asset_id,
                LLAssetType::AT_LSL_TEXT,
                [](const LLUUID& fetched_asset_id, LLAssetType::EType asset_type, void* user_data, S32 status, LLExtStat)
                {
                    std::unique_ptr<ReadContext> holder(static_cast<ReadContext*>(user_data));
                    LLSD reply;
                    reply["item_id"] = holder->item_id;
                    if (holder->object_id.notNull())
                    {
                        reply["object_id"] = holder->object_id;
                    }
                    reply["name"] = holder->name;

                    if (status != LL_ERR_NOERR)
                    {
                        reply["ok"] = false;
                        reply["error"] = "Asset fetch failed with status " + std::to_string(status);
                        LLEventPumps::instance().obtain(holder->reply_pump).post(reply);
                        return;
                    }

                    LLFileSystem file(fetched_asset_id, asset_type);
                    const S32 len = file.getSize();
                    std::string source;
                    if (len > 0)
                    {
                        std::vector<char> buf(static_cast<size_t>(len) + 1, '\0');
                        file.read(reinterpret_cast<U8*>(buf.data()), len);
                        source.assign(buf.data());
                    }
                    reply["ok"] = true;
                    reply["asset_id"] = fetched_asset_id;
                    reply["source"] = source;
                    LLEventPumps::instance().obtain(holder->reply_pump).post(reply);
                },
                ctx,
                true);
        }

        void saveAndCompileScript(const LLSD& req)
        {
            const LLUUID item_id = req["item_id"].asUUID();
            const LLUUID object_id = req.has("object_id") ? req["object_id"].asUUID() : LLUUID::null;
            const std::string source = req["source"].asString();
            std::string compile_target = req.has("target") ? req["target"].asString() : std::string("mono");
            if (compile_target != "mono" && compile_target != "lsl2")
            {
                compile_target = "mono";
            }
            const std::string reply_pump = req["reply"].asString();

            if (item_id.isNull() || !req.has("source"))
            {
                Response resp(LLSD(), req);
                resp.error("saveAndCompileScript requires 'item_id' and 'source'.");
                return;
            }

            if (object_id.notNull())
            {
                LLViewerObject* prim = gObjectList.findObject(object_id);
                if (!prim || prim->isDead() || !prim->getRegion())
                {
                    Response resp(LLSD(), req);
                    resp.error("Target prim " + object_id.asString() + " not found.");
                    return;
                }
                LLInventoryItem* item = dynamic_cast<LLInventoryItem*>(prim->getInventoryObject(item_id));
                if (!item || item->getType() != LLAssetType::AT_LSL_TEXT)
                {
                    Response resp(LLSD(), req);
                    resp.error("Script item not found in prim cache (call PrismLSL_listObjectInventory first).");
                    return;
                }
                if (!prim->permModify() || !gAgent.allowOperation(PERM_MODIFY, item->getPermissions(), GP_OBJECT_MANIPULATE))
                {
                    Response resp(LLSD(), req);
                    resp.error("Insufficient permissions to modify script on target prim.");
                    return;
                }

                const std::string url = prim->getRegion()->getCapability("UpdateScriptTask");
                if (url.empty())
                {
                    Response resp(LLSD(), req);
                    resp.error("UpdateScriptTask capability is unavailable in current region.");
                    return;
                }

                const auto* vitem = dynamic_cast<const LLViewerInventoryItem*>(item);
                bool is_running = vitem ? vitem->getIsRunning() : true;
                if (req.has("running"))
                {
                    is_running = req["running"].asBoolean();
                }

                PrismMCPBridge::markReplyAsync(reply_pump, 60.0);

                LLResourceUploadInfo::ptr_t upload_info = std::make_shared<LLScriptAssetUpload>(
                    object_id,
                    item_id,
                    compile_target,
                    is_running,
                    LLUUID::null,
                    source,
                    [reply_pump, object_id, item_id, source, is_running](LLUUID, LLUUID, LLUUID new_asset_id, LLSD response)
                    {
                        // Synchronize any open in-viewer script editor floater
                        LLSD floater_key;
                        floater_key["taskid"] = object_id;
                        floater_key["itemid"] = item_id;
                        if (auto* editor = LLFloaterReg::findTypedInstance<LLLiveLSLEditor>("preview_scriptedit", floater_key))
                        {
                            if (LLScriptEdCore* sed = editor->getScriptEdCore())
                            {
                                sed->setScriptText(LLStringExplicit(source), true);
                                sed->makeEditorPristine();
                            }
                        }

                        LLSD reply;
                        reply["ok"] = true;
                        reply["object_id"] = object_id;
                        reply["item_id"] = item_id;
                        reply["new_asset_id"] = new_asset_id;
                        reply["running"] = is_running;
                        reply["compiled"] = response["compiled"].asBoolean();
                        reply["errors"] = formatCompilerDiagnostics(response);
                        LLEventPumps::instance().obtain(reply_pump).post(reply);
                    },
                    [reply_pump, object_id, item_id](LLUUID, LLUUID, LLSD, std::string reason) -> bool
                    {
                        LLSD reply;
                        reply["ok"] = false;
                        reply["object_id"] = object_id;
                        reply["item_id"] = item_id;
                        reply["error"] = "UpdateScriptTask failed: " + reason;
                        LLEventPumps::instance().obtain(reply_pump).post(reply);
                        return false;
                    });
                LLViewerAssetUpload::EnqueueInventoryUpload(url, upload_info);
                return;
            }

            // Agent inventory script upload
            LLViewerInventoryItem* item = gInventory.getItem(item_id);
            if (!item || item->getType() != LLAssetType::AT_LSL_TEXT)
            {
                Response resp(LLSD(), req);
                resp.error("Agent inventory LSL script " + item_id.asString() + " not found.");
                return;
            }
            if (!gAgent.allowOperation(PERM_MODIFY, item->getPermissions(), GP_OBJECT_MANIPULATE))
            {
                Response resp(LLSD(), req);
                resp.error("Insufficient permissions to modify inventory script.");
                return;
            }
            const std::string url = gAgent.getRegion() ? gAgent.getRegion()->getCapability("UpdateScriptAgent") : std::string();
            if (url.empty())
            {
                Response resp(LLSD(), req);
                resp.error("UpdateScriptAgent capability is unavailable in current region.");
                return;
            }

            PrismMCPBridge::markReplyAsync(reply_pump, 60.0);

            LLResourceUploadInfo::ptr_t upload_info = std::make_shared<LLScriptAssetUpload>(
                item_id,
                compile_target,
                source,
                [reply_pump, item_id, source](LLUUID, LLUUID, LLUUID new_asset_id, LLSD response)
                {
                    if (auto* preview = LLFloaterReg::findTypedInstance<LLPreviewLSL>("preview_script", LLSD(item_id)))
                    {
                        if (LLScriptEdCore* sed = preview->getScriptEdCore())
                        {
                            sed->setScriptText(LLStringExplicit(source), true);
                            sed->makeEditorPristine();
                        }
                    }

                    LLSD reply;
                    reply["ok"] = true;
                    reply["item_id"] = item_id;
                    reply["new_asset_id"] = new_asset_id;
                    reply["compiled"] = response["compiled"].asBoolean();
                    reply["errors"] = formatCompilerDiagnostics(response);
                    LLEventPumps::instance().obtain(reply_pump).post(reply);
                },
                [reply_pump, item_id](LLUUID, LLUUID, LLSD, std::string reason) -> bool
                {
                    LLSD reply;
                    reply["ok"] = false;
                    reply["item_id"] = item_id;
                    reply["error"] = "UpdateScriptAgent failed: " + reason;
                    LLEventPumps::instance().obtain(reply_pump).post(reply);
                    return false;
                });
            LLViewerAssetUpload::EnqueueInventoryUpload(url, upload_info);
        }

        void createScript(const LLSD& req)
        {
            const std::string name = req.has("name") && !req["name"].asString().empty()
                ? req["name"].asString()
                : std::string("New Script");
            const std::string source = req.has("source") ? req["source"].asString() : std::string();
            std::string compile_target = req.has("target") ? req["target"].asString() : std::string("mono");
            if (compile_target != "mono" && compile_target != "lsl2")
            {
                compile_target = "mono";
            }
            const LLUUID object_id = req.has("object_id") ? req["object_id"].asUUID() : LLUUID::null;
            const std::string reply_pump = req["reply"].asString();

            if (object_id.notNull())
            {
                LLViewerObject* prim = gObjectList.findObject(object_id);
                if (!prim || prim->isDead() || !prim->getRegion())
                {
                    Response resp(LLSD(), req);
                    resp.error("Target prim " + object_id.asString() + " not found.");
                    return;
                }
                if (!prim->permModify())
                {
                    Response resp(LLSD(), req);
                    resp.error("Insufficient permissions to create a script inside target prim.");
                    return;
                }
                if (prim->getRegion()->getCapability("CreateTaskInventoryItem").empty())
                {
                    Response resp(LLSD(), req);
                    resp.error("CreateTaskInventoryItem capability is unavailable in current region.");
                    return;
                }

                LLPermissions perms;
                perms.init(gAgent.getID(), gAgent.getID(), LLUUID::null, LLUUID::null);
                perms.initMasks(
                    PERM_ALL,
                    PERM_ALL,
                    LLFloaterPerms::getEveryonePerms("Scripts"),
                    LLFloaterPerms::getGroupPerms("Scripts"),
                    PERM_MOVE | LLFloaterPerms::getNextOwnerPerms("Scripts"));

                std::string desc;
                LLViewerAssetType::generateDescriptionFor(LLAssetType::AT_LSL_TEXT, desc);

                LLSD cap_params;
                cap_params["enabled"] = req.has("running") ? req["running"].asBoolean() : true;
                cap_params["vm"] = compile_target;

                PrismMCPBridge::markReplyAsync(reply_pump, 60.0);

                const bool want_running = cap_params["enabled"].asBoolean();
                prim->createInventoryItem(
                    LLAssetType::AT_LSL_TEXT,
                    LLInventoryType::IT_LSL,
                    SST_LSL,
                    name,
                    desc,
                    perms,
                    cap_params,
                    [reply_pump, object_id, source, compile_target, want_running](bool success, const LLSD& cap_resp)
                    {
                        if (!success || !cap_resp.has("item_id") || cap_resp["item_id"].asUUID().isNull())
                        {
                            LLSD err;
                            err["ok"] = false;
                            err["object_id"] = object_id;
                            err["error"] = "CreateTaskInventoryItem failed.";
                            LLEventPumps::instance().obtain(reply_pump).post(err);
                            return;
                        }

                        const LLUUID created_item_id = cap_resp["item_id"].asUUID();
                        LLViewerObject* live_prim = gObjectList.findObject(object_id);
                        if (live_prim)
                        {
                            live_prim->requestInventory();
                        }

                        if (source.empty())
                        {
                            LLSD reply;
                            reply["ok"] = true;
                            reply["object_id"] = object_id;
                            reply["item_id"] = created_item_id;
                            reply["compiled"] = false;
                            LLEventPumps::instance().obtain(reply_pump).post(reply);
                            return;
                        }

                        const std::string url = (live_prim && live_prim->getRegion())
                            ? live_prim->getRegion()->getCapability("UpdateScriptTask")
                            : std::string();
                        if (url.empty())
                        {
                            LLSD err;
                            err["ok"] = false;
                            err["object_id"] = object_id;
                            err["item_id"] = created_item_id;
                            err["error"] = "Script created, but UpdateScriptTask capability is unavailable.";
                            LLEventPumps::instance().obtain(reply_pump).post(err);
                            return;
                        }

                        LLResourceUploadInfo::ptr_t upload_info = std::make_shared<LLScriptAssetUpload>(
                            object_id,
                            created_item_id,
                            compile_target,
                            want_running,
                            LLUUID::null,
                            source,
                            [reply_pump, object_id, created_item_id, want_running](LLUUID, LLUUID, LLUUID new_asset_id, LLSD response)
                            {
                                LLSD reply;
                                reply["ok"] = true;
                                reply["object_id"] = object_id;
                                reply["item_id"] = created_item_id;
                                reply["new_asset_id"] = new_asset_id;
                                reply["running"] = want_running;
                                reply["compiled"] = response["compiled"].asBoolean();
                                reply["errors"] = formatCompilerDiagnostics(response);
                                LLEventPumps::instance().obtain(reply_pump).post(reply);
                            },
                            [reply_pump, object_id, created_item_id](LLUUID, LLUUID, LLSD, std::string reason) -> bool
                            {
                                LLSD reply;
                                reply["ok"] = false;
                                reply["object_id"] = object_id;
                                reply["item_id"] = created_item_id;
                                reply["error"] = "Initial UpdateScriptTask failed: " + reason;
                                LLEventPumps::instance().obtain(reply_pump).post(reply);
                                return false;
                            });
                        LLViewerAssetUpload::EnqueueInventoryUpload(url, upload_info);
                    });
                return;
            }

            // Create in Agent Inventory
            LLUUID parent_folder = req.has("folder_id") ? req["folder_id"].asUUID() : LLUUID::null;
            if (parent_folder.isNull())
            {
                parent_folder = gInventory.findCategoryUUIDForType(LLFolderType::FT_LSL_TEXT);
            }
            if (parent_folder.isNull())
            {
                Response resp(LLSD(), req);
                resp.error("Could not resolve target Scripts inventory folder.");
                return;
            }

            std::string desc;
            LLViewerAssetType::generateDescriptionFor(LLAssetType::AT_LSL_TEXT, desc);

            PrismMCPBridge::markReplyAsync(reply_pump, 60.0);
            LLPointer<LLInventoryCallback> cb = new AgentScriptCreatedCallback(reply_pump, source, compile_target);
            create_inventory_item(
                gAgent.getID(),
                gAgent.getSessionID(),
                parent_folder,
                LLTransactionID::tnull,
                name,
                desc,
                LLAssetType::AT_LSL_TEXT,
                LLInventoryType::IT_LSL,
                SST_LSL,
                PERM_MOVE | LLFloaterPerms::getNextOwnerPerms("Scripts"),
                cb);
        }

        void setScriptRunning(const LLSD& req)
        {
            Response response(LLSD(), req);
            const LLUUID object_id = req["object_id"].asUUID();
            const LLUUID item_id = req["item_id"].asUUID();
            if (object_id.isNull() || item_id.isNull() || !req.has("running"))
            {
                response.error("setScriptRunning requires 'object_id', 'item_id', and boolean 'running'.");
                return;
            }

            LLViewerObject* prim = gObjectList.findObject(object_id);
            if (!prim || prim->isDead() || !prim->getRegion())
            {
                response.error("Target prim " + object_id.asString() + " not found.");
                return;
            }
            LLInventoryItem* item = dynamic_cast<LLInventoryItem*>(prim->getInventoryObject(item_id));
            if (!item || item->getType() != LLAssetType::AT_LSL_TEXT)
            {
                response.error("Script item not found in prim cache (call PrismLSL_listObjectInventory first).");
                return;
            }
            if (!prim->permModify() || !gAgent.allowOperation(PERM_MODIFY, item->getPermissions(), GP_OBJECT_MANIPULATE))
            {
                response.error("Insufficient permissions to change script running state.");
                return;
            }

            const bool running = req["running"].asBoolean();
            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_SetScriptRunning);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->nextBlockFast(_PREHASH_Script);
            msg->addUUIDFast(_PREHASH_ObjectID, object_id);
            msg->addUUIDFast(_PREHASH_ItemID, item_id);
            msg->addBOOLFast(_PREHASH_Running, running);
            msg->sendReliable(prim->getRegion()->getHost());

            response["ok"] = true;
            response["object_id"] = object_id;
            response["item_id"] = item_id;
            response["running"] = running;
        }

        void resetScript(const LLSD& req)
        {
            Response response(LLSD(), req);
            const LLUUID object_id = req["object_id"].asUUID();
            const LLUUID item_id = req["item_id"].asUUID();
            if (object_id.isNull() || item_id.isNull())
            {
                response.error("resetScript requires 'object_id' and 'item_id'.");
                return;
            }

            LLViewerObject* prim = gObjectList.findObject(object_id);
            if (!prim || prim->isDead() || !prim->getRegion())
            {
                response.error("Target prim " + object_id.asString() + " not found.");
                return;
            }
            LLInventoryItem* item = dynamic_cast<LLInventoryItem*>(prim->getInventoryObject(item_id));
            if (!item || item->getType() != LLAssetType::AT_LSL_TEXT)
            {
                response.error("Script item not found in prim cache (call PrismLSL_listObjectInventory first).");
                return;
            }
            if (!prim->permModify() || !gAgent.allowOperation(PERM_MODIFY, item->getPermissions(), GP_OBJECT_MANIPULATE))
            {
                response.error("Insufficient permissions to reset script.");
                return;
            }

            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_ScriptReset);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->nextBlockFast(_PREHASH_Script);
            msg->addUUIDFast(_PREHASH_ObjectID, object_id);
            msg->addUUIDFast(_PREHASH_ItemID, item_id);
            msg->sendReliable(prim->getRegion()->getHost());

            response["ok"] = true;
            response["object_id"] = object_id;
            response["item_id"] = item_id;
        }

        void getScriptOutput(const LLSD& req)
        {
            Response response(LLSD(), req);
            if (RlvHandler::isEnabled() && gRlvHandler.hasBehaviour(RLV_BHVR_RECVCHAT))
            {
                response.error("RLVa restriction active (@recvchat): reading script/object chat output is blocked.");
                return;
            }

            const S32 limit = llclamp(req.has("limit") ? req["limit"].asInteger() : 50, 1, 256);
            const std::string filter = req.has("channel_filter") ? req["channel_filter"].asString() : std::string("all");
            const LLUUID filter_obj = req.has("object_id") ? req["object_id"].asUUID() : LLUUID::null;
            const bool clear_after = req.has("clear") ? req["clear"].asBoolean() : false;

            LLSD arr = LLSD::emptyArray();
            for (auto it = sScriptChatBuffer.rbegin(); it != sScriptChatBuffer.rend() && arr.size() < limit; ++it)
            {
                if (filter == "debug" && it->mChatType != CHAT_TYPE_DEBUG_MSG)
                {
                    continue;
                }
                if (filter == "owner" && it->mChatType != CHAT_TYPE_OWNER)
                {
                    continue;
                }
                if (filter_obj.notNull() && it->mFromId != filter_obj)
                {
                    continue;
                }
                LLSD row;
                row["timestamp_utc"] = it->mTimestampUtc;
                row["from_id"] = it->mFromId;
                row["owner_id"] = it->mOwnerId;
                row["from_name"] = it->mFromName;
                row["channel"] = (it->mChatType == CHAT_TYPE_DEBUG_MSG)
                    ? "debug"
                    : ((it->mChatType == CHAT_TYPE_OWNER) ? "owner_say" : "object_chat");
                row["text"] = it->mText;
                arr.append(row);
            }

            if (clear_after)
            {
                sScriptChatBuffer.clear();
            }

            response["ok"] = true;
            response["count"] = static_cast<S32>(arr.size());
            response["messages"] = arr;
        }
    };

    //=========================================================================
    // Shared Helpers for Social, Messaging, Groups, World, Nav & Inventory
    //=========================================================================
    std::string toLowerTrimmed(std::string s)
    {
        LLStringUtil::trim(s);
        std::transform(s.begin(), s.end(), s.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    std::string normalizeUsernameQuery(std::string q)
    {
        q = toLowerTrimmed(q);
        const size_t dot = q.find('.');
        if (dot != std::string::npos)
        {
            if (q.substr(dot + 1) == "resident")
            {
                return q.substr(0, dot);
            }
            return q;
        }
        const size_t sp = q.find(' ');
        if (sp != std::string::npos)
        {
            std::string first = q.substr(0, sp);
            std::string last = q.substr(sp + 1);
            LLStringUtil::trim(last);
            if (last == "resident")
            {
                return first;
            }
            return first + "." + last;
        }
        return q;
    }

    struct ResolvedAvatarInfo
    {
        LLUUID      mId;
        std::string mDisplayName;
        std::string mUsername;
        std::string mLegacyName;
        std::string mAlias;
        std::string mSource;
        bool        mIsFriend{ false };
        bool        mIsOnline{ false };
        S32         mMatchTier{ 0 }; // 3 = exact username/legacy/alias, 2 = exact display name, 1 = substring
    };

    LLSD resolvedAvatarToLlsd(const ResolvedAvatarInfo& info)
    {
        LLSD row;
        row["avatar_id"] = info.mId;
        row["display_name"] = info.mDisplayName;
        row["username"] = info.mUsername;
        row["legacy_name"] = info.mLegacyName;
        if (!info.mAlias.empty())
        {
            row["contact_set_alias"] = info.mAlias;
        }
        row["source"] = info.mSource;
        row["is_friend"] = info.mIsFriend;
        row["is_online"] = info.mIsOnline;
        return row;
    }

    void populateCachedAvatarInfo(const LLUUID& av_id, const std::string& source, ResolvedAvatarInfo& out)
    {
        out.mId = av_id;
        out.mSource = source;
        out.mIsFriend = LLAvatarTracker::instance().isBuddy(av_id);
        out.mIsOnline = out.mIsFriend && LLAvatarTracker::instance().isBuddyOnline(av_id);
        if (LGGContactSets::instance().hasPseudonym(av_id))
        {
            out.mAlias = LGGContactSets::instance().getPseudonym(av_id);
        }
        LLAvatarName av_name;
        if (LLAvatarNameCache::get(av_id, &av_name))
        {
            out.mDisplayName = av_name.getDisplayName();
            out.mUsername = av_name.getUserName();
            out.mLegacyName = av_name.getAccountName();
        }
    }

    S32 scoreAvatarNameMatch(
        const std::string& query_lower,
        const std::string& query_norm_user,
        const ResolvedAvatarInfo& info)
    {
        const std::string user_low = toLowerTrimmed(info.mUsername);
        const std::string user_norm = normalizeUsernameQuery(info.mUsername);
        const std::string leg_low = toLowerTrimmed(info.mLegacyName);
        const std::string leg_norm = normalizeUsernameQuery(info.mLegacyName);
        const std::string disp_low = toLowerTrimmed(info.mDisplayName);
        const std::string alias_low = toLowerTrimmed(info.mAlias);

        if ((!user_norm.empty() && user_norm == query_norm_user) ||
            (!user_low.empty() && user_low == query_lower) ||
            (!leg_low.empty() && leg_low == query_lower) ||
            (!leg_norm.empty() && leg_norm == query_norm_user) ||
            (!alias_low.empty() && alias_low == query_lower))
        {
            return 3;
        }
        if (!disp_low.empty() && disp_low == query_lower)
        {
            return 2;
        }
        if ((!alias_low.empty() && alias_low.find(query_lower) != std::string::npos) ||
            (!disp_low.empty() && disp_low.find(query_lower) != std::string::npos) ||
            (!user_low.empty() && user_low.find(query_lower) != std::string::npos) ||
            (!leg_low.empty() && leg_low.find(query_lower) != std::string::npos))
        {
            return 1;
        }
        return 0;
    }

    void postReplyMap(const std::string& reply_pump, const LLSD& payload)
    {
        if (!reply_pump.empty())
        {
            LLEventPumps::instance().obtain(reply_pump).post(payload);
        }
    }

    void postErrorReply(const std::string& reply_pump, const std::string& msg)
    {
        LLSD err;
        err["ok"] = false;
        err["error"] = msg;
        postReplyMap(reply_pump, err);
    }

    using AvatarResolvedCallback = std::function<void(const ResolvedAvatarInfo&)>;

    void resolveAvatarTargetAsync(
        const std::string& target_raw,
        const std::string& reply_pump,
        AvatarResolvedCallback on_resolved,
        bool allow_candidates_success = false)
    {
        std::string trimmed = target_raw;
        LLStringUtil::trim(trimmed);
        if (trimmed.empty())
        {
            postErrorReply(reply_pump, "Missing or empty avatar 'target' parameter.");
            return;
        }

        if (LLUUID::validate(trimmed))
        {
            const LLUUID av_id(trimmed);
            if (av_id.isNull())
            {
                postErrorReply(reply_pump, "Target avatar UUID cannot be null.");
                return;
            }
            ResolvedAvatarInfo info;
            populateCachedAvatarInfo(av_id, "uuid", info);
            if (!info.mDisplayName.empty() || !info.mUsername.empty())
            {
                on_resolved(info);
                return;
            }
            PrismMCPBridge::markReplyAsync(reply_pump, 15.0);
            LLAvatarNameCache::get(av_id,
                [av_id, on_resolved](const LLUUID&, const LLAvatarName& av_name)
                {
                    ResolvedAvatarInfo resolved;
                    populateCachedAvatarInfo(av_id, "uuid", resolved);
                    resolved.mDisplayName = av_name.getDisplayName();
                    resolved.mUsername = av_name.getUserName();
                    resolved.mLegacyName = av_name.getAccountName();
                    on_resolved(resolved);
                });
            return;
        }

        const std::string q_low = toLowerTrimmed(trimmed);
        const std::string q_user = normalizeUsernameQuery(trimmed);

        std::map<LLUUID, ResolvedAvatarInfo> candidate_map;
        auto consider = [&](const LLUUID& id, const std::string& src, const std::string& fallback_name = std::string())
        {
            if (id.isNull() || id == gAgent.getID())
            {
                return;
            }
            auto it = candidate_map.find(id);
            ResolvedAvatarInfo info;
            if (it != candidate_map.end())
            {
                info = it->second;
            }
            else
            {
                populateCachedAvatarInfo(id, src, info);
            }
            if (info.mDisplayName.empty() && !fallback_name.empty())
            {
                info.mDisplayName = fallback_name;
            }
            const S32 score = scoreAvatarNameMatch(q_low, q_user, info);
            if (score > info.mMatchTier)
            {
                info.mMatchTier = score;
                candidate_map[id] = info;
            }
        };

        // 1. Friends
        LLAvatarTracker::buddy_map_t buddies;
        LLAvatarTracker::instance().copyBuddyList(buddies);
        for (const auto& kv : buddies)
        {
            consider(kv.first, "friend");
        }

        // 2. Contact Sets & Pseudonyms
        for (const LLUUID& id : LGGContactSets::instance().getFriendsInAnySet())
        {
            consider(id, "contact_set");
        }
        for (const LLUUID& id : LGGContactSets::instance().getListOfNonFriends())
        {
            consider(id, "contact_set");
        }
        for (const LLUUID& id : LGGContactSets::instance().getListOfPseudonymAvs())
        {
            consider(id, "contact_set_alias");
        }

        // 3. Active P2P IM Sessions
        for (const auto& kv : LLIMModel::instance().mId2SessionMap)
        {
            const LLIMModel::LLIMSession* sess = kv.second;
            if (sess && sess->isP2PSessionType() && sess->mOtherParticipantID.notNull())
            {
                consider(sess->mOtherParticipantID, "active_im", sess->mName);
            }
        }

        // 4. Nearby Avatars
        const bool block_nearby_names = RlvHandler::isEnabled() &&
            (gRlvHandler.hasBehaviour(RLV_BHVR_SHOWNAMES) || gRlvHandler.hasBehaviour(RLV_BHVR_SHOWNEARBY));
        if (!block_nearby_names)
        {
            uuid_vec_t nearby_ids;
            LLWorld::instance().getAvatars(&nearby_ids, nullptr, gAgent.getPositionGlobal(), 4096.0f);
            for (const LLUUID& id : nearby_ids)
            {
                consider(id, "nearby");
            }
        }

        S32 best_tier = 0;
        for (const auto& kv : candidate_map)
        {
            best_tier = llmax(best_tier, kv.second.mMatchTier);
        }

        if (best_tier > 0)
        {
            std::vector<ResolvedAvatarInfo> winners;
            for (const auto& kv : candidate_map)
            {
                if (kv.second.mMatchTier == best_tier)
                {
                    winners.push_back(kv.second);
                }
            }
            if (winners.size() == 1)
            {
                on_resolved(winners.front());
                return;
            }

            std::sort(winners.begin(), winners.end(),
                [](const ResolvedAvatarInfo& a, const ResolvedAvatarInfo& b)
                {
                    if (a.mIsOnline != b.mIsOnline) return a.mIsOnline > b.mIsOnline;
                    if (a.mIsFriend != b.mIsFriend) return a.mIsFriend > b.mIsFriend;
                    return a.mDisplayName < b.mDisplayName;
                });

            LLSD resp;
            resp["ok"] = allow_candidates_success;
            resp["ambiguous"] = true;
            resp["query"] = trimmed;
            if (!allow_candidates_success)
            {
                resp["error"] = "Multiple avatars matched '" + trimmed + "'. Pass an exact avatar_id UUID or unique username.";
            }
            LLSD arr = LLSD::emptyArray();
            for (const auto& w : winners)
            {
                arr.append(resolvedAvatarToLlsd(w));
            }
            resp["candidates"] = arr;
            resp["count"] = static_cast<S32>(winners.size());
            postReplyMap(reply_pump, resp);
            return;
        }

        // 5. Fallback to Simulator AvatarPickerSearch HTTP Capability
        std::string cap_url = gAgent.getRegion() ? gAgent.getRegion()->getCapability("AvatarPickerSearch") : std::string();
        if (cap_url.empty())
        {
            postErrorReply(reply_pump, "No local match for '" + trimmed + "' and AvatarPickerSearch capability is unavailable.");
            return;
        }

        std::string search_term = trimmed;
        const size_t sep = search_term.find_first_of(" ._");
        if (sep != std::string::npos)
        {
            std::string first = search_term.substr(0, sep);
            std::string last = search_term.substr(sep + 1);
            LLStringUtil::trim(last);
            if (toLowerTrimmed(last) == "resident")
            {
                search_term = first;
            }
        }
        const std::string full_url = cap_url + "?page_size=25&names=" + LLURI::escape(search_term);

        PrismMCPBridge::markReplyAsync(reply_pump, 20.0);
        LLCoros::instance().launch("PrismMCPAvatarSearchCoro",
            [full_url, trimmed, q_low, q_user, reply_pump, on_resolved, allow_candidates_success]()
            {
                LLCore::HttpRequest::policy_t policy(LLCore::HttpRequest::DEFAULT_POLICY_ID);
                auto adapter = std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("PrismMCPAvatarSearch", policy);
                auto request = std::make_shared<LLCore::HttpRequest>();
                auto opts = std::make_shared<LLCore::HttpOptions>();
                opts->setTimeout(15U);

                LLSD result = adapter->getAndSuspend(request, full_url, opts);
                LLSD http_res = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
                LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(http_res);
                if (!status)
                {
                    postErrorReply(reply_pump, "AvatarPickerSearch failed for '" + trimmed + "': " + status.toString());
                    return;
                }

                const LLSD agents = result["agents"];
                if (!agents.isArray() || agents.size() == 0)
                {
                    postErrorReply(reply_pump, "No avatar found matching '" + trimmed + "'.");
                    return;
                }

                std::vector<ResolvedAvatarInfo> matches;
                S32 top_tier = 0;
                for (const auto& ag : llsd::inArray(agents))
                {
                    const LLUUID id = ag["id"].asUUID();
                    if (id.isNull()) continue;
                    ResolvedAvatarInfo info;
                    populateCachedAvatarInfo(id, "grid_search", info);
                    if (ag.has("display_name") && !ag["display_name"].asString().empty())
                        info.mDisplayName = ag["display_name"].asString();
                    if (ag.has("username") && !ag["username"].asString().empty())
                        info.mUsername = ag["username"].asString();
                    if (ag.has("legacy_first_name"))
                    {
                        std::string first = ag["legacy_first_name"].asString();
                        std::string last = ag["legacy_last_name"].asString();
                        info.mLegacyName = (toLowerTrimmed(last) == "resident" || last.empty()) ? first : (first + " " + last);
                    }
                    info.mMatchTier = llmax(1, scoreAvatarNameMatch(q_low, q_user, info));
                    top_tier = llmax(top_tier, info.mMatchTier);
                    matches.push_back(std::move(info));
                }

                std::vector<ResolvedAvatarInfo> tier_matches;
                for (const auto& m : matches)
                {
                    if (m.mMatchTier == top_tier)
                    {
                        tier_matches.push_back(m);
                    }
                }

                if (tier_matches.size() == 1)
                {
                    on_resolved(tier_matches.front());
                    return;
                }

                LLSD resp;
                resp["ok"] = allow_candidates_success;
                resp["ambiguous"] = (tier_matches.size() > 1);
                resp["query"] = trimmed;
                if (!allow_candidates_success)
                {
                    resp["error"] = "Multiple grid avatars matched '" + trimmed + "'. Pass an exact avatar_id UUID or unique username.";
                }
                LLSD arr = LLSD::emptyArray();
                for (const auto& m : tier_matches)
                {
                    arr.append(resolvedAvatarToLlsd(m));
                }
                resp["candidates"] = arr;
                resp["count"] = static_cast<S32>(tier_matches.size());
                postReplyMap(reply_pump, resp);
            });
    }

    bool executeSendLocalOrChannelChat(const LLSD& req, LLSD& out_resp)
    {
        if (!req.has("message"))
        {
            out_resp["ok"] = false;
            out_resp["error"] = "sendChat requires a 'message' string.";
            return false;
        }
        const std::string text = req["message"].asString();
        const S32 channel = req.has("channel") ? req["channel"].asInteger() : 0;
        if (channel >= CHAT_CHANNEL_DEBUG)
        {
            out_resp["ok"] = false;
            out_resp["error"] = "Invalid chat channel (must be < DEBUG_CHANNEL).";
            return false;
        }

        if (RlvHandler::isEnabled())
        {
            if (channel == 0 && gRlvHandler.hasBehaviour(RLV_BHVR_SENDCHAT))
            {
                out_resp["ok"] = false;
                out_resp["error"] = "RLVa restriction active (@sendchat): sending nearby chat is blocked.";
                return false;
            }
            if (channel != 0 && !RlvActions::canSendChannel(channel))
            {
                out_resp["ok"] = false;
                out_resp["error"] = "RLVa restriction active (@sendchannel): sending on channel " + std::to_string(channel) + " is blocked.";
                return false;
            }
        }

        EChatType chat_type = CHAT_TYPE_NORMAL;
        std::string type_str = req.has("type") ? toLowerTrimmed(req["type"].asString()) : std::string("normal");
        if (type_str == "whisper")
        {
            chat_type = CHAT_TYPE_WHISPER;
        }
        else if (type_str == "shout")
        {
            chat_type = CHAT_TYPE_SHOUT;
        }

        const bool animate = (channel == 0) && gSavedSettings.getBOOL("PlayChatAnim");
        const LLWString wtext = utf8str_to_wstring(text);
        FSNearbyChat::sendChatFromViewer(wtext, wtext, chat_type, animate, channel);

        out_resp["ok"] = true;
        out_resp["channel"] = channel;
        out_resp["type"] = (chat_type == CHAT_TYPE_WHISPER) ? "whisper" : ((chat_type == CHAT_TYPE_SHOUT) ? "shout" : "normal");
        out_resp["message"] = text;
        return true;
    }

    //=========================================================================
    // 5. PrismChat LLEventAPI (Messaging, IMs, Local Chat & Disk Transcripts)
    //=========================================================================
    class PrismChatListener final : public LLEventAPI
    {
    public:
        PrismChatListener()
            : LLEventAPI("PrismChat", "Local/channel chat, 1-on-1 & group IMs, active sessions, and live + disk chat transcripts")
        {
            add("sendChat",
                "Send nearby chat or positive/negative LSL channel chat (whisper, normal, shout).",
                &PrismChatListener::sendChat,
                LLSDMap("reply", LLSD()));
            add("sendIM",
                "Resolve target avatar by UUID/username/display name/Contact Set alias, open/activate the viewer IM tab, and send a 1-on-1 instant message.",
                &PrismChatListener::sendIM,
                LLSDMap("reply", LLSD()));
            add("startIM",
                "Open and activate a 1-on-1 IM conversation tab with the target avatar.",
                &PrismChatListener::startIM,
                LLSDMap("reply", LLSD()));
            add("closeIM",
                "Close an active IM session by target avatar/group or session_id.",
                &PrismChatListener::closeIM,
                LLSDMap("reply", LLSD()));
            add("sendTypingState",
                "Send a 1-on-1 IM typing start or stop indicator to a target avatar.",
                &PrismChatListener::sendTypingState,
                LLSDMap("reply", LLSD()));
            add("listIMSessions",
                "List all open in-memory IM sessions (1-on-1, group, ad-hoc) with unread counts.",
                &PrismChatListener::listIMSessions,
                LLSDMap("reply", LLSD()));
            add("getIMHistory",
                "Read live session messages and saved disk transcript history for an avatar or group IM, clearing unread badges on open sessions.",
                &PrismChatListener::getIMHistory,
                LLSDMap("reply", LLSD()));
            add("getChatHistory",
                "Read nearby local chat from the live session buffer and saved disk chat transcript.",
                &PrismChatListener::getChatHistory,
                LLSDMap("reply", LLSD()));
            add("listTranscripts",
                "List saved local chat and IM transcript files available on disk.",
                &PrismChatListener::listTranscripts,
                LLSDMap("reply", LLSD()));
        }

    private:
        void sendChat(const LLSD& req)
        {
            LLSD out;
            const bool ok = executeSendLocalOrChannelChat(req, out);
            Response resp(out, req);
            if (!ok)
            {
                resp.error(out["error"].asString());
            }
        }

        void sendIM(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string target = req["target"].asString();
            if (!req.has("message") || req["message"].asString().empty())
            {
                Response resp(LLSD(), req);
                resp.error("sendIM requires a non-empty 'message' string.");
                return;
            }
            const std::string message = req["message"].asString();

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump, message](const ResolvedAvatarInfo& resolved)
                {
                    if (RlvHandler::isEnabled() &&
                        (!RlvActions::canStartIM(resolved.mId) || !RlvActions::canSendIM(resolved.mId)))
                    {
                        postErrorReply(reply_pump, "RLVa restriction active (@startim/@sendim): cannot send IM to target avatar.");
                        return;
                    }

                    std::string session_label = !resolved.mDisplayName.empty()
                        ? resolved.mDisplayName
                        : (!resolved.mLegacyName.empty() ? resolved.mLegacyName : resolved.mId.asString());
                    const LLUUID session_id = gIMMgr->addSession(session_label, IM_NOTHING_SPECIAL, resolved.mId);
                    FSFloaterIM* floater = (session_id.notNull()) ? FSFloaterIM::show(session_id) : nullptr;
                    if (floater)
                    {
                        floater->sendMsg(message);
                    }
                    else
                    {
                        std::string full_name;
                        LLAgentUI::buildFullname(full_name);
                        send_improved_im(resolved.mId, full_name, message, IM_ONLINE, IM_NOTHING_SPECIAL, session_id);
                        if (session_id.notNull())
                        {
                            LLIMModel::instance().addMessage(session_id, full_name, gAgent.getID(), message, true);
                        }
                    }

                    LLSD reply;
                    reply["ok"] = true;
                    reply["session_id"] = session_id;
                    reply["recipient"] = resolvedAvatarToLlsd(resolved);
                    reply["message"] = message;
                    reply["floater_opened"] = (floater != nullptr);
                    postReplyMap(reply_pump, reply);
                });
        }

        void startIM(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string target = req["target"].asString();

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump](const ResolvedAvatarInfo& resolved)
                {
                    if (RlvHandler::isEnabled() && !RlvActions::canStartIM(resolved.mId))
                    {
                        postErrorReply(reply_pump, "RLVa restriction active (@startim): cannot start IM session with target avatar.");
                        return;
                    }
                    std::string session_label = !resolved.mDisplayName.empty()
                        ? resolved.mDisplayName
                        : (!resolved.mLegacyName.empty() ? resolved.mLegacyName : resolved.mId.asString());
                    const LLUUID session_id = gIMMgr->addSession(session_label, IM_NOTHING_SPECIAL, resolved.mId);
                    FSFloaterIM* floater = (session_id.notNull()) ? FSFloaterIM::show(session_id) : nullptr;

                    LLSD reply;
                    reply["ok"] = session_id.notNull();
                    reply["session_id"] = session_id;
                    reply["recipient"] = resolvedAvatarToLlsd(resolved);
                    reply["floater_opened"] = (floater != nullptr);
                    postReplyMap(reply_pump, reply);
                });
        }

        void closeIM(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            if (req.has("session_id") && req["session_id"].asUUID().notNull())
            {
                const LLUUID session_id = req["session_id"].asUUID();
                if (FSFloaterIM* fl = FSFloaterIM::findInstance(session_id))
                {
                    fl->closeFloater();
                }
                const bool left = gIMMgr->leaveSession(session_id);
                Response resp(LLSD(), req);
                resp["ok"] = true;
                resp["session_id"] = session_id;
                resp["closed"] = left;
                return;
            }

            const std::string target = req["target"].asString();
            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump](const ResolvedAvatarInfo& resolved)
                {
                    const LLUUID session_id = LLIMMgr::computeSessionID(IM_NOTHING_SPECIAL, resolved.mId);
                    if (FSFloaterIM* fl = FSFloaterIM::findInstance(session_id))
                    {
                        fl->closeFloater();
                    }
                    const bool left = gIMMgr->leaveSession(session_id);
                    LLSD reply;
                    reply["ok"] = true;
                    reply["session_id"] = session_id;
                    reply["recipient"] = resolvedAvatarToLlsd(resolved);
                    reply["closed"] = left;
                    postReplyMap(reply_pump, reply);
                });
        }

        void sendTypingState(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string target = req["target"].asString();
            const bool typing = !req.has("typing") || req["typing"].asBoolean();

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump, typing](const ResolvedAvatarInfo& resolved)
                {
                    if (RlvHandler::isEnabled() && !RlvActions::canSendIM(resolved.mId))
                    {
                        postErrorReply(reply_pump, "RLVa restriction active (@sendim): cannot send typing indicator.");
                        return;
                    }
                    const LLUUID session_id = LLIMMgr::computeSessionID(IM_NOTHING_SPECIAL, resolved.mId);
                    std::string full_name;
                    LLAgentUI::buildFullname(full_name);
                    send_improved_im(
                        resolved.mId,
                        full_name,
                        std::string(),
                        IM_ONLINE,
                        typing ? IM_TYPING_START : IM_TYPING_STOP,
                        session_id);

                    LLSD reply;
                    reply["ok"] = true;
                    reply["session_id"] = session_id;
                    reply["recipient_id"] = resolved.mId;
                    reply["typing"] = typing;
                    postReplyMap(reply_pump, reply);
                });
        }

        void listIMSessions(const LLSD& req)
        {
            Response resp(LLSD(), req);
            LLSD arr = LLSD::emptyArray();
            for (const auto& kv : LLIMModel::instance().mId2SessionMap)
            {
                const LLIMModel::LLIMSession* sess = kv.second;
                if (!sess) continue;
                if (RlvHandler::isEnabled() && sess->mOtherParticipantID.notNull() &&
                    !RlvActions::canReceiveIM(sess->mOtherParticipantID))
                {
                    continue;
                }
                LLSD row;
                row["session_id"] = sess->mSessionID;
                row["name"] = sess->mName;
                row["other_participant_id"] = sess->mOtherParticipantID;
                row["type"] = sess->isP2PSessionType() ? "p2p" : (sess->isGroupSessionType() ? "group" : "adhoc");
                row["unread_count"] = sess->mNumUnread;
                row["participant_unread_count"] = sess->mParticipantUnreadMessageCount;
                row["live_message_count"] = static_cast<S32>(sess->mMsgs.size());
                row["history_file_name"] = sess->mHistoryFileName;
                arr.append(row);
            }
            resp["ok"] = true;
            resp["count"] = static_cast<S32>(arr.size());
            resp["sessions"] = arr;
        }

        static void collectIMHistoryForTarget(
            const LLUUID& session_id,
            const LLUUID& other_id,
            const std::string& history_file_base,
            bool is_group,
            bool include_disk,
            S32 limit,
            const std::string& search_lower,
            LLSD& out_reply)
        {
            std::vector<LLSD> combined;
            if (include_disk && !history_file_base.empty())
            {
                std::list<LLSD> disk_msgs;
                LLSD load_params;
                load_params["load_all_history"] = true;
                LLLogChat::loadChatHistory(history_file_base, disk_msgs, load_params, is_group);
                for (const LLSD& m : disk_msgs)
                {
                    LLSD entry;
                    entry["source"] = "disk_transcript";
                    entry["time"] = m["time"].asString();
                    entry["from"] = m["from"].asString();
                    if (m.has("from_id")) entry["from_id"] = m["from_id"];
                    entry["text"] = m["message"].asString();
                    combined.push_back(std::move(entry));
                }
            }

            if (LLIMModel::LLIMSession* sess = LLIMModel::instance().findIMSession(session_id))
            {
                std::list<LLSD> live_msgs;
                LLIMModel::instance().getMessages(session_id, live_msgs, 0, true);
                if (FSFloaterIM* fl = FSFloaterIM::findInstance(session_id))
                {
                    fl->updateUnreadMessageNotification(0);
                }
                // mMsgs in LLIMSession stores newest first; reverse for chronological order
                std::vector<LLSD> live_chron(live_msgs.rbegin(), live_msgs.rend());
                for (const LLSD& m : live_chron)
                {
                    if (include_disk && m.has("is_history") && m["is_history"].asBoolean() && !combined.empty())
                    {
                        continue;
                    }
                    LLSD entry;
                    entry["source"] = (m.has("is_history") && m["is_history"].asBoolean()) ? "disk_transcript" : "live_session";
                    entry["time"] = m["time"].asString();
                    entry["from"] = m["from"].asString();
                    entry["from_id"] = m["from_id"].asUUID();
                    entry["text"] = m["message"].asString();
                    combined.push_back(std::move(entry));
                }
            }

            if (!search_lower.empty())
            {
                std::vector<LLSD> filtered;
                for (const LLSD& e : combined)
                {
                    const std::string hay = toLowerTrimmed(e["from"].asString() + " " + e["text"].asString());
                    if (hay.find(search_lower) != std::string::npos)
                    {
                        filtered.push_back(e);
                    }
                }
                combined.swap(filtered);
            }

            const size_t start_idx = (combined.size() > static_cast<size_t>(limit))
                ? (combined.size() - static_cast<size_t>(limit))
                : 0;
            LLSD arr = LLSD::emptyArray();
            for (size_t i = start_idx; i < combined.size(); ++i)
            {
                arr.append(combined[i]);
            }

            out_reply["ok"] = true;
            out_reply["session_id"] = session_id;
            if (other_id.notNull()) out_reply["other_participant_id"] = other_id;
            out_reply["history_file"] = history_file_base;
            out_reply["total_matched"] = static_cast<S32>(combined.size());
            out_reply["count"] = static_cast<S32>(arr.size());
            out_reply["messages"] = arr;
        }

        void getIMHistory(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const S32 limit = llclamp(req.has("limit") ? req["limit"].asInteger() : 50, 1, 500);
            const bool include_disk = !req.has("include_disk_history") || req["include_disk_history"].asBoolean();
            const std::string search_lower = req.has("search") ? toLowerTrimmed(req["search"].asString()) : std::string();

            if (req.has("transcript_file") && !req["transcript_file"].asString().empty())
            {
                LLSD reply;
                collectIMHistoryForTarget(
                    LLUUID::null, LLUUID::null, req["transcript_file"].asString(),
                    false, true, limit, search_lower, reply);
                Response resp(reply, req);
                return;
            }

            if (req.has("session_id") && req["session_id"].asUUID().notNull())
            {
                const LLUUID session_id = req["session_id"].asUUID();
                LLIMModel::LLIMSession* sess = LLIMModel::instance().findIMSession(session_id);
                if (!sess)
                {
                    Response resp(LLSD(), req);
                    resp.error("Active IM session " + session_id.asString() + " not found.");
                    return;
                }
                if (RlvHandler::isEnabled() && sess->mOtherParticipantID.notNull() &&
                    !RlvActions::canReceiveIM(sess->mOtherParticipantID))
                {
                    Response resp(LLSD(), req);
                    resp.error("RLVa restriction active (@recvim): reading IMs for this session is blocked.");
                    return;
                }
                LLSD reply;
                collectIMHistoryForTarget(
                    session_id, sess->mOtherParticipantID, sess->mHistoryFileName,
                    sess->isGroupSessionType(), include_disk, limit, search_lower, reply);
                Response resp(reply, req);
                return;
            }

            const std::string target = req["target"].asString();
            // Check agent groups first by UUID or group name
            const std::string t_low = toLowerTrimmed(target);
            for (const LLGroupData& g : gAgent.mGroups)
            {
                if ((LLUUID::validate(target) && g.mID == LLUUID(target)) ||
                    (!t_low.empty() && toLowerTrimmed(g.mName) == t_low))
                {
                    if (RlvHandler::isEnabled() && !RlvActions::canReceiveIM(g.mID))
                    {
                        Response resp(LLSD(), req);
                        resp.error("RLVa restriction active (@recvim): reading group IMs is blocked.");
                        return;
                    }
                    LLIMModel::LLIMSession* sess = LLIMModel::instance().findIMSession(g.mID);
                    const std::string log_name = sess && !sess->mHistoryFileName.empty()
                        ? sess->mHistoryFileName
                        : LLCacheName::buildUsername(g.mName);
                    LLSD reply;
                    collectIMHistoryForTarget(g.mID, g.mID, log_name, true, include_disk, limit, search_lower, reply);
                    reply["group_name"] = g.mName;
                    Response resp(reply, req);
                    return;
                }
            }

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump, include_disk, limit, search_lower](const ResolvedAvatarInfo& resolved)
                {
                    if (RlvHandler::isEnabled() && !RlvActions::canReceiveIM(resolved.mId))
                    {
                        postErrorReply(reply_pump, "RLVa restriction active (@recvim): reading IMs from target avatar is blocked.");
                        return;
                    }
                    const LLUUID session_id = LLIMMgr::computeSessionID(IM_NOTHING_SPECIAL, resolved.mId);
                    LLIMModel::LLIMSession* sess = LLIMModel::instance().findIMSession(session_id);
                    std::string log_name;
                    if (sess && !sess->mHistoryFileName.empty())
                    {
                        log_name = sess->mHistoryFileName;
                    }
                    else
                    {
                        LLAvatarName av_name;
                        if (LLAvatarNameCache::get(resolved.mId, &av_name))
                        {
                            log_name = av_name.getAccountName();
                        }
                        else if (!resolved.mLegacyName.empty())
                        {
                            log_name = resolved.mLegacyName;
                        }
                        else
                        {
                            log_name = resolved.mUsername;
                        }
                    }

                    LLSD reply;
                    collectIMHistoryForTarget(session_id, resolved.mId, log_name, false, include_disk, limit, search_lower, reply);
                    reply["participant"] = resolvedAvatarToLlsd(resolved);
                    postReplyMap(reply_pump, reply);
                });
        }

        void getChatHistory(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const S32 limit = llclamp(req.has("limit") ? req["limit"].asInteger() : 80, 1, 500);
            const bool include_disk = req.has("include_disk_history") ? req["include_disk_history"].asBoolean() : false;
            const std::string source_filter = req.has("source") ? toLowerTrimmed(req["source"].asString()) : std::string("all");
            const std::string search_lower = req.has("search") ? toLowerTrimmed(req["search"].asString()) : std::string();

            std::vector<LLSD> combined;
            if (include_disk)
            {
                std::list<LLSD> disk_msgs;
                LLSD load_params;
                load_params["load_all_history"] = false;
                LLLogChat::loadChatHistory("chat", disk_msgs, load_params, false);
                for (const LLSD& m : disk_msgs)
                {
                    if (source_filter != "all" && source_filter != "disk")
                    {
                        // disk lines don't carry separate source enum unless LLSD
                    }
                    LLSD row;
                    row["origin"] = "disk_transcript";
                    row["timestamp"] = m["time"].asString();
                    row["from_name"] = m["from"].asString();
                    row["text"] = m["message"].asString();
                    combined.push_back(std::move(row));
                }
            }

            for (const ScriptChatRecord& rec : sNearbyChatBuffer)
            {
                const char* src_str =
                    (rec.mSourceType == CHAT_SOURCE_AGENT) ? "agent" :
                    ((rec.mSourceType == CHAT_SOURCE_OBJECT) ? "object" : "system");
                if (source_filter != "all" && source_filter != src_str)
                {
                    continue;
                }
                LLSD row;
                row["origin"] = "live_session";
                row["timestamp"] = rec.mTimestampUtc;
                row["from_id"] = rec.mFromId;
                row["owner_id"] = rec.mOwnerId;
                row["from_name"] = rec.mFromName;
                row["source"] = src_str;
                row["chat_type"] = rec.mChatType;
                row["text"] = rec.mText;
                combined.push_back(std::move(row));
            }

            if (!search_lower.empty())
            {
                std::vector<LLSD> filtered;
                for (const LLSD& row : combined)
                {
                    const std::string hay = toLowerTrimmed(row["from_name"].asString() + " " + row["text"].asString());
                    if (hay.find(search_lower) != std::string::npos)
                    {
                        filtered.push_back(row);
                    }
                }
                combined.swap(filtered);
            }

            const size_t start_idx = (combined.size() > static_cast<size_t>(limit))
                ? (combined.size() - static_cast<size_t>(limit))
                : 0;
            LLSD arr = LLSD::emptyArray();
            for (size_t i = start_idx; i < combined.size(); ++i)
            {
                arr.append(combined[i]);
            }

            resp["ok"] = true;
            resp["total_matched"] = static_cast<S32>(combined.size());
            resp["count"] = static_cast<S32>(arr.size());
            resp["messages"] = arr;
        }

        void listTranscripts(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const std::string filter = req.has("search") ? toLowerTrimmed(req["search"].asString()) : std::string();
            const S32 limit = llclamp(req.has("limit") ? req["limit"].asInteger() : 100, 1, 1000);

            std::vector<std::string> files;
            LLLogChat::getListOfTranscriptFiles(files);

            LLSD arr = LLSD::emptyArray();
            S32 matched = 0;
            for (const std::string& path : files)
            {
                const std::string base = gDirUtilp ? gDirUtilp->getBaseFileName(path, true) : path;
                if (!filter.empty() && toLowerTrimmed(base).find(filter) == std::string::npos)
                {
                    continue;
                }
                ++matched;
                if (arr.size() < limit)
                {
                    LLSD item;
                    item["transcript_name"] = base;
                    item["path"] = path;
                    arr.append(item);
                }
            }
            resp["ok"] = true;
            resp["total_matched"] = matched;
            resp["count"] = static_cast<S32>(arr.size());
            resp["transcripts"] = arr;
        }
    };

    //=========================================================================
    // 6. PrismSocial LLEventAPI (Friends, Profiles, Lookups, Teleports)
    //=========================================================================
    class AsyncAvatarProfileObserver final : public LLAvatarPropertiesObserver, public LLEventTimer
    {
    public:
        AsyncAvatarProfileObserver(const LLUUID& av_id, const ResolvedAvatarInfo& resolved, const std::string& reply_pump)
            : LLEventTimer(12.0f)
            , mAvatarId(av_id)
            , mResolved(resolved)
            , mReplyPump(reply_pump)
        {
            LLAvatarPropertiesProcessor::instance().addObserver(mAvatarId, this);
            LLAvatarPropertiesProcessor::instance().sendAvatarPropertiesRequest(mAvatarId);
        }

        ~AsyncAvatarProfileObserver() override
        {
            LLAvatarPropertiesProcessor::instance().removeObserver(mAvatarId, this);
        }

        void processProperties(void* data, EAvatarProcessorType type) override
        {
            if (mDone || !data || (type != APT_PROPERTIES && type != APT_PROPERTIES_LEGACY))
            {
                return;
            }
            mDone = true;

            LLAvatarData av_data;
            if (type == APT_PROPERTIES)
            {
                av_data = *static_cast<LLAvatarData*>(data);
            }
            else
            {
                av_data = LLAvatarData(*static_cast<LLAvatarLegacyData*>(data));
            }

            LLSD reply;
            reply["ok"] = true;
            reply["avatar"] = resolvedAvatarToLlsd(mResolved);
            reply["avatar_id"] = av_data.avatar_id;
            reply["about_text"] = av_data.about_text;
            reply["first_life_about_text"] = av_data.fl_about_text;
            reply["born_on"] = av_data.born_on.asString();
            reply["partner_id"] = av_data.partner_id;
            reply["image_id"] = av_data.image_id;
            reply["first_life_image_id"] = av_data.fl_image_id;
            reply["profile_url"] = av_data.profile_url;
            reply["account_type"] = LLAvatarPropertiesProcessor::accountType(&av_data);
            reply["payment_info"] = LLAvatarPropertiesProcessor::paymentInfo(&av_data);
            reply["online_flag"] = (av_data.flags & AVATAR_ONLINE) != 0;
            reply["identified"] = (av_data.flags & AVATAR_IDENTIFIED) != 0;
            reply["transacted"] = (av_data.flags & AVATAR_TRANSACTED) != 0;
            reply["notes"] = av_data.notes;

            LLSD groups = LLSD::emptyArray();
            for (const auto& g : av_data.group_list)
            {
                LLSD gr;
                gr["group_id"] = g.group_id;
                gr["group_name"] = g.group_name;
                gr["group_title"] = g.group_title;
                gr["insignia_id"] = g.group_insignia_id;
                groups.append(gr);
            }
            reply["groups"] = groups;

            LLSD picks = LLSD::emptyArray();
            for (const auto& p : av_data.picks_list)
            {
                LLSD pk;
                pk["pick_id"] = p.first;
                pk["name"] = p.second;
                picks.append(pk);
            }
            reply["picks"] = picks;

            postReplyMap(mReplyPump, reply);
            delete this;
        }

        bool tick() override
        {
            if (!mDone)
            {
                mDone = true;
                postErrorReply(mReplyPump, "Timed out waiting for avatar profile properties for " + mAvatarId.asString());
            }
            return true; // LLEventTimer deletes `this` when tick() returns true
        }

    private:
        LLUUID             mAvatarId;
        ResolvedAvatarInfo mResolved;
        std::string        mReplyPump;
        bool               mDone{ false };
    };

    class PrismSocialListener final : public LLEventAPI
    {
    public:
        PrismSocialListener()
            : LLEventAPI("PrismSocial", "Friends list, Contact Sets, global avatar lookup, profiles beyond 256m, and direct teleport/friendship actions")
        {
            add("resolveAvatar",
                "Resolve a UUID, username, legacy name, display name, or Contact Set alias across friends, active IMs, nearby avatars, and grid search.",
                &PrismSocialListener::resolveAvatar,
                LLSDMap("reply", LLSD()));
            add("listFriends",
                "List all friends with online status, granted/received permissions, and Contact Set tags.",
                &PrismSocialListener::listFriends,
                LLSDMap("reply", LLSD()));
            add("getAvatarProfile",
                "Fetch full avatar profile properties (SL/FL bio, RezDay, partner, groups, picks, notes) anywhere on the grid.",
                &PrismSocialListener::getAvatarProfile,
                LLSDMap("reply", LLSD()));
            add("offerTeleport",
                "Send a direct teleport offer (lure) with custom message to a target avatar without blocking on a viewer UI popup.",
                &PrismSocialListener::offerTeleport,
                LLSDMap("reply", LLSD()));
            add("requestTeleport",
                "Send a direct teleport request with custom message to a target avatar without blocking on a viewer UI popup.",
                &PrismSocialListener::requestTeleport,
                LLSDMap("reply", LLSD()));
            add("requestFriendship",
                "Send a direct friendship offer with custom message to a target avatar.",
                &PrismSocialListener::requestFriendship,
                LLSDMap("reply", LLSD()));
            add("removeFriend",
                "Terminate friendship with a target friend (requires confirm=true).",
                &PrismSocialListener::removeFriend,
                LLSDMap("reply", LLSD()));
            add("setFriendRights",
                "Update granted friend permissions (see_online, see_on_map, modify_objects) for a friend directly.",
                &PrismSocialListener::setFriendRights,
                LLSDMap("reply", LLSD()));
        }

    private:
        void resolveAvatar(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string query = req.has("query") ? req["query"].asString() : req["target"].asString();
            resolveAvatarTargetAsync(query, reply_pump,
                [reply_pump](const ResolvedAvatarInfo& resolved)
                {
                    LLSD reply;
                    reply["ok"] = true;
                    reply["ambiguous"] = false;
                    reply["match"] = resolvedAvatarToLlsd(resolved);
                    postReplyMap(reply_pump, reply);
                },
                true);
        }

        void listFriends(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const bool online_only = req.has("online_only") && req["online_only"].asBoolean();
            const std::string search_low = req.has("search") ? toLowerTrimmed(req["search"].asString()) : std::string();

            LLAvatarTracker::buddy_map_t buddies;
            LLAvatarTracker::instance().copyBuddyList(buddies);

            LLSD arr = LLSD::emptyArray();
            S32 online_total = 0;
            for (const auto& kv : buddies)
            {
                const LLUUID& id = kv.first;
                const LLRelationship* rel = kv.second;
                if (!rel) continue;
                if (rel->isOnline()) ++online_total;
                if (online_only && !rel->isOnline()) continue;

                ResolvedAvatarInfo info;
                populateCachedAvatarInfo(id, "friend", info);
                if (!search_low.empty() && scoreAvatarNameMatch(search_low, normalizeUsernameQuery(search_low), info) == 0)
                {
                    continue;
                }

                LLSD row = resolvedAvatarToLlsd(info);
                row["online"] = rel->isOnline();

                LLSD granted;
                granted["see_online"] = rel->isRightGrantedTo(LLRelationship::GRANT_ONLINE_STATUS);
                granted["see_on_map"] = rel->isRightGrantedTo(LLRelationship::GRANT_MAP_LOCATION);
                granted["modify_objects"] = rel->isRightGrantedTo(LLRelationship::GRANT_MODIFY_OBJECTS);
                row["granted_rights"] = granted;

                LLSD received;
                received["see_online"] = rel->isRightGrantedFrom(LLRelationship::GRANT_ONLINE_STATUS);
                received["see_on_map"] = rel->isRightGrantedFrom(LLRelationship::GRANT_MAP_LOCATION);
                received["modify_objects"] = rel->isRightGrantedFrom(LLRelationship::GRANT_MODIFY_OBJECTS);
                row["received_rights"] = received;

                LLSD sets = LLSD::emptyArray();
                for (const std::string& s : LGGContactSets::instance().getFriendSets(id))
                {
                    if (!LGGContactSets::instance().isInternalSetName(s))
                    {
                        sets.append(s);
                    }
                }
                row["contact_sets"] = sets;
                arr.append(row);
            }

            resp["ok"] = true;
            resp["total_friends"] = static_cast<S32>(buddies.size());
            resp["online_friends"] = online_total;
            resp["count"] = static_cast<S32>(arr.size());
            resp["friends"] = arr;
        }

        void getAvatarProfile(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string target = req["target"].asString();
            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump](const ResolvedAvatarInfo& resolved)
                {
                    PrismMCPBridge::markReplyAsync(reply_pump, 15.0);
                    new AsyncAvatarProfileObserver(resolved.mId, resolved, reply_pump);
                });
        }

        void offerTeleport(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string target = req["target"].asString();
            const std::string custom_msg = req.has("message")
                ? req["message"].asString()
                : std::string("Join me in ") + (gAgent.getRegion() ? gAgent.getRegion()->getName() : std::string("current region"));

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump, custom_msg](const ResolvedAvatarInfo& resolved)
                {
                    if (RlvHandler::isEnabled() &&
                        (gRlvHandler.hasBehaviour(RLV_BHVR_TPLURE) && !gRlvHandler.isException(RLV_BHVR_TPLURE, resolved.mId)))
                    {
                        postErrorReply(reply_pump, "RLVa restriction active (@tplure): cannot offer teleport to target avatar.");
                        return;
                    }

                    LLSLURL slurl;
                    LLAgentUI::buildSLURL(slurl);
                    std::string wire_msg = custom_msg + "\r\n" + slurl.getSLURLString();
                    if (RlvHandler::isEnabled() &&
                        (!RlvActions::canStartIM(resolved.mId) || !RlvActions::canSendIM(resolved.mId)))
                    {
                        wire_msg = RlvStrings::getString(RlvStringKeys::Hidden::Generic);
                    }

                    LLMessageSystem* msg = gMessageSystem;
                    msg->newMessageFast(_PREHASH_StartLure);
                    msg->nextBlockFast(_PREHASH_AgentData);
                    msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
                    msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
                    msg->nextBlockFast(_PREHASH_Info);
                    msg->addU8Fast(_PREHASH_LureType, static_cast<U8>(0));
                    msg->addStringFast(_PREHASH_Message, wire_msg);
                    msg->nextBlockFast(_PREHASH_TargetData);
                    msg->addUUIDFast(_PREHASH_TargetID, resolved.mId);
                    gAgent.sendReliableMessage();

                    LLSD reply;
                    reply["ok"] = true;
                    reply["recipient"] = resolvedAvatarToLlsd(resolved);
                    reply["message"] = custom_msg;
                    reply["slurl"] = slurl.getSLURLString();
                    postReplyMap(reply_pump, reply);
                });
        }

        void requestTeleport(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string target = req["target"].asString();
            const std::string custom_msg = req.has("message")
                ? req["message"].asString()
                : std::string("Can I teleport to your location?");

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump, custom_msg](const ResolvedAvatarInfo& resolved)
                {
                    if (RlvHandler::isEnabled() &&
                        (gRlvHandler.hasBehaviour(RLV_BHVR_TPREQUEST) && !gRlvHandler.isException(RLV_BHVR_TPREQUEST, resolved.mId)))
                    {
                        postErrorReply(reply_pump, "RLVa restriction active (@tprequest): cannot request teleport from target avatar.");
                        return;
                    }
                    std::string wire_msg = custom_msg;
                    if (RlvHandler::isEnabled() &&
                        (!RlvActions::canStartIM(resolved.mId) || !RlvActions::canSendIM(resolved.mId)))
                    {
                        wire_msg = RlvStrings::getString(RlvStringKeys::Hidden::Generic);
                    }
                    std::string full_name;
                    LLAgentUI::buildFullname(full_name);
                    send_improved_im(resolved.mId, full_name, wire_msg, IM_ONLINE, IM_TELEPORT_REQUEST);

                    LLSD reply;
                    reply["ok"] = true;
                    reply["recipient"] = resolvedAvatarToLlsd(resolved);
                    reply["message"] = custom_msg;
                    postReplyMap(reply_pump, reply);
                });
        }

        void requestFriendship(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string target = req["target"].asString();
            const std::string custom_msg = req.has("message") ? req["message"].asString() : std::string("Would you like to be friends?");

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump, custom_msg](const ResolvedAvatarInfo& resolved)
                {
                    if (resolved.mId == gAgent.getID())
                    {
                        postErrorReply(reply_pump, "Cannot send a friendship request to yourself.");
                        return;
                    }
                    if (LLAvatarTracker::instance().isBuddy(resolved.mId))
                    {
                        LLSD reply;
                        reply["ok"] = true;
                        reply["already_friends"] = true;
                        reply["recipient"] = resolvedAvatarToLlsd(resolved);
                        postReplyMap(reply_pump, reply);
                        return;
                    }

                    const LLUUID folder_id = gInventory.findCategoryUUIDForType(LLFolderType::FT_CALLINGCARD);
                    std::string full_name;
                    LLAgentUI::buildFullname(full_name);
                    send_improved_im(resolved.mId, full_name, custom_msg, IM_ONLINE, IM_FRIENDSHIP_OFFERED, folder_id);

                    LLSD reply;
                    reply["ok"] = true;
                    reply["already_friends"] = false;
                    reply["recipient"] = resolvedAvatarToLlsd(resolved);
                    reply["message"] = custom_msg;
                    postReplyMap(reply_pump, reply);
                });
        }

        void removeFriend(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string target = req["target"].asString();
            const bool confirmed = req.has("confirm") && req["confirm"].asBoolean();

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump, confirmed](const ResolvedAvatarInfo& resolved)
                {
                    if (!LLAvatarTracker::instance().isBuddy(resolved.mId))
                    {
                        postErrorReply(reply_pump, "Target avatar is not currently on your friends list.");
                        return;
                    }
                    if (!confirmed)
                    {
                        LLSD warn;
                        warn["ok"] = false;
                        warn["requires_confirm"] = true;
                        warn["target"] = resolvedAvatarToLlsd(resolved);
                        warn["error"] = "Removing a friend requires confirm=true.";
                        postReplyMap(reply_pump, warn);
                        return;
                    }

                    LLAvatarTracker::instance().terminateBuddy(resolved.mId);
                    LLMessageSystem* msg = gMessageSystem;
                    msg->newMessageFast(_PREHASH_TerminateFriendship);
                    msg->nextBlockFast(_PREHASH_AgentData);
                    msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
                    msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
                    msg->nextBlockFast(_PREHASH_ExBlock);
                    msg->addUUIDFast(_PREHASH_OtherID, resolved.mId);
                    gAgent.sendReliableMessage();

                    LLSD reply;
                    reply["ok"] = true;
                    reply["removed"] = resolvedAvatarToLlsd(resolved);
                    postReplyMap(reply_pump, reply);
                });
        }

        void setFriendRights(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string target = req["target"].asString();

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump, req](const ResolvedAvatarInfo& resolved)
                {
                    const LLRelationship* rel = LLAvatarTracker::instance().getBuddyInfo(resolved.mId);
                    if (!rel)
                    {
                        postErrorReply(reply_pump, "Target avatar is not on your friends list.");
                        return;
                    }

                    S32 rights = rel->getRightsGrantedTo();
                    if (req.has("see_online"))
                    {
                        if (req["see_online"].asBoolean()) rights |= LLRelationship::GRANT_ONLINE_STATUS;
                        else rights &= ~LLRelationship::GRANT_ONLINE_STATUS;
                    }
                    if (req.has("see_on_map"))
                    {
                        if (req["see_on_map"].asBoolean()) rights |= LLRelationship::GRANT_MAP_LOCATION;
                        else rights &= ~LLRelationship::GRANT_MAP_LOCATION;
                    }
                    if (req.has("modify_objects"))
                    {
                        if (req["modify_objects"].asBoolean()) rights |= LLRelationship::GRANT_MODIFY_OBJECTS;
                        else rights &= ~LLRelationship::GRANT_MODIFY_OBJECTS;
                    }

                    LLAvatarPropertiesProcessor::instance().sendFriendRights(resolved.mId, rights);

                    LLSD reply;
                    reply["ok"] = true;
                    reply["friend"] = resolvedAvatarToLlsd(resolved);
                    reply["granted_rights"]["see_online"] = (rights & LLRelationship::GRANT_ONLINE_STATUS) != 0;
                    reply["granted_rights"]["see_on_map"] = (rights & LLRelationship::GRANT_MAP_LOCATION) != 0;
                    reply["granted_rights"]["modify_objects"] = (rights & LLRelationship::GRANT_MODIFY_OBJECTS) != 0;
                    postReplyMap(reply_pump, reply);
                });
        }
    };

    //=========================================================================
    // 7. PrismGroups LLEventAPI (Active Tag, Details, Roles, Members, Join/Leave)
    //=========================================================================
    bool resolveAgentOrKnownGroupId(const LLSD& req, LLUUID& out_id, std::string& out_name)
    {
        std::string raw = req.has("group_id") ? req["group_id"].asString() : req["group"].asString();
        LLStringUtil::trim(raw);
        if (raw.empty())
        {
            return false;
        }
        const std::string low = toLowerTrimmed(raw);
        if (low == "none" || low == "null")
        {
            out_id.setNull();
            out_name = "none";
            return true;
        }
        if (LLUUID::validate(raw))
        {
            out_id = LLUUID(raw);
            for (const LLGroupData& g : gAgent.mGroups)
            {
                if (g.mID == out_id)
                {
                    out_name = g.mName;
                    break;
                }
            }
            return true;
        }
        for (const LLGroupData& g : gAgent.mGroups)
        {
            if (toLowerTrimmed(g.mName) == low)
            {
                out_id = g.mID;
                out_name = g.mName;
                return true;
            }
        }
        for (const LLGroupData& g : gAgent.mGroups)
        {
            if (toLowerTrimmed(g.mName).find(low) != std::string::npos)
            {
                out_id = g.mID;
                out_name = g.mName;
                return true;
            }
        }
        return false;
    }

    LLSD formatGroupPropertiesLlsd(LLGroupMgrGroupData* gd)
    {
        LLSD out;
        out["ok"] = true;
        out["group_id"] = gd->getID();
        out["name"] = gd->mName;
        out["charter"] = gd->mCharter;
        out["insignia_id"] = gd->mInsigniaID;
        out["founder_id"] = gd->mFounderID;
        out["owner_role_id"] = gd->mOwnerRole;
        out["open_enrollment"] = gd->mOpenEnrollment;
        out["membership_fee"] = gd->mMembershipFee;
        out["show_in_list"] = gd->mShowInList;
        out["allow_publish"] = gd->mAllowPublish;
        out["mature_publish"] = gd->mMaturePublish;
        out["member_count"] = gd->mMemberCount;
        out["role_count"] = gd->mRoleCount;
        out["is_active_group"] = (gAgent.getGroupID() == gd->getID());
        out["is_member"] = gAgent.isInGroup(gd->getID());

        LLSD titles = LLSD::emptyArray();
        for (const LLGroupTitle& t : gd->mTitles)
        {
            LLSD tr;
            tr["title"] = t.mTitle;
            tr["role_id"] = t.mRoleID;
            tr["selected"] = t.mSelected;
            titles.append(tr);
        }
        out["titles"] = titles;
        return out;
    }

    class AsyncGroupDataObserver final : public LLGroupMgrObserver, public LLEventTimer
    {
    public:
        enum class Mode { Info, Roles, Members };

        AsyncGroupDataObserver(const LLUUID& group_id, Mode mode, S32 limit, S32 offset, const std::string& reply_pump)
            : LLGroupMgrObserver(group_id)
            , LLEventTimer(12.0f)
            , mMode(mode)
            , mLimit(limit)
            , mOffset(offset)
            , mReplyPump(reply_pump)
        {
            LLGroupMgr::instance().addObserver(this);
            if (mMode == Mode::Info)
            {
                LLGroupMgr::instance().sendGroupPropertiesRequest(mID);
                LLGroupMgr::instance().sendGroupTitlesRequest(mID);
            }
            else if (mMode == Mode::Roles)
            {
                LLGroupMgr::instance().sendGroupPropertiesRequest(mID);
                LLGroupMgr::instance().sendGroupRoleDataRequest(mID);
            }
            else
            {
                LLGroupMgr::instance().sendCapGroupMembersRequest(mID);
            }
        }

        ~AsyncGroupDataObserver() override
        {
            LLGroupMgr::instance().removeObserver(this);
        }

        void changed(LLGroupChange) override
        {
            if (mDone) return;
            LLGroupMgrGroupData* gd = LLGroupMgr::instance().getGroupData(mID);
            if (!gd) return;

            if (mMode == Mode::Info && gd->isGroupPropertiesDataComplete())
            {
                mDone = true;
                postReplyMap(mReplyPump, formatGroupPropertiesLlsd(gd));
                delete this;
            }
            else if (mMode == Mode::Roles && gd->isRoleDataComplete())
            {
                mDone = true;
                LLSD reply;
                reply["ok"] = true;
                reply["group_id"] = mID;
                reply["name"] = gd->mName;
                LLSD arr = LLSD::emptyArray();
                for (const auto& kv : gd->mRoles)
                {
                    LLGroupRoleData* rd = kv.second;
                    if (!rd) continue;
                    const LLRoleData d = rd->getRoleData();
                    LLSD row;
                    row["role_id"] = kv.first;
                    row["name"] = d.mRoleName;
                    row["title"] = d.mRoleTitle;
                    row["description"] = d.mRoleDescription;
                    row["powers_hex"] = llformat("0x%llx", static_cast<unsigned long long>(d.mRolePowers));
                    row["member_count"] = rd->getTotalMembersInRole();
                    arr.append(row);
                }
                reply["count"] = static_cast<S32>(arr.size());
                reply["roles"] = arr;
                postReplyMap(mReplyPump, reply);
                delete this;
            }
            else if (mMode == Mode::Members && (gd->isMemberDataComplete() || !gd->mMembers.empty()))
            {
                if (!gd->isMemberDataComplete()) return;
                mDone = true;
                postMembersReply(gd, mID, mLimit, mOffset, mReplyPump);
                delete this;
            }
        }

        static void postMembersReply(LLGroupMgrGroupData* gd, const LLUUID& gid, S32 limit, S32 offset, const std::string& pump)
        {
            LLSD reply;
            reply["ok"] = true;
            reply["group_id"] = gid;
            reply["total_members"] = static_cast<S32>(gd->mMembers.size());
            LLSD arr = LLSD::emptyArray();
            S32 idx = 0;
            for (const auto& kv : gd->mMembers)
            {
                if (idx++ < offset) continue;
                if (arr.size() >= limit) break;
                const LLGroupMemberData* md = kv.second;
                if (!md) continue;
                LLSD row;
                row["agent_id"] = md->getID();
                LLAvatarName av_name;
                if (LLAvatarNameCache::get(md->getID(), &av_name))
                {
                    row["display_name"] = av_name.getDisplayName();
                    row["username"] = av_name.getUserName();
                }
                row["title"] = md->getTitle();
                row["online_status"] = md->getOnlineStatus();
                row["contribution"] = md->getContribution();
                row["is_owner"] = md->isOwner();
                arr.append(row);
            }
            reply["count"] = static_cast<S32>(arr.size());
            reply["members"] = arr;
            postReplyMap(pump, reply);
        }

        bool tick() override
        {
            if (!mDone)
            {
                mDone = true;
                postErrorReply(mReplyPump, "Timed out waiting for group manager data for " + mID.asString());
            }
            return true;
        }

    private:
        Mode        mMode;
        S32         mLimit;
        S32         mOffset;
        std::string mReplyPump;
        bool        mDone{ false };
    };

    class PrismGroupsListener final : public LLEventAPI
    {
    public:
        PrismGroupsListener()
            : LLEventAPI("PrismGroups", "Agent group memberships, active group tag switching, group info, roles, members, and join/leave")
        {
            add("listAgentGroups",
                "List all groups the current agent belongs to, including active group status, insignia, and contribution.",
                &PrismGroupsListener::listAgentGroups,
                LLSDMap("reply", LLSD()));
            add("setActiveGroup",
                "Activate a group tag by group_id UUID or group name (or 'none' to clear the active group tag).",
                &PrismGroupsListener::setActiveGroup,
                LLSDMap("reply", LLSD()));
            add("getGroupInfo",
                "Fetch group charter, founder, membership fee, open enrollment, member/role counts, and available titles.",
                &PrismGroupsListener::getGroupInfo,
                LLSDMap("reply", LLSD()));
            add("listGroupRoles",
                "Fetch all roles, titles, role descriptions, and power bitmasks for a group.",
                &PrismGroupsListener::listGroupRoles,
                LLSDMap("reply", LLSD()));
            add("listGroupMembers",
                "Fetch paginated group member roster with titles, online dates, ownership, and land contribution.",
                &PrismGroupsListener::listGroupMembers,
                LLSDMap("reply", LLSD()));
            add("joinGroup",
                "Join an open-enrollment free group (groups with an L$ enrollment fee are blocked by security policy).",
                &PrismGroupsListener::joinGroup,
                LLSDMap("reply", LLSD()));
            add("leaveGroup",
                "Leave a group the agent belongs to (requires confirm=true).",
                &PrismGroupsListener::leaveGroup,
                LLSDMap("reply", LLSD()));
        }

    private:
        void listAgentGroups(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const LLUUID active_id = gAgent.getGroupID();
            LLSD arr = LLSD::emptyArray();
            for (const LLGroupData& g : gAgent.mGroups)
            {
                LLSD row;
                row["group_id"] = g.mID;
                row["name"] = g.mName;
                row["insignia_id"] = g.mInsigniaID;
                row["contribution"] = g.mContribution;
                row["accept_notices"] = g.mAcceptNotices;
                row["list_in_profile"] = g.mListInProfile;
                row["powers_hex"] = llformat("0x%llx", static_cast<unsigned long long>(g.mPowers));
                row["is_active"] = (g.mID == active_id);
                arr.append(row);
            }
            resp["ok"] = true;
            resp["active_group_id"] = active_id;
            resp["active_group_name"] = gAgent.getGroupName();
            resp["count"] = static_cast<S32>(arr.size());
            resp["groups"] = arr;
        }

        void setActiveGroup(const LLSD& req)
        {
            Response resp(LLSD(), req);
            if (RlvHandler::isEnabled() && !RlvActions::canChangeActiveGroup())
            {
                resp.error("RLVa restriction active (@setgroup): changing active group is blocked.");
                return;
            }

            LLUUID group_id;
            std::string group_name;
            if (!resolveAgentOrKnownGroupId(req, group_id, group_name))
            {
                resp.error("Could not resolve 'group' / 'group_id' among your joined groups (pass UUID, group name, or 'none').");
                return;
            }
            if (group_id.notNull() && !gAgent.isInGroup(group_id))
            {
                resp.error("You are not a member of group " + group_id.asString());
                return;
            }

            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_ActivateGroup);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->addUUIDFast(_PREHASH_GroupID, group_id);
            gAgent.sendReliableMessage();

            resp["ok"] = true;
            resp["group_id"] = group_id;
            resp["group_name"] = group_name;
        }

        void getGroupInfo(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            LLUUID group_id;
            std::string group_name;
            if (!resolveAgentOrKnownGroupId(req, group_id, group_name) || group_id.isNull())
            {
                Response resp(LLSD(), req);
                resp.error("Valid 'group_id' UUID or joined 'group' name is required.");
                return;
            }
            LLGroupMgrGroupData* gd = LLGroupMgr::instance().getGroupData(group_id);
            if (gd && gd->isGroupPropertiesDataComplete())
            {
                Response resp(formatGroupPropertiesLlsd(gd), req);
                return;
            }
            PrismMCPBridge::markReplyAsync(reply_pump, 15.0);
            new AsyncGroupDataObserver(group_id, AsyncGroupDataObserver::Mode::Info, 0, 0, reply_pump);
        }

        void listGroupRoles(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            LLUUID group_id;
            std::string group_name;
            if (!resolveAgentOrKnownGroupId(req, group_id, group_name) || group_id.isNull())
            {
                Response resp(LLSD(), req);
                resp.error("Valid 'group_id' UUID or joined 'group' name is required.");
                return;
            }
            LLGroupMgrGroupData* gd = LLGroupMgr::instance().getGroupData(group_id);
            if (gd && gd->isRoleDataComplete())
            {
                Response resp(LLSD(), req);
                resp["ok"] = true;
                resp["group_id"] = group_id;
                resp["name"] = gd->mName;
                LLSD arr = LLSD::emptyArray();
                for (const auto& kv : gd->mRoles)
                {
                    LLGroupRoleData* rd = kv.second;
                    if (!rd) continue;
                    const LLRoleData d = rd->getRoleData();
                    LLSD row;
                    row["role_id"] = kv.first;
                    row["name"] = d.mRoleName;
                    row["title"] = d.mRoleTitle;
                    row["description"] = d.mRoleDescription;
                    row["powers_hex"] = llformat("0x%llx", static_cast<unsigned long long>(d.mRolePowers));
                    row["member_count"] = rd->getTotalMembersInRole();
                    arr.append(row);
                }
                resp["count"] = static_cast<S32>(arr.size());
                resp["roles"] = arr;
                return;
            }
            PrismMCPBridge::markReplyAsync(reply_pump, 15.0);
            new AsyncGroupDataObserver(group_id, AsyncGroupDataObserver::Mode::Roles, 0, 0, reply_pump);
        }

        void listGroupMembers(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            LLUUID group_id;
            std::string group_name;
            if (!resolveAgentOrKnownGroupId(req, group_id, group_name) || group_id.isNull())
            {
                Response resp(LLSD(), req);
                resp.error("Valid 'group_id' UUID or joined 'group' name is required.");
                return;
            }
            const S32 limit = llclamp(req.has("limit") ? req["limit"].asInteger() : 100, 1, 500);
            const S32 offset = llmax(0, req.has("offset") ? req["offset"].asInteger() : 0);

            LLGroupMgrGroupData* gd = LLGroupMgr::instance().getGroupData(group_id);
            if (gd && gd->isMemberDataComplete())
            {
                LLSD reply;
                AsyncGroupDataObserver::postMembersReply(gd, group_id, limit, offset, reply_pump);
                return;
            }
            PrismMCPBridge::markReplyAsync(reply_pump, 15.0);
            new AsyncGroupDataObserver(group_id, AsyncGroupDataObserver::Mode::Members, limit, offset, reply_pump);
        }

        void joinGroup(const LLSD& req)
        {
            Response resp(LLSD(), req);
            LLUUID group_id;
            std::string group_name;
            if (!resolveAgentOrKnownGroupId(req, group_id, group_name) || group_id.isNull())
            {
                resp.error("Valid 'group_id' UUID is required to join a group.");
                return;
            }
            if (gAgent.isInGroup(group_id))
            {
                resp["ok"] = true;
                resp["already_member"] = true;
                resp["group_id"] = group_id;
                return;
            }
            LLGroupMgrGroupData* gd = LLGroupMgr::instance().getGroupData(group_id);
            if (!gd || !gd->isGroupPropertiesDataComplete())
            {
                LLGroupMgr::instance().sendGroupPropertiesRequest(group_id);
                resp.error("Group properties not yet cached; call PrismGroups_getGroupInfo first to verify free open enrollment.");
                return;
            }
            if (!gd->mOpenEnrollment)
            {
                resp.error("Group '" + gd->mName + "' does not have open enrollment.");
                return;
            }
            if (gd->mMembershipFee > 0)
            {
                resp.error("Security policy: joining groups with an L$ enrollment fee is permanently blocked over MCP.");
                return;
            }
            LLGroupMgr::sendGroupMemberJoin(group_id);
            resp["ok"] = true;
            resp["group_id"] = group_id;
            resp["name"] = gd->mName;
        }

        void leaveGroup(const LLSD& req)
        {
            Response resp(LLSD(), req);
            LLUUID group_id;
            std::string group_name;
            if (!resolveAgentOrKnownGroupId(req, group_id, group_name) || group_id.isNull())
            {
                resp.error("Valid 'group_id' UUID or joined 'group' name is required.");
                return;
            }
            if (!gAgent.isInGroup(group_id))
            {
                resp.error("You are not currently a member of group " + group_id.asString());
                return;
            }
            if (!(req.has("confirm") && req["confirm"].asBoolean()))
            {
                resp["ok"] = false;
                resp["requires_confirm"] = true;
                resp["group_id"] = group_id;
                resp["group_name"] = group_name;
                resp.error("Leaving a group requires confirm=true.");
                return;
            }

            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_LeaveGroupRequest);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->nextBlockFast(_PREHASH_GroupData);
            msg->addUUIDFast(_PREHASH_GroupID, group_id);
            gAgent.sendReliableMessage();

            resp["ok"] = true;
            resp["group_id"] = group_id;
            resp["group_name"] = group_name;
        }
    };

    //=========================================================================
    // 8. PrismWorld LLEventAPI (Procedural Prims, Inventory Rez, Edits, DeRez)
    //=========================================================================
    bool parseQuaternionOrEuler(const LLSD& req, LLQuaternion& out_rot)
    {
        if (req.has("rotation") && req["rotation"].isArray() && req["rotation"].size() >= 4)
        {
            out_rot.setQuat(
                static_cast<F32>(req["rotation"][0].asReal()),
                static_cast<F32>(req["rotation"][1].asReal()),
                static_cast<F32>(req["rotation"][2].asReal()),
                static_cast<F32>(req["rotation"][3].asReal()));
            out_rot.normalize();
            return true;
        }
        if (req.has("rotation_euler_deg"))
        {
            LLVector3 euler_deg;
            if (parseVec3(req["rotation_euler_deg"], euler_deg))
            {
                out_rot.setEulerAngles(
                    euler_deg.mV[VX] * DEG_TO_RAD,
                    euler_deg.mV[VY] * DEG_TO_RAD,
                    euler_deg.mV[VZ] * DEG_TO_RAD);
                out_rot.normalize();
                return true;
            }
        }
        return false;
    }

    void sendDirectDeRezPacket(LLViewerObject* obj, EDeRezDestination dest, const LLUUID& dest_folder_id)
    {
        if (!obj || !obj->getRegion()) return;
        LLMessageSystem* msg = gMessageSystem;
        msg->newMessageFast(_PREHASH_DeRezObject);
        msg->nextBlockFast(_PREHASH_AgentData);
        msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
        msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
        msg->nextBlockFast(_PREHASH_AgentBlock);
        msg->addUUIDFast(_PREHASH_GroupID, gAgent.getGroupID());
        msg->addU8Fast(_PREHASH_Destination, static_cast<U8>(dest));
        msg->addUUIDFast(_PREHASH_DestinationID, dest_folder_id);
        LLUUID tid;
        tid.generate();
        msg->addUUIDFast(_PREHASH_TransactionID, tid);
        msg->addU8Fast(_PREHASH_PacketCount, 1);
        msg->addU8Fast(_PREHASH_PacketNumber, 1);
        msg->nextBlockFast(_PREHASH_ObjectData);
        msg->addU32Fast(_PREHASH_ObjectLocalID, obj->getLocalID());
        msg->sendReliable(obj->getRegion()->getHost());
    }

    void applyObjectPropertiesDirect(LLViewerObject* obj, const LLSD& req)
    {
        if (!obj || !obj->getRegion()) return;
        const LLHost host = obj->getRegion()->getHost();

        if (req.has("name"))
        {
            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_ObjectName);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->nextBlockFast(_PREHASH_ObjectData);
            msg->addU32Fast(_PREHASH_LocalID, obj->getLocalID());
            msg->addStringFast(_PREHASH_Name, req["name"].asString());
            msg->sendReliable(host);
        }
        if (req.has("description"))
        {
            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_ObjectDescription);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->nextBlockFast(_PREHASH_ObjectData);
            msg->addU32Fast(_PREHASH_LocalID, obj->getLocalID());
            msg->addStringFast(_PREHASH_Description, req["description"].asString());
            msg->sendReliable(host);
        }
        if (req.has("physical") || req.has("phantom") || req.has("temporary"))
        {
            LLViewerObject* root_obj = obj->getRootEdit();
            if (req.has("physical")) root_obj->setFlags(FLAGS_USE_PHYSICS, req["physical"].asBoolean());
            if (req.has("phantom")) root_obj->setFlags(FLAGS_PHANTOM, req["phantom"].asBoolean());
            if (req.has("temporary")) root_obj->setFlags(FLAGS_TEMPORARY_ON_REZ, req["temporary"].asBoolean());
        }
        if (req.has("click_action"))
        {
            const U8 action = static_cast<U8>(llclamp(req["click_action"].asInteger(), 0, 10));
            obj->setClickAction(action);
            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_ObjectClickAction);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->nextBlockFast(_PREHASH_ObjectData);
            msg->addU32Fast(_PREHASH_ObjectLocalID, obj->getLocalID());
            msg->addU8Fast(_PREHASH_ClickAction, action);
            msg->sendReliable(host);
        }
    }

    bool applyObjectFaceMaterialDirect(LLViewerObject* obj, const LLSD& req, std::string& err_out)
    {
        if (!obj || obj->getNumTEs() == 0)
        {
            err_out = "Object has no editable texture faces.";
            return false;
        }
        const S32 num_tes = static_cast<S32>(obj->getNumTEs());
        const S32 req_face = req.has("face") ? req["face"].asInteger() : -1;
        if (req_face >= num_tes || req_face < -1)
        {
            err_out = "Face index out of range (object has " + std::to_string(num_tes) + " faces; pass -1 for all).";
            return false;
        }
        const S32 first_te = (req_face == -1) ? 0 : req_face;
        const S32 last_te = (req_face == -1) ? (num_tes - 1) : req_face;

        LLColor4 rgb_in;
        bool has_rgb = false;
        if (req.has("color"))
        {
            LLVector3 c;
            if (parseVec3(req["color"], c))
            {
                rgb_in.set(llclamp(c.mV[0], 0.f, 1.f), llclamp(c.mV[1], 0.f, 1.f), llclamp(c.mV[2], 0.f, 1.f), 1.f);
                has_rgb = true;
            }
        }

        U8 shiny_val = 0;
        bool has_shiny = false;
        if (req.has("shiny"))
        {
            has_shiny = true;
            const std::string sh = toLowerTrimmed(req["shiny"].asString());
            if (sh == "low" || sh == "1") shiny_val = 1;
            else if (sh == "medium" || sh == "2") shiny_val = 2;
            else if (sh == "high" || sh == "3") shiny_val = 3;
            else shiny_val = 0;
        }

        for (S32 te_i = first_te; te_i <= last_te; ++te_i)
        {
            const U8 te = static_cast<U8>(te_i);
            const LLTextureEntry* cur = obj->getTE(te);
            if (!cur) continue;

            if (has_rgb || req.has("alpha"))
            {
                LLColor4 col = cur->getColor();
                if (has_rgb)
                {
                    col.mV[0] = rgb_in.mV[0];
                    col.mV[1] = rgb_in.mV[1];
                    col.mV[2] = rgb_in.mV[2];
                }
                if (req.has("alpha"))
                {
                    col.mV[3] = llclamp(static_cast<F32>(req["alpha"].asReal()), 0.f, 1.f);
                }
                obj->setTEColor(te, col);
            }
            if (req.has("texture_id") && req["texture_id"].asUUID().notNull())
            {
                obj->setTETexture(te, req["texture_id"].asUUID());
            }
            if (req.has("fullbright"))
            {
                obj->setTEFullbright(te, req["fullbright"].asBoolean() ? 1 : 0);
            }
            if (req.has("glow"))
            {
                obj->setTEGlow(te, llclamp(static_cast<F32>(req["glow"].asReal()), 0.f, 1.f));
            }
            if (has_shiny)
            {
                obj->setTEShiny(te, shiny_val);
            }
            if (req.has("repeats") && req["repeats"].isArray() && req["repeats"].size() >= 2)
            {
                obj->setTEScale(
                    te,
                    static_cast<F32>(req["repeats"][0].asReal()),
                    static_cast<F32>(req["repeats"][1].asReal()));
            }
            if (req.has("offset") && req["offset"].isArray() && req["offset"].size() >= 2)
            {
                obj->setTEOffset(
                    te,
                    static_cast<F32>(req["offset"][0].asReal()),
                    static_cast<F32>(req["offset"][1].asReal()));
            }
            if (req.has("rotation_deg"))
            {
                obj->setTERotation(te, static_cast<F32>(req["rotation_deg"].asReal()) * DEG_TO_RAD);
            }
        }

        obj->sendTEUpdate();
        return true;
    }

    class NewlyRezzedPrimWatcher final : public LLEventTimer
    {
    public:
        NewlyRezzedPrimWatcher(
            const LLVector3& target_pos,
            std::set<LLUUID> existing_ids,
            const LLSD& post_props,
            const std::string& reply_pump)
            : LLEventTimer(0.15f)
            , mTargetPos(target_pos)
            , mExistingIds(std::move(existing_ids))
            , mPostProps(post_props)
            , mReplyPump(reply_pump)
        {
            mTimer.start();
        }

        bool tick() override
        {
            const S32 num_objs = gObjectList.getNumObjects();
            LLViewerObject* best = nullptr;
            F32 best_dist_sq = 16.0f;
            for (S32 i = 0; i < num_objs; ++i)
            {
                LLViewerObject* obj = gObjectList.getObject(i);
                if (!obj || obj->isDead() || obj->isAvatar() || obj->isAttachment() || !obj->isRootEdit())
                {
                    continue;
                }
                if (obj->getPCode() != LL_PCODE_VOLUME || !obj->permYouOwner())
                {
                    continue;
                }
                if (mExistingIds.find(obj->getID()) != mExistingIds.end())
                {
                    continue;
                }
                const F32 d2 = (obj->getPositionRegion() - mTargetPos).magVecSquared();
                if (d2 < best_dist_sq)
                {
                    best_dist_sq = d2;
                    best = obj;
                }
            }

            if (best)
            {
                applyObjectPropertiesDirect(best, mPostProps);
                if (mPostProps.has("color") || mPostProps.has("alpha") || mPostProps.has("texture_id") ||
                    mPostProps.has("fullbright") || mPostProps.has("glow") || mPostProps.has("shiny"))
                {
                    std::string unused_err;
                    applyObjectFaceMaterialDirect(best, mPostProps, unused_err);
                }

                LLSD reply;
                reply["ok"] = true;
                reply["object_id"] = best->getID();
                reply["local_id"] = static_cast<S32>(best->getLocalID());
                reply["position_region"] = vec3ToLlsd(best->getPositionRegion());
                reply["scale"] = vec3ToLlsd(best->getScale());
                reply["rotation"] = quatToLlsd(best->getRotation());
                postReplyMap(mReplyPump, reply);
                return true;
            }

            if (mTimer.getElapsedTimeF32() >= 6.0f)
            {
                LLSD reply;
                reply["ok"] = true;
                reply["dispatched"] = true;
                reply["position_region"] = vec3ToLlsd(mTargetPos);
                reply["note"] = "Rez packet sent, but new object UUID did not arrive within 6s (parcel may disallow build/object entry).";
                postReplyMap(mReplyPump, reply);
                return true;
            }
            return false;
        }

    private:
        LLVector3        mTargetPos;
        std::set<LLUUID> mExistingIds;
        LLSD             mPostProps;
        std::string      mReplyPump;
        LLTimer          mTimer;
    };

    class PrismWorldListener final : public LLEventAPI
    {
    public:
        PrismWorldListener()
            : LLEventAPI("PrismWorld", "Procedural prim creation, inventory rez, transforms, face materials, linking, contents transfer, and safe derez")
        {
            add("createPrim",
                "Create a new procedural prim (box, cylinder, prism, sphere, torus, tube, ring) with optional transform, name/description, flags, and face material.",
                &PrismWorldListener::createPrim,
                LLSDMap("reply", LLSD()));
            add("rezFromInventory",
                "Rez an object from agent inventory into the current region at position [x, y, z].",
                &PrismWorldListener::rezFromInventory,
                LLSDMap("reply", LLSD()));
            add("setObjectTransform",
                "Move, rotate, and/or scale an in-world root or child prim by object_id.",
                &PrismWorldListener::setObjectTransform,
                LLSDMap("reply", LLSD()));
            add("setObjectProperties",
                "Update name, description, physics, phantom, temporary, or click_action on an in-world prim, and return its floating hovertext.",
                &PrismWorldListener::setObjectProperties,
                LLSDMap("reply", LLSD()));
            add("setObjectFaceMaterial",
                "Set color, alpha, texture_id, fullbright, glow, shiny, repeats, offset, or rotation_deg on one or all faces of a prim.",
                &PrismWorldListener::setObjectFaceMaterial,
                LLSDMap("reply", LLSD()));
            add("linkObjects",
                "Link an array of modifiable object_ids into a single linkset (first UUID becomes the root prim).",
                &PrismWorldListener::linkObjects,
                LLSDMap("reply", LLSD()));
            add("unlinkObjects",
                "Unlink one or more linksets or child prims specified by object_ids.",
                &PrismWorldListener::unlinkObjects,
                LLSDMap("reply", LLSD()));
            add("giveInventoryToObject",
                "Drop an agent inventory item (script, notecard, texture, object, sound, animation) into an in-world prim's contents.",
                &PrismWorldListener::giveInventoryToObject,
                LLSDMap("reply", LLSD()));
            add("takeObject",
                "Take an in-world object (or copy=true for Take Copy) into agent inventory.",
                &PrismWorldListener::takeObject,
                LLSDMap("reply", LLSD()));
            add("returnObject",
                "Return an in-world object to its owner (requires confirm=true).",
                &PrismWorldListener::returnObject,
                LLSDMap("reply", LLSD()));
            add("deleteObject",
                "Move an in-world object safely into the agent's Trash folder (requires confirm=true; permanent purge is never used).",
                &PrismWorldListener::deleteObject,
                LLSDMap("reply", LLSD()));
        }

    private:
        static std::set<LLUUID> snapshotOwnedVolumeIds()
        {
            std::set<LLUUID> ids;
            const S32 n = gObjectList.getNumObjects();
            for (S32 i = 0; i < n; ++i)
            {
                LLViewerObject* obj = gObjectList.getObject(i);
                if (obj && !obj->isDead() && obj->getPCode() == LL_PCODE_VOLUME && obj->permYouOwner())
                {
                    ids.insert(obj->getID());
                }
            }
            return ids;
        }

        void createPrim(const LLSD& req)
        {
            if (!gAgent.getRegion())
            {
                Response resp(LLSD(), req);
                resp.error("No active simulator region.");
                return;
            }

            LLVector3 pos = gAgent.getPositionAgent() + gAgent.getFrameAgent().getAtAxis() * 2.0f;
            if (req.has("position") && !parseVec3(req["position"], pos))
            {
                Response resp(LLSD(), req);
                resp.error("'position' must be [x, y, z] or {x, y, z}.");
                return;
            }

            LLVector3 scale(0.5f, 0.5f, 0.5f);
            if (req.has("scale"))
            {
                parseVec3(req["scale"], scale);
            }
            const F32 min_s = LLWorld::instance().getRegionMinPrimScale();
            const F32 max_s = LLWorld::instance().getRegionMaxPrimScale();
            scale.mV[0] = llclamp(scale.mV[0], min_s, max_s);
            scale.mV[1] = llclamp(scale.mV[1], min_s, max_s);
            scale.mV[2] = llclamp(scale.mV[2], min_s, max_s);

            LLQuaternion rot;
            parseQuaternionOrEuler(req, rot);

            const std::string shape = req.has("shape") ? toLowerTrimmed(req["shape"].asString()) : std::string("box");
            U8 profile = LL_PCODE_PROFILE_SQUARE;
            U8 path = LL_PCODE_PATH_LINE;
            F32 ratio_x = 1.f, ratio_y = 1.f;
            if (shape == "cylinder")
            {
                profile = LL_PCODE_PROFILE_CIRCLE;
                path = LL_PCODE_PATH_LINE;
            }
            else if (shape == "prism")
            {
                profile = LL_PCODE_PROFILE_EQUALTRI;
                path = LL_PCODE_PATH_LINE;
                ratio_x = 0.f;
                ratio_y = 0.f;
            }
            else if (shape == "sphere")
            {
                profile = LL_PCODE_PROFILE_CIRCLE_HALF;
                path = LL_PCODE_PATH_CIRCLE;
            }
            else if (shape == "torus")
            {
                profile = LL_PCODE_PROFILE_CIRCLE;
                path = LL_PCODE_PATH_CIRCLE;
                ratio_y = 0.25f;
            }
            else if (shape == "tube")
            {
                profile = LL_PCODE_PROFILE_SQUARE;
                path = LL_PCODE_PATH_CIRCLE;
                ratio_y = 0.25f;
            }
            else if (shape == "ring")
            {
                profile = LL_PCODE_PROFILE_EQUALTRI;
                path = LL_PCODE_PATH_CIRCLE;
                ratio_y = 0.25f;
            }

            U8 mat_code = LL_MCODE_WOOD;
            if (req.has("material"))
            {
                const std::string m = toLowerTrimmed(req["material"].asString());
                if (m == "stone") mat_code = LL_MCODE_STONE;
                else if (m == "metal") mat_code = LL_MCODE_METAL;
                else if (m == "glass") mat_code = LL_MCODE_GLASS;
                else if (m == "flesh") mat_code = LL_MCODE_FLESH;
                else if (m == "plastic") mat_code = LL_MCODE_PLASTIC;
                else if (m == "rubber") mat_code = LL_MCODE_RUBBER;
            }

            LLVolumeParams vp;
            vp.setType(profile, path);
            vp.setBeginAndEndS(0.f, 1.f);
            vp.setBeginAndEndT(0.f, 1.f);
            vp.setRatio(ratio_x, ratio_y);
            vp.setShear(0.f, 0.f);
            if (req.has("hollow"))
            {
                vp.setHollow(llclamp(static_cast<F32>(req["hollow"].asReal()), 0.f, 0.95f));
            }

            std::set<LLUUID> existing = snapshotOwnedVolumeIds();

            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_ObjectAdd);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->addUUIDFast(_PREHASH_GroupID, FSCommon::getGroupForRezzing());
            msg->nextBlockFast(_PREHASH_ObjectData);
            msg->addU8Fast(_PREHASH_PCode, LL_PCODE_VOLUME);
            msg->addU8Fast(_PREHASH_Material, mat_code);
            msg->addU32Fast(_PREHASH_AddFlags, 0);
            LLVolumeMessage::packVolumeParams(&vp, msg);
            msg->addVector3Fast(_PREHASH_Scale, scale);
            msg->addQuatFast(_PREHASH_Rotation, rot);
            msg->addVector3Fast(_PREHASH_RayStart, pos);
            msg->addVector3Fast(_PREHASH_RayEnd, pos);
            msg->addU8Fast(_PREHASH_BypassRaycast, 1);
            msg->addU8Fast(_PREHASH_RayEndIsIntersection, 0);
            msg->addU8Fast(_PREHASH_State, 0);
            msg->addUUIDFast(_PREHASH_RayTargetID, LLUUID::null);
            msg->sendReliable(gAgent.getRegionHost());

            const std::string reply_pump = req["reply"].asString();
            PrismMCPBridge::markReplyAsync(reply_pump, 10.0);
            new NewlyRezzedPrimWatcher(pos, std::move(existing), req, reply_pump);
        }

        void rezFromInventory(const LLSD& req)
        {
            if (!gAgent.getRegion())
            {
                Response resp(LLSD(), req);
                resp.error("No active simulator region.");
                return;
            }
            const LLUUID item_id = req["item_id"].asUUID();
            LLViewerInventoryItem* item = gInventory.getItem(item_id);
            if (!item)
            {
                Response resp(LLSD(), req);
                resp.error("Inventory item " + item_id.asString() + " not found.");
                return;
            }
            if (item->getType() != LLAssetType::AT_OBJECT)
            {
                Response resp(LLSD(), req);
                resp.error("Inventory item '" + item->getName() + "' is not a rezzable object.");
                return;
            }

            const bool is_copyable = gAgent.allowOperation(PERM_COPY, item->getPermissions(), GP_OBJECT_MANIPULATE);
            if (!is_copyable && !(req.has("confirm") && req["confirm"].asBoolean()))
            {
                Response resp(LLSD(), req);
                resp["ok"] = false;
                resp["requires_confirm"] = true;
                resp["item_id"] = item_id;
                resp["name"] = item->getName();
                resp.error("Rezzing a no-copy object removes it from inventory; pass confirm=true to proceed.");
                return;
            }

            LLVector3 pos = gAgent.getPositionAgent() + gAgent.getFrameAgent().getAtAxis() * 2.0f;
            if (req.has("position") && !parseVec3(req["position"], pos))
            {
                Response resp(LLSD(), req);
                resp.error("'position' must be [x, y, z] or {x, y, z}.");
                return;
            }

            std::set<LLUUID> existing = snapshotOwnedVolumeIds();

            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_RezObject);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->addUUIDFast(_PREHASH_GroupID, FSCommon::getGroupForRezzing());
            msg->nextBlock("RezData");
            msg->addUUIDFast(_PREHASH_FromTaskID, LLUUID::null);
            msg->addU8Fast(_PREHASH_BypassRaycast, 1);
            msg->addVector3Fast(_PREHASH_RayStart, pos);
            msg->addVector3Fast(_PREHASH_RayEnd, pos);
            msg->addUUIDFast(_PREHASH_RayTargetID, LLUUID::null);
            msg->addBOOLFast(_PREHASH_RayEndIsIntersection, false);
            msg->addBOOLFast(_PREHASH_RezSelected, false);
            msg->addBOOLFast(_PREHASH_RemoveItem, !is_copyable);
            msg->addU32Fast(_PREHASH_ItemFlags, item->getFlags());
            msg->addU32Fast(_PREHASH_GroupMask, item->getPermissions().getMaskGroup());
            msg->addU32Fast(_PREHASH_EveryoneMask, item->getPermissions().getMaskEveryone());
            msg->addU32Fast(_PREHASH_NextOwnerMask, item->getPermissions().getMaskNextOwner());
            msg->nextBlockFast(_PREHASH_InventoryData);
            item->packMessage(msg);
            msg->sendReliable(gAgent.getRegionHost());

            if (!is_copyable)
            {
                gInventory.deleteObject(item->getUUID());
                gInventory.notifyObservers();
            }

            const std::string reply_pump = req["reply"].asString();
            PrismMCPBridge::markReplyAsync(reply_pump, 10.0);
            new NewlyRezzedPrimWatcher(pos, std::move(existing), LLSD(), reply_pump);
        }

        void setObjectTransform(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const LLUUID object_id = req["object_id"].asUUID();
            LLViewerObject* obj = gObjectList.findObject(object_id);
            if (!obj || obj->isDead() || !obj->getRegion())
            {
                resp.error("In-world object " + object_id.asString() + " not found.");
                return;
            }
            if (obj->isAvatar())
            {
                resp.error("Cannot apply prim transform to an avatar.");
                return;
            }

            U32 update_flags = 0;
            std::string packed_bytes;

            LLVector3 target_pos = obj->isRootEdit() ? obj->getPositionRegion() : obj->getPosition();
            if (req.has("position"))
            {
                if (!obj->permMove())
                {
                    resp.error("Insufficient permissions to move object.");
                    return;
                }
                if (!parseVec3(req["position"], target_pos))
                {
                    resp.error("'position' must be [x, y, z] or {x, y, z}.");
                    return;
                }
                obj->setPosition(target_pos);
                update_flags |= UPD_POSITION;
                packed_bytes.append(reinterpret_cast<const char*>(target_pos.mV), 12);
            }

            LLQuaternion target_rot = obj->getRotation();
            if (parseQuaternionOrEuler(req, target_rot))
            {
                if (!obj->permMove() && !obj->permModify())
                {
                    resp.error("Insufficient permissions to rotate object.");
                    return;
                }
                obj->setRotation(target_rot);
                LLVector3 packed_q = target_rot.packToVector3();
                update_flags |= UPD_ROTATION;
                packed_bytes.append(reinterpret_cast<const char*>(packed_q.mV), 12);
            }

            LLVector3 target_scale = obj->getScale();
            if (req.has("scale"))
            {
                if (!obj->permModify())
                {
                    resp.error("Insufficient permissions to scale object.");
                    return;
                }
                if (!parseVec3(req["scale"], target_scale))
                {
                    resp.error("'scale' must be [sx, sy, sz] or {x, y, z}.");
                    return;
                }
                const F32 min_s = LLWorld::instance().getRegionMinPrimScale();
                const F32 max_s = LLWorld::instance().getRegionMaxPrimScale();
                target_scale.mV[0] = llclamp(target_scale.mV[0], min_s, max_s);
                target_scale.mV[1] = llclamp(target_scale.mV[1], min_s, max_s);
                target_scale.mV[2] = llclamp(target_scale.mV[2], min_s, max_s);
                obj->setScale(target_scale);
                update_flags |= UPD_SCALE;
                packed_bytes.append(reinterpret_cast<const char*>(target_scale.mV), 12);
            }

            if (update_flags == 0)
            {
                resp.error("Specify at least one of 'position', 'rotation', 'rotation_euler_deg', or 'scale'.");
                return;
            }
            if (!obj->isRootEdit())
            {
                update_flags |= UPD_LINKED_SETS;
            }

            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_MultipleObjectUpdate);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->nextBlockFast(_PREHASH_ObjectData);
            msg->addU32Fast(_PREHASH_ObjectLocalID, obj->getLocalID());
            msg->addU8Fast(_PREHASH_Type, static_cast<U8>(update_flags));
            msg->addBinaryDataFast(_PREHASH_Data, packed_bytes.data(), static_cast<S32>(packed_bytes.size()));
            msg->sendReliable(obj->getRegion()->getHost());

            resp["ok"] = true;
            resp["object_id"] = object_id;
            resp["position"] = vec3ToLlsd(target_pos);
            resp["rotation"] = quatToLlsd(target_rot);
            resp["scale"] = vec3ToLlsd(target_scale);
        }

        void setObjectProperties(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const LLUUID object_id = req["object_id"].asUUID();
            LLViewerObject* obj = gObjectList.findObject(object_id);
            if (!obj || obj->isDead() || !obj->getRegion())
            {
                resp.error("In-world object " + object_id.asString() + " not found.");
                return;
            }
            const bool mutating = req.has("name") || req.has("description") ||
                req.has("physical") || req.has("phantom") || req.has("temporary") || req.has("click_action");
            if (mutating && !obj->permModify())
            {
                resp.error("Insufficient permissions to modify object properties.");
                return;
            }
            if (mutating)
            {
                applyObjectPropertiesDirect(obj, req);
            }

            std::string hover_text;
            if (obj->mText.notNull())
            {
                hover_text = obj->mText->getObjectText();
            }

            resp["ok"] = true;
            resp["object_id"] = object_id;
            resp["hover_text"] = hover_text;
            resp["physical"] = obj->flagUsePhysics();
            resp["phantom"] = obj->flagPhantom();
            resp["temporary"] = obj->flagTemporaryOnRez();
            resp["click_action"] = static_cast<S32>(obj->getClickAction());
        }

        void setObjectFaceMaterial(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const LLUUID object_id = req["object_id"].asUUID();
            LLViewerObject* obj = gObjectList.findObject(object_id);
            if (!obj || obj->isDead() || !obj->getRegion())
            {
                resp.error("In-world object " + object_id.asString() + " not found.");
                return;
            }
            if (!obj->permModify())
            {
                resp.error("Insufficient permissions to modify object face materials.");
                return;
            }

            std::string err;
            if (!applyObjectFaceMaterialDirect(obj, req, err))
            {
                resp.error(err);
                return;
            }

            resp["ok"] = true;
            resp["object_id"] = object_id;
            resp["num_faces"] = static_cast<S32>(obj->getNumTEs());
        }

        void linkObjects(const LLSD& req)
        {
            Response resp(LLSD(), req);
            if (!req.has("object_ids") || !req["object_ids"].isArray() || req["object_ids"].size() < 2)
            {
                resp.error("linkObjects requires an 'object_ids' array with at least 2 prim UUIDs (first UUID = root).");
                return;
            }

            std::vector<LLViewerObject*> objs;
            LLViewerRegion* region = nullptr;
            for (const auto& el : llsd::inArray(req["object_ids"]))
            {
                LLViewerObject* o = gObjectList.findObject(el.asUUID());
                if (!o || o->isDead() || !o->getRegion())
                {
                    resp.error("Object " + el.asString() + " not found.");
                    return;
                }
                if (!o->permModify() || !o->permYouOwner())
                {
                    resp.error("Object " + el.asString() + " is not owned and modifiable by you.");
                    return;
                }
                if (!region) region = o->getRegion();
                else if (o->getRegion() != region)
                {
                    resp.error("All objects to link must reside in the same region.");
                    return;
                }
                objs.push_back(o);
            }

            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_ObjectLink);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            for (LLViewerObject* o : objs)
            {
                msg->nextBlockFast(_PREHASH_ObjectData);
                msg->addU32Fast(_PREHASH_ObjectLocalID, o->getLocalID());
            }
            msg->sendReliable(region->getHost());

            resp["ok"] = true;
            resp["root_object_id"] = objs.front()->getID();
            resp["linked_count"] = static_cast<S32>(objs.size());
        }

        void unlinkObjects(const LLSD& req)
        {
            Response resp(LLSD(), req);
            std::vector<LLViewerObject*> objs;
            LLViewerRegion* region = nullptr;

            auto add_obj = [&](const LLUUID& id) -> bool
            {
                LLViewerObject* o = gObjectList.findObject(id);
                if (!o || o->isDead() || !o->getRegion() || !o->permModify())
                {
                    return false;
                }
                if (!region) region = o->getRegion();
                objs.push_back(o);
                return true;
            };

            if (req.has("object_ids") && req["object_ids"].isArray())
            {
                for (const auto& el : llsd::inArray(req["object_ids"]))
                {
                    if (!add_obj(el.asUUID()))
                    {
                        resp.error("Object " + el.asString() + " not found or not modifiable.");
                        return;
                    }
                }
            }
            else if (req.has("object_id"))
            {
                LLViewerObject* root = gObjectList.findObject(req["object_id"].asUUID());
                if (!root || root->isDead() || !root->getRegion() || !root->permModify())
                {
                    resp.error("Object not found or not modifiable.");
                    return;
                }
                region = root->getRegion();
                objs.push_back(root);
                if (root->isRootEdit())
                {
                    for (const auto& ch : root->getChildren())
                    {
                        if (ch.notNull() && !ch->isAvatar())
                        {
                            objs.push_back(ch.get());
                        }
                    }
                }
            }

            if (objs.empty() || !region)
            {
                resp.error("Provide 'object_id' (linkset root) or 'object_ids' array.");
                return;
            }

            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_ObjectDelink);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            for (LLViewerObject* o : objs)
            {
                msg->nextBlockFast(_PREHASH_ObjectData);
                msg->addU32Fast(_PREHASH_ObjectLocalID, o->getLocalID());
            }
            msg->sendReliable(region->getHost());

            resp["ok"] = true;
            resp["unlinked_count"] = static_cast<S32>(objs.size());
        }

        void giveInventoryToObject(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const LLUUID object_id = req["object_id"].asUUID();
            const LLUUID item_id = req["item_id"].asUUID();
            LLViewerObject* obj = gObjectList.findObject(object_id);
            if (!obj || obj->isDead() || !obj->getRegion())
            {
                resp.error("Target in-world object " + object_id.asString() + " not found.");
                return;
            }
            if (!obj->permModify())
            {
                resp.error("Insufficient permissions to drop inventory into target object.");
                return;
            }
            LLViewerInventoryItem* item = gInventory.getItem(item_id);
            if (!item)
            {
                resp.error("Inventory item " + item_id.asString() + " not found.");
                return;
            }
            const bool is_copyable = gAgent.allowOperation(PERM_COPY, item->getPermissions(), GP_OBJECT_MANIPULATE);
            if (!is_copyable && !(req.has("confirm") && req["confirm"].asBoolean()))
            {
                resp["ok"] = false;
                resp["requires_confirm"] = true;
                resp["item_id"] = item_id;
                resp["name"] = item->getName();
                resp.error("Dropping a no-copy item into an object transfers it out of your inventory; pass confirm=true.");
                return;
            }

            obj->updateInventory(item, TASK_INVENTORY_ITEM_KEY, false);
            if (!is_copyable)
            {
                gInventory.deleteObject(item_id);
                gInventory.notifyObservers();
            }

            resp["ok"] = true;
            resp["object_id"] = object_id;
            resp["item_id"] = item_id;
            resp["item_name"] = item->getName();
            resp["was_copyable"] = is_copyable;
        }

        void takeObject(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const LLUUID object_id = req["object_id"].asUUID();
            const bool take_copy = req.has("copy") && req["copy"].asBoolean();
            LLViewerObject* obj = gObjectList.findObject(object_id);
            if (!obj || obj->isDead() || !obj->getRegion())
            {
                resp.error("In-world object " + object_id.asString() + " not found.");
                return;
            }
            obj = obj->getRootEdit();
            if (!take_copy && !obj->permYouOwner())
            {
                resp.error("Only objects you own can be taken directly (pass copy=true if the object permits copying).");
                return;
            }
            if (take_copy && !obj->permCopy())
            {
                resp.error("Object does not allow Take Copy.");
                return;
            }

            const LLUUID dest_folder = req.has("folder_id") && req["folder_id"].asUUID().notNull()
                ? req["folder_id"].asUUID()
                : gInventory.findCategoryUUIDForType(LLFolderType::FT_OBJECT);
            sendDirectDeRezPacket(
                obj,
                take_copy ? DRD_ACQUIRE_TO_AGENT_INVENTORY : DRD_TAKE_INTO_AGENT_INVENTORY,
                dest_folder);

            resp["ok"] = true;
            resp["object_id"] = obj->getID();
            resp["copy"] = take_copy;
            resp["destination_folder_id"] = dest_folder;
        }

        void returnObject(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const LLUUID object_id = req["object_id"].asUUID();
            LLViewerObject* obj = gObjectList.findObject(object_id);
            if (!obj || obj->isDead() || !obj->getRegion())
            {
                resp.error("In-world object " + object_id.asString() + " not found.");
                return;
            }
            obj = obj->getRootEdit();
            if (!(req.has("confirm") && req["confirm"].asBoolean()))
            {
                resp["ok"] = false;
                resp["requires_confirm"] = true;
                resp["object_id"] = obj->getID();
                resp.error("Returning an in-world object requires confirm=true.");
                return;
            }

            sendDirectDeRezPacket(obj, DRD_RETURN_TO_OWNER, LLUUID::null);
            resp["ok"] = true;
            resp["object_id"] = obj->getID();
            resp["action"] = "returned_to_owner";
        }

        void deleteObject(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const LLUUID object_id = req["object_id"].asUUID();
            LLViewerObject* obj = gObjectList.findObject(object_id);
            if (!obj || obj->isDead() || !obj->getRegion())
            {
                resp.error("In-world object " + object_id.asString() + " not found.");
                return;
            }
            obj = obj->getRootEdit();
            if (!(req.has("confirm") && req["confirm"].asBoolean()))
            {
                resp["ok"] = false;
                resp["requires_confirm"] = true;
                resp["object_id"] = obj->getID();
                resp.error("Deleting an in-world object to Trash requires confirm=true.");
                return;
            }

            const LLUUID trash_id = gInventory.findCategoryUUIDForType(LLFolderType::FT_TRASH);
            sendDirectDeRezPacket(obj, DRD_TRASH, trash_id);

            resp["ok"] = true;
            resp["object_id"] = obj->getID();
            resp["trash_folder_id"] = trash_id;
            resp["action"] = "moved_to_trash";
        }
    };

    //=========================================================================
    // 9. PrismNav LLEventAPI (walkTo, flyTo, faceAvatar, Map Track, RLVa Info)
    //=========================================================================
    class AutoPilotArrivalWatcher final : public LLEventTimer
    {
    public:
        AutoPilotArrivalWatcher(
            const LLVector3d& target_global,
            F32 stop_dist,
            F32 timeout_sec,
            const std::string& reply_pump)
            : LLEventTimer(0.15f)
            , mTargetGlobal(target_global)
            , mStopDist(stop_dist)
            , mTimeoutSec(timeout_sec)
            , mReplyPump(reply_pump)
        {
            mTimer.start();
        }

        bool tick() override
        {
            const LLVector3d cur_global = gAgent.getPositionGlobal();
            const F64 dist = (cur_global - mTargetGlobal).magVec();
            const bool arrived = (dist <= static_cast<F64>(mStopDist) + 0.35);
            const bool autopilot_stopped = !gAgent.getAutoPilot();
            const bool timed_out = mTimer.getElapsedTimeF32() >= mTimeoutSec;

            if (arrived || (autopilot_stopped && mTimer.getElapsedTimeF32() > 0.45f) || timed_out)
            {
                if (gAgent.getAutoPilot())
                {
                    gAgent.stopAutoPilot(true);
                }
                LLSD reply;
                reply["ok"] = true;
                reply["arrived"] = arrived || (dist <= static_cast<F64>(mStopDist) + 1.0);
                reply["timed_out"] = timed_out && !arrived;
                reply["position_agent"] = vec3ToLlsd(gAgent.getPositionAgent());
                reply["position_global"] = vec3dToLlsd(cur_global);
                reply["distance_remaining"] = dist;
                reply["elapsed_sec"] = static_cast<F64>(mTimer.getElapsedTimeF32());
                postReplyMap(mReplyPump, reply);
                return true;
            }
            return false;
        }

    private:
        LLVector3d  mTargetGlobal;
        F32         mStopDist;
        F32         mTimeoutSec;
        std::string mReplyPump;
        LLTimer     mTimer;
    };

    class FriendMapTrackWatcher final : public LLEventTimer
    {
    public:
        FriendMapTrackWatcher(const ResolvedAvatarInfo& friend_info, const std::string& reply_pump)
            : LLEventTimer(0.15f)
            , mFriend(friend_info)
            , mReplyPump(reply_pump)
        {
            mTimer.start();
            LLAvatarTracker::instance().track(mFriend.mId, mFriend.mDisplayName);
            LLAvatarTracker::instance().findAgent();
        }

        bool tick() override
        {
            if (LLAvatarTracker::instance().getAvatarID() == mFriend.mId &&
                LLAvatarTracker::instance().haveTrackingInfo())
            {
                const LLVector3d global_pos = LLAvatarTracker::instance().getGlobalPos();
                LLAvatarTracker::instance().untrack(mFriend.mId);

                const F64 region_x = std::fmod(global_pos.mdV[0], 256.0);
                const F64 region_y = std::fmod(global_pos.mdV[1], 256.0);
                const F64 region_z = global_pos.mdV[2];

                LLSD reply;
                reply["ok"] = true;
                reply["friend"] = resolvedAvatarToLlsd(mFriend);
                reply["position_global"] = vec3dToLlsd(global_pos);
                LLSD local_est = LLSD::emptyArray();
                local_est.append(region_x);
                local_est.append(region_y);
                local_est.append(region_z);
                reply["estimated_region_coords"] = local_est;
                postReplyMap(mReplyPump, reply);
                return true;
            }
            if (mTimer.getElapsedTimeF32() >= 10.0f)
            {
                LLAvatarTracker::instance().untrack(mFriend.mId);
                postErrorReply(mReplyPump, "Timed out waiting for grid map location for friend (friend may be offline or in a hidden region).");
                return true;
            }
            return false;
        }

    private:
        ResolvedAvatarInfo mFriend;
        std::string        mReplyPump;
        LLTimer            mTimer;
    };

    void rotateAgentToPoint(const LLVector3& target_agent)
    {
        LLVector3 dir = target_agent - gAgent.getPositionAgent();
        dir.mV[VZ] = 0.f;
        if (dir.normVec() > 1e-4f)
        {
            gAgent.resetAxes(dir);
        }
    }

    bool ensureAgentStandingForMove(std::string& err_out)
    {
        if (isAgentAvatarValid() && gAgentAvatarp->isSitting())
        {
            if (RlvHandler::isEnabled() && gRlvHandler.hasBehaviour(RLV_BHVR_UNSIT))
            {
                err_out = "RLVa restriction active (@unsit): cannot stand up to walk/fly.";
                return false;
            }
            gAgent.standUp();
        }
        return true;
    }

    void startHighLevelMove(
        const LLVector3d& target_global,
        bool fly,
        F32 stop_dist,
        bool await_arrival,
        F32 timeout_sec,
        const std::string& reply_pump)
    {
        std::string stand_err;
        if (!ensureAgentStandingForMove(stand_err))
        {
            postErrorReply(reply_pump, stand_err);
            return;
        }

        if (fly && RlvHandler::isEnabled() && gRlvHandler.hasBehaviour(RLV_BHVR_FLY))
        {
            postErrorReply(reply_pump, "RLVa restriction active (@fly): flying is blocked.");
            return;
        }

        gAgent.setFlying(fly);
        rotateAgentToPoint(gAgent.getPosAgentFromGlobal(target_global));
        gAgent.startAutoPilotGlobal(
            target_global,
            fly ? "FlyTo" : "WalkTo",
            nullptr,
            nullptr,
            nullptr,
            stop_dist,
            0.03f,
            fly);

        if (!await_arrival)
        {
            LLSD reply;
            reply["ok"] = true;
            reply["started"] = true;
            reply["flying"] = fly;
            reply["target_global"] = vec3dToLlsd(target_global);
            reply["stop_distance"] = static_cast<F64>(stop_dist);
            postReplyMap(reply_pump, reply);
            return;
        }

        PrismMCPBridge::markReplyAsync(reply_pump, static_cast<F64>(timeout_sec) + 5.0);
        new AutoPilotArrivalWatcher(target_global, stop_dist, timeout_sec, reply_pump);
    }

    class PrismNavListener final : public LLEventAPI
    {
    public:
        PrismNavListener()
            : LLEventAPI("PrismNav", "High-level walkTo/flyTo/moveToAvatar/faceAvatar navigation, friend map location, and RLVa status inspection")
        {
            add("walkTo",
                "Auto-stand if seated, face [x, y, z], and walk via autopilot (blocking until arrival or timeout by default).",
                &PrismNavListener::walkTo,
                LLSDMap("reply", LLSD()));
            add("flyTo",
                "Auto-stand if seated, enable flight, and fly to [x, y, z] via autopilot (blocking until arrival or timeout by default).",
                &PrismNavListener::flyTo,
                LLSDMap("reply", LLSD()));
            add("moveToAvatar",
                "Resolve a nearby avatar by name/UUID and walk or fly within stop_distance of their current position.",
                &PrismNavListener::moveToAvatar,
                LLSDMap("reply", LLSD()));
            add("turnTo",
                "Rotate the agent body heading to face region coordinates [x, y, z].",
                &PrismNavListener::turnTo,
                LLSDMap("reply", LLSD()));
            add("faceAvatar",
                "Resolve a nearby avatar by name/UUID and rotate the agent body to face them.",
                &PrismNavListener::faceAvatar,
                LLSDMap("reply", LLSD()));
            add("stopMovement",
                "Cancel any active autopilot movement and optionally stop flying.",
                &PrismNavListener::stopMovement,
                LLSDMap("reply", LLSD()));
            add("locateFriendOnMap",
                "Locate an online friend anywhere on the grid (when granted map rights), returning global and region coordinates.",
                &PrismNavListener::locateFriendOnMap,
                LLSDMap("reply", LLSD()));
            add("getRlvStatus",
                "Inspect RLVa enabled state, version, active behavioral restrictions, and per-object restriction sources.",
                &PrismNavListener::getRlvStatus,
                LLSDMap("reply", LLSD()));
        }

    private:
        void walkOrFlyImpl(const LLSD& req, bool fly)
        {
            const std::string reply_pump = req["reply"].asString();
            LLVector3 target_agent;
            if (!parseVec3(req["position"], target_agent))
            {
                Response resp(LLSD(), req);
                resp.error("Requires 'position' as [x, y, z] or {x, y, z} in region coordinates.");
                return;
            }
            const F32 stop_dist = llclamp(req.has("stop_distance") ? static_cast<F32>(req["stop_distance"].asReal()) : 1.0f, 0.2f, 32.0f);
            const bool await_arrival = !req.has("await_arrival") || req["await_arrival"].asBoolean();
            const F32 timeout_sec = llclamp(req.has("timeout_sec") ? static_cast<F32>(req["timeout_sec"].asReal()) : 25.0f, 1.0f, 120.0f);

            startHighLevelMove(gAgent.getPosGlobalFromAgent(target_agent), fly, stop_dist, await_arrival, timeout_sec, reply_pump);
        }

        void walkTo(const LLSD& req) { walkOrFlyImpl(req, false); }
        void flyTo(const LLSD& req) { walkOrFlyImpl(req, true); }

        static bool findNearbyAvatarGlobalPos(const LLUUID& av_id, LLVector3d& out_global)
        {
            if (LLViewerObject* obj = gObjectList.findObject(av_id))
            {
                if (!obj->isDead())
                {
                    out_global = obj->getPositionGlobal();
                    return true;
                }
            }
            uuid_vec_t av_ids;
            std::vector<LLVector3d> positions;
            LLWorld::instance().getAvatars(&av_ids, &positions, gAgent.getPositionGlobal(), 4096.0f);
            for (size_t i = 0; i < av_ids.size() && i < positions.size(); ++i)
            {
                if (av_ids[i] == av_id)
                {
                    out_global = positions[i];
                    return true;
                }
            }
            return false;
        }

        void moveToAvatar(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string target = req["target"].asString();
            const bool fly = req.has("fly") && req["fly"].asBoolean();
            const F32 stop_dist = llclamp(req.has("stop_distance") ? static_cast<F32>(req["stop_distance"].asReal()) : 2.0f, 0.5f, 32.0f);
            const bool await_arrival = !req.has("await_arrival") || req["await_arrival"].asBoolean();
            const F32 timeout_sec = llclamp(req.has("timeout_sec") ? static_cast<F32>(req["timeout_sec"].asReal()) : 25.0f, 1.0f, 120.0f);

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump, fly, stop_dist, await_arrival, timeout_sec](const ResolvedAvatarInfo& resolved)
                {
                    LLVector3d target_global;
                    if (!findNearbyAvatarGlobalPos(resolved.mId, target_global))
                    {
                        postErrorReply(reply_pump, "Target avatar is not currently in the loaded region/nearby coarse list.");
                        return;
                    }
                    startHighLevelMove(target_global, fly, stop_dist, await_arrival, timeout_sec, reply_pump);
                });
        }

        void turnTo(const LLSD& req)
        {
            Response resp(LLSD(), req);
            LLVector3 target_agent;
            if (!parseVec3(req["position"], target_agent))
            {
                resp.error("turnTo requires 'position' as [x, y, z] or {x, y, z}.");
                return;
            }
            rotateAgentToPoint(target_agent);
            resp["ok"] = true;
            resp["facing_target"] = vec3ToLlsd(target_agent);
            resp["forward_axis"] = vec3ToLlsd(gAgent.getFrameAgent().getAtAxis());
        }

        void faceAvatar(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string target = req["target"].asString();

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump](const ResolvedAvatarInfo& resolved)
                {
                    LLVector3d pos_global;
                    if (!findNearbyAvatarGlobalPos(resolved.mId, pos_global))
                    {
                        postErrorReply(reply_pump, "Target avatar is not in nearby range.");
                        return;
                    }
                    const LLVector3 pos_agent = gAgent.getPosAgentFromGlobal(pos_global);
                    rotateAgentToPoint(pos_agent);

                    LLSD reply;
                    reply["ok"] = true;
                    reply["target"] = resolvedAvatarToLlsd(resolved);
                    reply["target_position_agent"] = vec3ToLlsd(pos_agent);
                    reply["forward_axis"] = vec3ToLlsd(gAgent.getFrameAgent().getAtAxis());
                    postReplyMap(reply_pump, reply);
                });
        }

        void stopMovement(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const bool was_active = gAgent.getAutoPilot();
            gAgent.stopAutoPilot(true);
            if (req.has("stop_flying") && req["stop_flying"].asBoolean())
            {
                gAgent.setFlying(false);
            }
            resp["ok"] = true;
            resp["was_autopilot_active"] = was_active;
            resp["flying"] = gAgent.getFlying();
            resp["position_agent"] = vec3ToLlsd(gAgent.getPositionAgent());
        }

        void locateFriendOnMap(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string target = req["target"].asString();

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump](const ResolvedAvatarInfo& resolved)
                {
                    const LLRelationship* rel = LLAvatarTracker::instance().getBuddyInfo(resolved.mId);
                    if (!rel)
                    {
                        postErrorReply(reply_pump, "Target avatar is not on your friends list.");
                        return;
                    }
                    if (!rel->isRightGrantedFrom(LLRelationship::GRANT_MAP_LOCATION))
                    {
                        postErrorReply(reply_pump, "Friend has not granted you permission to locate them on the map.");
                        return;
                    }
                    if (!rel->isOnline())
                    {
                        postErrorReply(reply_pump, "Friend is currently offline.");
                        return;
                    }

                    PrismMCPBridge::markReplyAsync(reply_pump, 12.0);
                    new FriendMapTrackWatcher(resolved, reply_pump);
                });
        }

        void getRlvStatus(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const bool enabled = RlvHandler::isEnabled();
            resp["ok"] = true;
            resp["enabled"] = enabled;
            resp["version"] = RlvStrings::getVersion(LLUUID::null);

            LLSD active_bhvrs = LLSD::emptyArray();
            LLSD objects = LLSD::emptyArray();
            if (enabled)
            {
                for (int b = 0; b < RLV_BHVR_COUNT; ++b)
                {
                    const ERlvBehaviour bhvr = static_cast<ERlvBehaviour>(b);
                    if (gRlvHandler.hasBehaviour(bhvr))
                    {
                        const RlvBehaviourInfo* info = RlvBehaviourDictionary::instance().getBehaviourInfo(bhvr, RLV_TYPE_ADDREM);
                        active_bhvrs.append(info ? info->getBehaviour() : std::to_string(b));
                    }
                }

                for (const auto& kv : gRlvHandler.getObjectMap())
                {
                    const RlvObject& robj = kv.second;
                    LLSD orow;
                    orow["object_id"] = kv.first;
                    orow["root_id"] = robj.getRootID();
                    orow["attach_pt"] = robj.getAttachPt();
                    if (LLViewerObject* vo = gObjectList.findObject(kv.first))
                    {
                        if (LLViewerInventoryItem* inv = gInventory.getItem(vo->getAttachmentItemID()))
                        {
                            orow["name"] = inv->getName();
                        }
                    }
                    orow["restrictions"] = robj.getStatusString(std::string(), ",");
                    objects.append(orow);
                }
            }
            resp["active_behaviours"] = active_bhvrs;
            resp["restricting_object_count"] = static_cast<S32>(objects.size());
            resp["restricting_objects"] = objects;
        }
    };

    //=========================================================================
    // 10. PrismInventory LLEventAPI (Folders, Notecards, Rename/Move/Trash, Give)
    //=========================================================================
    std::string serializePlainNotecardText(const std::string& body)
    {
        LLNotecard nc(LLNotecard::MAX_SIZE);
        nc.setText(body);
        std::ostringstream oss;
        nc.exportStream(oss);
        return oss.str();
    }

    void uploadNotecardBodyAsync(
        const LLUUID& item_id,
        const LLUUID& object_id,
        const std::string& body,
        const std::string& reply_pump)
    {
        const std::string serialized = serializePlainNotecardText(body);
        if (object_id.notNull())
        {
            LLViewerObject* prim = gObjectList.findObject(object_id);
            if (!prim || prim->isDead() || !prim->getRegion())
            {
                postErrorReply(reply_pump, "Target prim " + object_id.asString() + " not found.");
                return;
            }
            const std::string url = prim->getRegion()->getCapability("UpdateNotecardTaskInventory");
            if (url.empty())
            {
                postErrorReply(reply_pump, "UpdateNotecardTaskInventory capability is unavailable.");
                return;
            }
            PrismMCPBridge::markReplyAsync(reply_pump, 30.0);
            LLResourceUploadInfo::ptr_t info = std::make_shared<LLBufferedAssetUploadInfo>(
                object_id,
                item_id,
                LLAssetType::AT_NOTECARD,
                serialized,
                [reply_pump, item_id, object_id](LLUUID, LLUUID, LLUUID new_asset_id, LLSD)
                {
                    LLSD reply;
                    reply["ok"] = true;
                    reply["item_id"] = item_id;
                    reply["object_id"] = object_id;
                    reply["asset_id"] = new_asset_id;
                    postReplyMap(reply_pump, reply);
                },
                [reply_pump](LLUUID, LLUUID, LLSD, std::string reason) -> bool
                {
                    postErrorReply(reply_pump, "Task notecard upload failed: " + reason);
                    return false;
                });
            LLViewerAssetUpload::EnqueueInventoryUpload(url, info);
            return;
        }

        const std::string url = gAgent.getRegion() ? gAgent.getRegion()->getCapability("UpdateNotecardAgentInventory") : std::string();
        if (url.empty())
        {
            postErrorReply(reply_pump, "UpdateNotecardAgentInventory capability is unavailable.");
            return;
        }
        PrismMCPBridge::markReplyAsync(reply_pump, 30.0);
        LLResourceUploadInfo::ptr_t info = std::make_shared<LLBufferedAssetUploadInfo>(
            item_id,
            LLAssetType::AT_NOTECARD,
            serialized,
            [reply_pump, item_id](LLUUID, LLUUID new_asset_id, LLUUID, LLSD)
            {
                LLSD reply;
                reply["ok"] = true;
                reply["item_id"] = item_id;
                reply["asset_id"] = new_asset_id;
                postReplyMap(reply_pump, reply);
            },
            [reply_pump](LLUUID, LLUUID, LLSD, std::string reason) -> bool
            {
                postErrorReply(reply_pump, "Inventory notecard upload failed: " + reason);
                return false;
            });
        LLViewerAssetUpload::EnqueueInventoryUpload(url, info);
    }

    class PrismNotecardCreatedCallback final : public LLInventoryCallback
    {
    public:
        PrismNotecardCreatedCallback(std::string reply_pump, std::string initial_text, bool has_text)
            : mReplyPump(std::move(reply_pump))
            , mInitialText(std::move(initial_text))
            , mHasText(has_text)
        {
        }

        void fire(const LLUUID& inv_item_id) override
        {
            if (inv_item_id.isNull())
            {
                postErrorReply(mReplyPump, "Failed to create inventory notecard.");
                return;
            }
            if (mHasText)
            {
                uploadNotecardBodyAsync(inv_item_id, LLUUID::null, mInitialText, mReplyPump);
                return;
            }
            LLSD reply;
            reply["ok"] = true;
            reply["item_id"] = inv_item_id;
            postReplyMap(mReplyPump, reply);
        }

    private:
        std::string mReplyPump;
        std::string mInitialText;
        bool        mHasText;
    };

    class PrismInventoryListener final : public LLEventAPI
    {
    public:
        PrismInventoryListener()
            : LLEventAPI("PrismInventory", "Create folders/notecards, read/write notecard text, rename/move/trash-delete inventory items, and give items to avatars")
        {
            add("createFolder",
                "Create a new inventory folder under parent_id (defaults to My Inventory root).",
                &PrismInventoryListener::createFolder,
                LLSDMap("reply", LLSD()));
            add("createNotecard",
                "Create a new inventory notecard with optional initial text body.",
                &PrismInventoryListener::createNotecard,
                LLSDMap("reply", LLSD()));
            add("readNotecard",
                "Read the text contents of an agent inventory or in-world prim notecard.",
                &PrismInventoryListener::readNotecard,
                LLSDMap("reply", LLSD()));
            add("writeNotecard",
                "Overwrite and upload the text contents of an existing agent inventory or in-world prim notecard.",
                &PrismInventoryListener::writeNotecard,
                LLSDMap("reply", LLSD()));
            add("renameInventoryItem",
                "Rename an inventory item or non-system folder.",
                &PrismInventoryListener::renameInventoryItem,
                LLSDMap("reply", LLSD()));
            add("moveInventoryItem",
                "Move an inventory item or user folder into new_parent_id.",
                &PrismInventoryListener::moveInventoryItem,
                LLSDMap("reply", LLSD()));
            add("deleteInventoryItem",
                "Move an inventory item or user folder safely to the Trash folder (permanent purge/emptyTrash is never exposed).",
                &PrismInventoryListener::deleteInventoryItem,
                LLSDMap("reply", LLSD()));
            add("giveInventory",
                "Give an inventory item or folder to a target avatar (requires confirm=true when transferring a no-copy item).",
                &PrismInventoryListener::giveInventory,
                LLSDMap("reply", LLSD()));
        }

    private:
        void createFolder(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            std::string name = req["name"].asString();
            LLStringUtil::trim(name);
            if (name.empty())
            {
                Response resp(LLSD(), req);
                resp.error("createFolder requires a non-empty 'name'.");
                return;
            }
            const LLUUID parent_id = req.has("parent_id") && req["parent_id"].asUUID().notNull()
                ? req["parent_id"].asUUID()
                : gInventory.getRootFolderID();
            if (!gInventory.getCategory(parent_id))
            {
                Response resp(LLSD(), req);
                resp.error("Parent folder " + parent_id.asString() + " not found.");
                return;
            }

            PrismMCPBridge::markReplyAsync(reply_pump, 20.0);
            gInventory.createNewCategory(
                parent_id,
                LLFolderType::FT_NONE,
                name,
                [reply_pump, parent_id, name](const LLUUID& new_cat_id)
                {
                    if (new_cat_id.isNull())
                    {
                        postErrorReply(reply_pump, "Failed to create folder '" + name + "'.");
                        return;
                    }
                    gInventory.notifyObservers();
                    LLSD reply;
                    reply["ok"] = true;
                    reply["folder_id"] = new_cat_id;
                    reply["parent_id"] = parent_id;
                    reply["name"] = name;
                    postReplyMap(reply_pump, reply);
                });
        }

        void createNotecard(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const std::string name = (req.has("name") && !req["name"].asString().empty())
                ? req["name"].asString()
                : std::string("New Note");
            const std::string desc = req.has("description") ? req["description"].asString() : std::string();
            const LLUUID folder_id = req.has("folder_id") && req["folder_id"].asUUID().notNull()
                ? req["folder_id"].asUUID()
                : gInventory.findCategoryUUIDForType(LLFolderType::FT_NOTECARD);
            const bool has_text = req.has("text");
            const std::string initial_text = has_text ? req["text"].asString() : std::string();

            PrismMCPBridge::markReplyAsync(reply_pump, 30.0);
            LLPointer<LLInventoryCallback> cb = new PrismNotecardCreatedCallback(reply_pump, initial_text, has_text);
            create_inventory_item(
                gAgent.getID(),
                gAgent.getSessionID(),
                folder_id,
                LLTransactionID::tnull,
                name,
                desc,
                LLAssetType::AT_NOTECARD,
                LLInventoryType::IT_NOTECARD,
                0,
                LLFloaterPerms::getNextOwnerPerms("Notecards"),
                cb);
        }

        void readNotecard(const LLSD& req)
        {
            const LLUUID item_id = req["item_id"].asUUID();
            const LLUUID object_id = req.has("object_id") ? req["object_id"].asUUID() : LLUUID::null;
            const std::string reply_pump = req["reply"].asString();
            if (item_id.isNull())
            {
                Response resp(LLSD(), req);
                resp.error("readNotecard requires 'item_id'.");
                return;
            }

            LLHost host;
            LLUUID owner_id;
            LLUUID asset_id;
            std::string nc_name;

            if (object_id.notNull())
            {
                LLViewerObject* prim = gObjectList.findObject(object_id);
                if (!prim || prim->isDead() || !prim->getRegion())
                {
                    Response resp(LLSD(), req);
                    resp.error("Target prim " + object_id.asString() + " not found.");
                    return;
                }
                LLInventoryItem* item = dynamic_cast<LLInventoryItem*>(prim->getInventoryObject(item_id));
                if (!item || item->getType() != LLAssetType::AT_NOTECARD)
                {
                    Response resp(LLSD(), req);
                    resp.error("Notecard item not found in prim cache (call PrismLSL_listObjectInventory first).");
                    return;
                }
                if (!gAgent.allowOperation(PERM_COPY, item->getPermissions(), GP_OBJECT_MANIPULATE))
                {
                    Response resp(LLSD(), req);
                    resp.error("Insufficient permissions to read restricted task notecard.");
                    return;
                }
                host = prim->getRegion()->getHost();
                owner_id = item->getPermissions().getOwner();
                asset_id = item->getAssetUUID();
                nc_name = item->getName();
            }
            else
            {
                LLViewerInventoryItem* item = gInventory.getItem(item_id);
                if (!item || item->getType() != LLAssetType::AT_NOTECARD)
                {
                    Response resp(LLSD(), req);
                    resp.error("Agent inventory notecard " + item_id.asString() + " not found.");
                    return;
                }
                owner_id = item->getPermissions().getOwner();
                asset_id = item->getAssetUUID();
                nc_name = item->getName();
                if (asset_id.isNull())
                {
                    Response resp(LLSD(), req);
                    resp["ok"] = true;
                    resp["item_id"] = item_id;
                    resp["name"] = nc_name;
                    resp["text"] = std::string();
                    resp["embedded_item_count"] = 0;
                    return;
                }
            }

            PrismMCPBridge::markReplyAsync(reply_pump, 25.0);
            struct NotecardReadCtx
            {
                std::string reply_pump;
                LLUUID      item_id;
                LLUUID      object_id;
                std::string name;
            };
            auto* ctx = new NotecardReadCtx{ reply_pump, item_id, object_id, nc_name };

            gAssetStorage->getInvItemAsset(
                host,
                gAgent.getID(),
                gAgent.getSessionID(),
                owner_id,
                object_id,
                item_id,
                asset_id,
                LLAssetType::AT_NOTECARD,
                [](const LLUUID& fetched_asset_id, LLAssetType::EType asset_type, void* user_data, S32 status, LLExtStat)
                {
                    std::unique_ptr<NotecardReadCtx> holder(static_cast<NotecardReadCtx*>(user_data));
                    if (status != LL_ERR_NOERR)
                    {
                        postErrorReply(holder->reply_pump, "Notecard asset fetch failed with status " + std::to_string(status));
                        return;
                    }
                    LLFileSystem file(fetched_asset_id, asset_type);
                    const S32 len = file.getSize();
                    std::string raw;
                    if (len > 0)
                    {
                        std::vector<char> buf(static_cast<size_t>(len) + 1, '\0');
                        file.read(reinterpret_cast<U8*>(buf.data()), len);
                        raw.assign(buf.data(), static_cast<size_t>(len));
                    }

                    LLNotecard nc(LLNotecard::MAX_SIZE);
                    std::istringstream iss(raw);
                    const bool parsed = nc.importStream(iss);

                    LLSD reply;
                    reply["ok"] = true;
                    reply["item_id"] = holder->item_id;
                    if (holder->object_id.notNull()) reply["object_id"] = holder->object_id;
                    reply["name"] = holder->name;
                    reply["asset_id"] = fetched_asset_id;
                    reply["text"] = parsed ? nc.getText() : raw;
                    reply["embedded_item_count"] = parsed ? static_cast<S32>(nc.getItems().size()) : 0;
                    postReplyMap(holder->reply_pump, reply);
                },
                ctx,
                true);
        }

        void writeNotecard(const LLSD& req)
        {
            const LLUUID item_id = req["item_id"].asUUID();
            const LLUUID object_id = req.has("object_id") ? req["object_id"].asUUID() : LLUUID::null;
            const std::string reply_pump = req["reply"].asString();
            if (item_id.isNull() || !req.has("text"))
            {
                Response resp(LLSD(), req);
                resp.error("writeNotecard requires 'item_id' and 'text'.");
                return;
            }

            if (object_id.isNull())
            {
                LLViewerInventoryItem* item = gInventory.getItem(item_id);
                if (!item || item->getType() != LLAssetType::AT_NOTECARD)
                {
                    Response resp(LLSD(), req);
                    resp.error("Inventory notecard " + item_id.asString() + " not found.");
                    return;
                }
                if (!gAgent.allowOperation(PERM_MODIFY, item->getPermissions(), GP_OBJECT_MANIPULATE))
                {
                    Response resp(LLSD(), req);
                    resp.error("Insufficient permissions to modify notecard.");
                    return;
                }
            }
            else
            {
                LLViewerObject* prim = gObjectList.findObject(object_id);
                if (!prim || prim->isDead() || !prim->permModify())
                {
                    Response resp(LLSD(), req);
                    resp.error("Target prim not found or not modifiable.");
                    return;
                }
            }

            uploadNotecardBodyAsync(item_id, object_id, req["text"].asString(), reply_pump);
        }

        void renameInventoryItem(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const LLUUID id = req.has("item_id") ? req["item_id"].asUUID() : req["id"].asUUID();
            std::string new_name = req["new_name"].asString();
            LLStringUtil::trim(new_name);
            if (id.isNull() || new_name.empty())
            {
                resp.error("renameInventoryItem requires 'item_id' and non-empty 'new_name'.");
                return;
            }

            if (LLViewerInventoryItem* item = gInventory.getItem(id))
            {
                if (!gAgent.allowOperation(PERM_MODIFY, item->getPermissions(), GP_OBJECT_MANIPULATE) && !item->getIsLinkType())
                {
                    resp.error("Item does not have Modify permission to rename.");
                    return;
                }
                LLSD updates;
                updates["name"] = new_name;
                update_inventory_item(id, updates, LLPointer<LLInventoryCallback>(nullptr));
                resp["ok"] = true;
                resp["id"] = id;
                resp["type"] = "item";
                resp["new_name"] = new_name;
                return;
            }
            if (LLViewerInventoryCategory* cat = gInventory.getCategory(id))
            {
                if (LLFolderType::lookupIsProtectedType(cat->getPreferredType()))
                {
                    resp.error("Cannot rename a protected system inventory folder.");
                    return;
                }
                rename_category(&gInventory, id, new_name, nullptr);
                resp["ok"] = true;
                resp["id"] = id;
                resp["type"] = "folder";
                resp["new_name"] = new_name;
                return;
            }
            resp.error("Inventory item or folder " + id.asString() + " not found.");
        }

        void moveInventoryItem(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const LLUUID id = req.has("item_id") ? req["item_id"].asUUID() : req["id"].asUUID();
            const LLUUID new_parent_id = req["new_parent_id"].asUUID();
            LLViewerInventoryCategory* dest_cat = gInventory.getCategory(new_parent_id);
            if (id.isNull() || !dest_cat)
            {
                resp.error("Valid 'item_id' and existing 'new_parent_id' folder UUID are required.");
                return;
            }

            if (LLViewerInventoryItem* item = gInventory.getItem(id))
            {
                change_item_parent(id, new_parent_id);
                resp["ok"] = true;
                resp["id"] = id;
                resp["type"] = "item";
                resp["new_parent_id"] = new_parent_id;
                return;
            }
            if (LLViewerInventoryCategory* cat = gInventory.getCategory(id))
            {
                if (LLFolderType::lookupIsProtectedType(cat->getPreferredType()))
                {
                    resp.error("Cannot move a protected system inventory folder.");
                    return;
                }
                if (id == new_parent_id || gInventory.isObjectDescendentOf(new_parent_id, id))
                {
                    resp.error("Cannot move a folder into itself or its own descendant.");
                    return;
                }
                gInventory.changeCategoryParent(cat, new_parent_id, false);
                gInventory.notifyObservers();
                resp["ok"] = true;
                resp["id"] = id;
                resp["type"] = "folder";
                resp["new_parent_id"] = new_parent_id;
                return;
            }
            resp.error("Inventory item or folder " + id.asString() + " not found.");
        }

        void deleteInventoryItem(const LLSD& req)
        {
            Response resp(LLSD(), req);
            const LLUUID id = req.has("item_id") ? req["item_id"].asUUID() : req["id"].asUUID();
            if (id.isNull())
            {
                resp.error("deleteInventoryItem requires 'item_id'.");
                return;
            }
            const LLUUID trash_id = gInventory.findCategoryUUIDForType(LLFolderType::FT_TRASH);
            if (id == trash_id || gInventory.isObjectDescendentOf(id, trash_id))
            {
                resp.error("Safety guardrail: item is already in Trash; permanent purging is never allowed over MCP.");
                return;
            }

            if (gInventory.getItem(id))
            {
                remove_inventory_item(id, nullptr, false);
                gInventory.notifyObservers();
                resp["ok"] = true;
                resp["id"] = id;
                resp["type"] = "item";
                resp["trash_folder_id"] = trash_id;
                return;
            }
            if (LLViewerInventoryCategory* cat = gInventory.getCategory(id))
            {
                if (LLFolderType::lookupIsProtectedType(cat->getPreferredType()))
                {
                    resp.error("Cannot delete a protected system inventory folder.");
                    return;
                }
                remove_inventory_category(id, nullptr);
                gInventory.notifyObservers();
                resp["ok"] = true;
                resp["id"] = id;
                resp["type"] = "folder";
                resp["trash_folder_id"] = trash_id;
                return;
            }
            resp.error("Inventory item or folder " + id.asString() + " not found.");
        }

        void giveInventory(const LLSD& req)
        {
            const std::string reply_pump = req["reply"].asString();
            const LLUUID item_id = req["item_id"].asUUID();
            const std::string target = req["target"].asString();
            const bool confirmed = req.has("confirm") && req["confirm"].asBoolean();

            if (item_id.isNull())
            {
                Response resp(LLSD(), req);
                resp.error("giveInventory requires 'item_id'.");
                return;
            }

            LLViewerInventoryItem* item = gInventory.getItem(item_id);
            LLViewerInventoryCategory* cat = item ? nullptr : gInventory.getCategory(item_id);
            if (!item && !cat)
            {
                Response resp(LLSD(), req);
                resp.error("Inventory item or folder " + item_id.asString() + " not found.");
                return;
            }

            if (item)
            {
                if (!LLGiveInventory::isInventoryGiveAcceptable(item))
                {
                    Response resp(LLSD(), req);
                    resp.error("Item '" + item->getName() + "' cannot be transferred (no-transfer or worn/locked).");
                    return;
                }
                const bool is_copyable = gAgent.allowOperation(PERM_COPY, item->getPermissions(), GP_OBJECT_MANIPULATE);
                if (!is_copyable && !confirmed)
                {
                    Response resp(LLSD(), req);
                    resp["ok"] = false;
                    resp["requires_confirm"] = true;
                    resp["item_id"] = item_id;
                    resp["name"] = item->getName();
                    resp.error("Giving a no-copy item permanently transfers ownership out of your inventory; pass confirm=true.");
                    return;
                }
            }

            resolveAvatarTargetAsync(target, reply_pump,
                [reply_pump, item_id, confirmed](const ResolvedAvatarInfo& resolved)
                {
                    if (RlvHandler::isEnabled() && !RlvActions::canGiveInventory(resolved.mId))
                    {
                        postErrorReply(reply_pump, "RLVa restriction active (@share): giving inventory to target avatar is blocked.");
                        return;
                    }

                    LLViewerInventoryItem* cur_item = gInventory.getItem(item_id);
                    LLViewerInventoryCategory* cur_cat = cur_item ? nullptr : gInventory.getCategory(item_id);
                    if (cur_item)
                    {
                        const bool is_copyable = gAgent.allowOperation(PERM_COPY, cur_item->getPermissions(), GP_OBJECT_MANIPULATE);
                        if (!is_copyable && !confirmed)
                        {
                            postErrorReply(reply_pump, "No-copy item transfer requires confirm=true.");
                            return;
                        }
                        const LLUUID sess_id = LLIMMgr::computeSessionID(IM_NOTHING_SPECIAL, resolved.mId);
                        if (!is_copyable)
                        {
                            // Direct no-copy transfer without blocking on viewer UI confirmation dialog
                            LLSD payload;
                            payload["agent_id"] = resolved.mId;
                            payload["item_id"] = item_id;
                            LLSD yes_resp;
                            yes_resp["Yes"] = true;
                            LLNotificationPtr dummy;
                            std::string full_name;
                            LLAgentUI::buildFullname(full_name);
                            LLUUID transaction_id;
                            transaction_id.generate();
                            const S32 bucket_size = sizeof(U8) + UUID_BYTES;
                            U8 bucket[bucket_size];
                            bucket[0] = static_cast<U8>(cur_item->getType());
                            memcpy(&bucket[1], &(cur_item->getUUID().mData), UUID_BYTES);
                            send_improved_im(
                                resolved.mId,
                                full_name,
                                cur_item->getName(),
                                IM_ONLINE,
                                IM_INVENTORY_OFFERED,
                                transaction_id,
                                NO_TIMESTAMP,
                                bucket,
                                bucket_size);
                            gInventory.deleteObject(cur_item->getUUID());
                            gInventory.notifyObservers();
                        }
                        else
                        {
                            const bool ok = LLGiveInventory::doGiveInventoryItem(resolved.mId, cur_item, sess_id);
                            if (!ok)
                            {
                                postErrorReply(reply_pump, "Viewer declined inventory transfer for '" + cur_item->getName() + "'.");
                                return;
                            }
                        }

                        LLSD reply;
                        reply["ok"] = true;
                        reply["item_id"] = item_id;
                        reply["name"] = cur_item->getName();
                        reply["was_copyable"] = is_copyable;
                        reply["recipient"] = resolvedAvatarToLlsd(resolved);
                        postReplyMap(reply_pump, reply);
                        return;
                    }
                    if (cur_cat)
                    {
                        const LLUUID sess_id = LLIMMgr::computeSessionID(IM_NOTHING_SPECIAL, resolved.mId);
                        const bool ok = LLGiveInventory::doGiveInventoryCategory(resolved.mId, cur_cat, sess_id);
                        if (!ok)
                        {
                            postErrorReply(reply_pump, "Viewer declined folder transfer (folder may contain no-transfer or worn items).");
                            return;
                        }
                        LLSD reply;
                        reply["ok"] = true;
                        reply["folder_id"] = item_id;
                        reply["name"] = cur_cat->getName();
                        reply["recipient"] = resolvedAvatarToLlsd(resolved);
                        postReplyMap(reply_pump, reply);
                        return;
                    }
                    postErrorReply(reply_pump, "Inventory item or folder no longer exists.");
                });
        }
    };

    std::unique_ptr<PrismProfilerListener>  sProfilerListener;
    std::unique_ptr<PrismCameraListener>    sCameraListener;
    std::unique_ptr<PrismSceneListener>     sSceneListener;
    std::unique_ptr<PrismLSLListener>       sLslListener;
    std::unique_ptr<PrismChatListener>      sChatListener;
    std::unique_ptr<PrismSocialListener>    sSocialListener;
    std::unique_ptr<PrismGroupsListener>    sGroupsListener;
    std::unique_ptr<PrismWorldListener>     sWorldListener;
    std::unique_ptr<PrismNavListener>       sNavListener;
    std::unique_ptr<PrismInventoryListener> sInventoryListener;
} // namespace

namespace PrismMCPListeners
{
    void initListeners()
    {
        if (!sProfilerListener)  sProfilerListener  = std::make_unique<PrismProfilerListener>();
        if (!sCameraListener)    sCameraListener    = std::make_unique<PrismCameraListener>();
        if (!sSceneListener)     sSceneListener     = std::make_unique<PrismSceneListener>();
        if (!sLslListener)       sLslListener       = std::make_unique<PrismLSLListener>();
        if (!sChatListener)      sChatListener      = std::make_unique<PrismChatListener>();
        if (!sSocialListener)    sSocialListener    = std::make_unique<PrismSocialListener>();
        if (!sGroupsListener)    sGroupsListener    = std::make_unique<PrismGroupsListener>();
        if (!sWorldListener)     sWorldListener     = std::make_unique<PrismWorldListener>();
        if (!sNavListener)       sNavListener       = std::make_unique<PrismNavListener>();
        if (!sInventoryListener) sInventoryListener = std::make_unique<PrismInventoryListener>();
    }

    void shutdownListeners()
    {
        sShaderProfileCallbacks.clear();
        sScriptChatBuffer.clear();
        sNearbyChatBuffer.clear();
        sInventoryListener.reset();
        sNavListener.reset();
        sWorldListener.reset();
        sGroupsListener.reset();
        sSocialListener.reset();
        sChatListener.reset();
        sLslListener.reset();
        sSceneListener.reset();
        sCameraListener.reset();
        sProfilerListener.reset();
    }

    void notifyShaderProfileReport(const boost::json::value& stats, const std::string& report_path)
    {
        if (sShaderProfileCallbacks.empty())
        {
            return;
        }
        auto callbacks = std::move(sShaderProfileCallbacks);
        sShaderProfileCallbacks.clear();
        for (auto& cb : callbacks)
        {
            if (cb)
            {
                cb(stats, report_path);
            }
        }
    }

    void recordChatOutput(const LLChat& chat_msg)
    {
        if (!PrismMCPBridge::instance().isRunning())
        {
            return;
        }

        {
            if (sNearbyChatBuffer.size() >= kMaxNearbyChatRecords)
            {
                sNearbyChatBuffer.pop_front();
            }
            ScriptChatRecord nearby_rec;
            nearby_rec.mTimestampUtc = LLDate::now().asString();
            nearby_rec.mFromId = chat_msg.mFromID;
            nearby_rec.mOwnerId = chat_msg.mOwnerID;
            nearby_rec.mFromName = chat_msg.mFromName;
            nearby_rec.mChatType = chat_msg.mChatType;
            nearby_rec.mSourceType = chat_msg.mSourceType;
            nearby_rec.mText = chat_msg.mText;
            sNearbyChatBuffer.push_back(std::move(nearby_rec));
        }

        if (chat_msg.mChatType != CHAT_TYPE_DEBUG_MSG &&
            chat_msg.mChatType != CHAT_TYPE_OWNER &&
            chat_msg.mSourceType != CHAT_SOURCE_OBJECT)
        {
            return;
        }

        if (sScriptChatBuffer.size() >= kMaxScriptChatRecords)
        {
            sScriptChatBuffer.pop_front();
        }

        ScriptChatRecord rec;
        rec.mTimestampUtc = LLDate::now().asString();
        rec.mFromId = chat_msg.mFromID;
        rec.mOwnerId = chat_msg.mOwnerID;
        rec.mFromName = chat_msg.mFromName;
        rec.mChatType = chat_msg.mChatType;
        rec.mSourceType = chat_msg.mSourceType;
        rec.mText = chat_msg.mText;
        sScriptChatBuffer.push_back(std::move(rec));
    }
}
