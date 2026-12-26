#pragma once

#include "llsd.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

#include <boost/signals2.hpp>

class LLEventStream;

class PrismMCPBridge
{
public:
    static PrismMCPBridge& instance();

    void init();
    void shutdown();

    bool isRunning() const { return mRunning.load(std::memory_order_acquire); }
    bool isClientConnected() const { return mClientConnected.load(std::memory_order_acquire); }
    const std::string& getPipeName() const { return mPipeName; }

    // Used by async LLEventAPI operations (e.g. PrismProfiler, PrismLSL) to signal
    // that their response will be posted asynchronously on `reply_pump_name` rather
    // than before LLEventPump::post() returns.
    static void markReplyAsync(const std::string& reply_pump_name, F64 timeout_seconds = 60.0);

    // Security & RLVa guardrail validation (exposed for unit/self-testing).
    static bool validateRequestSecurity(
        const std::string& api,
        const std::string& method,
        const LLSD& params,
        std::string& error_out);

    static bool isSensitiveControlKey(const std::string& key);

private:
    PrismMCPBridge() = default;
    ~PrismMCPBridge();

    PrismMCPBridge(const PrismMCPBridge&) = delete;
    PrismMCPBridge& operator=(const PrismMCPBridge&) = delete;

    void startServer();
    void stopServer();
    void pipeWorkerLoop();
    void handleClientLine(const std::string& line, uint64_t session_epoch);
    void enqueuePipeLine(uint64_t session_epoch, std::string json_line);
    void pruneTimedOutAsyncReplies();

    struct PendingAsyncSlot
    {
        uint64_t                       mSessionEpoch{ 0 };
        std::string                    mReqIdJson;
        std::string                    mPumpName;
        F64                            mDeadlineSeconds{ 0.0 };
        F64                            mTimeoutDuration{ 60.0 };
        bool                           mMarkedAsync{ false };
        bool                           mCompleted{ false };
        std::unique_ptr<LLEventStream> mReplyPump;
    };

    bool                               mInitialized{ false };
    std::atomic<bool>                  mRunning{ false };
    std::atomic<bool>                  mStopRequested{ false };
    std::atomic<bool>                  mClientConnected{ false };
    std::atomic<uint64_t>              mSessionEpoch{ 0 };
    std::string                        mPipeName;
    std::string                        mUserSid;
    void*                              mStopEvent{ nullptr };
    void*                              mWriteWakeEvent{ nullptr };
    std::thread                        mWorkerThread;

    std::mutex                         mWriteMutex;
    std::vector<std::string>           mOutboundLines;

    boost::signals2::scoped_connection mSettingConnection;
    boost::signals2::scoped_connection mMainloopTickConnection;

    // Main-thread only map of in-flight asynchronous LLEventAPI replies keyed by reply pump name
    std::unordered_map<std::string, std::shared_ptr<PendingAsyncSlot>> mPendingAsync;
};
