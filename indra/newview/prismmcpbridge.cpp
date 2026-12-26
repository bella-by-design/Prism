#include "llviewerprecompiledheaders.h"

#include "prismmcpbridge.h"

#include "lazyeventapi.h"
#include "llagent.h"
#include "llappviewer.h"
#include "llbase64.h"
#include "lleventapi.h"
#include "llevents.h"
#include "llnotificationsutil.h"
#include "llsdjson.h"
#include "llsdutil.h"
#include "llstartup.h"
#include "llstring.h"
#include "lltimer.h"
#include "lluictrl.h"
#include "lluuid.h"
#include "llversioninfo.h"
#include "llviewercontrol.h"
#include "llviewernetwork.h"
#include "llviewerregion.h"
#include "prismmcplisteners.h"
#include "rlvactions.h"
#include "rlvdefines.h"
#include "rlvhandler.h"
#include "workqueue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <boost/json.hpp>

#if LL_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <sddl.h>
#endif

namespace
{
    std::string toLowerAscii(std::string s)
    {
        std::transform(s.begin(), s.end(), s.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    bool containsAnySubstring(const std::string& haystack_lower, std::initializer_list<const char*> needles)
    {
        for (const char* needle : needles)
        {
            if (haystack_lower.find(needle) != std::string::npos)
            {
                return true;
            }
        }
        return false;
    }

    // Safe LLSD -> boost::json converter that never calls LL_ERRS on TypeBinary
    // and sanitizes NaN/Inf floats into null so strict JSON-RPC 2.0 parsers never fail.
    boost::json::value safeLlsdToJson(const LLSD& val)
    {
        switch (val.type())
        {
        case LLSD::TypeUndefined:
            return nullptr;
        case LLSD::TypeBoolean:
            return val.asBoolean();
        case LLSD::TypeInteger:
            return static_cast<std::int64_t>(val.asInteger());
        case LLSD::TypeReal:
        {
            const F64 d = val.asReal();
            if (!std::isfinite(d))
            {
                return nullptr;
            }
            return d;
        }
        case LLSD::TypeURI:
        case LLSD::TypeDate:
        case LLSD::TypeUUID:
        case LLSD::TypeString:
        {
            const std::string s = val.asString();
            return boost::json::value(boost::json::string_view(s.data(), s.size()));
        }
        case LLSD::TypeBinary:
        {
            const LLSD::Binary& bin = val.asBinary();
            boost::json::object bobj;
            bobj["encoding"] = "base64";
            bobj["byte_length"] = static_cast<std::uint64_t>(bin.size());
            bobj["data"] = bin.empty() ? std::string() : LLBase64::encode(bin.data(), bin.size());
            return bobj;
        }
        case LLSD::TypeMap:
        {
            boost::json::object obj;
            obj.reserve(val.size());
            for (const auto& kv : llsd::inMap(val))
            {
                obj[kv.first] = safeLlsdToJson(kv.second);
            }
            return obj;
        }
        case LLSD::TypeArray:
        {
            boost::json::array arr;
            arr.reserve(val.size());
            for (const auto& elem : llsd::inArray(val))
            {
                arr.push_back(safeLlsdToJson(elem));
            }
            return arr;
        }
        default:
            return nullptr;
        }
    }

    // Filter sensitive settings out of LLViewerControl::vars bulk dumps
    void scrubControlVarsReply(LLSD& reply)
    {
        if (!reply.isMap() || !reply.has("vars") || !reply["vars"].isArray())
        {
            return;
        }
        LLSD clean_vars = LLSD::emptyArray();
        for (const auto& entry : llsd::inArray(reply["vars"]))
        {
            if (entry.isMap() && entry.has("name"))
            {
                if (PrismMCPBridge::isSensitiveControlKey(entry["name"].asString()))
                {
                    continue;
                }
            }
            clean_vars.append(entry);
        }
        reply["vars"] = clean_vars;
    }

#if LL_WINDOWS
    std::string queryCurrentProcessUserSid()
    {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        {
            return std::string();
        }

        DWORD needed = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
        if (needed == 0)
        {
            CloseHandle(token);
            return std::string();
        }

        std::vector<U8> buffer(needed);
        if (!GetTokenInformation(token, TokenUser, buffer.data(), needed, &needed))
        {
            CloseHandle(token);
            return std::string();
        }

        TOKEN_USER* token_user = reinterpret_cast<TOKEN_USER*>(buffer.data());
        LPSTR sid_str = nullptr;
        std::string result;
        if (ConvertSidToStringSidA(token_user->User.Sid, &sid_str) && sid_str != nullptr)
        {
            result = sid_str;
            LocalFree(sid_str);
        }
        CloseHandle(token);
        return result;
    }
#endif
} // namespace

PrismMCPBridge& PrismMCPBridge::instance()
{
    static PrismMCPBridge sInstance;
    return sInstance;
}

PrismMCPBridge::~PrismMCPBridge()
{
    shutdown();
}

bool PrismMCPBridge::isSensitiveControlKey(const std::string& key)
{
    const std::string lower = toLowerAscii(key);
    if (lower == "prismmcpenabled" || lower == "mfa")
    {
        return true;
    }
    return containsAnySubstring(lower, {
        "password",
        "passwd",
        "passphrase",
        "token",
        "secret",
        "cookie",
        "_mfa",
        "mfa_",
        "totp",
        "oauth",
        "auth",
        "openid",
        "apikey",
        "api_key",
        "privatekey",
        "private_key",
        "credential",
        "sessionid",
        "userlogininfo"
    });
}

bool PrismMCPBridge::validateRequestSecurity(
    const std::string& api,
    const std::string& method,
    const LLSD& params,
    std::string& error_out)
{
    const std::string api_lower = toLowerAscii(api);
    const std::string method_lower = toLowerAscii(method);

    // 1. Permanent credential & login surface block
    if (api_lower == "llpanellogin")
    {
        error_out = "Security policy: LLPanelLogin operations are permanently blocked over MCP.";
        return false;
    }

    // 2. Pre-validate upstream listeners that call LL_ERRS on invalid enum/callback strings
    if (api_lower == "ui" && method_lower == "call")
    {
        const std::string fn = params.isMap() ? params["function"].asString() : std::string();
        if (fn.empty() || LLUICtrl::CommitCallbackRegistry::getValue(fn) == nullptr)
        {
            error_out = "UI.call: unregistered XUI commit callback function '" + fn + "'.";
            return false;
        }
    }
    if (api_lower == "llviewerwindow" && method_lower == "savesnapshot")
    {
        if (params.isMap() && params.has("type"))
        {
            const std::string t = params["type"].asString();
            if (t != "COLOR" && t != "DEPTH")
            {
                error_out = "LLViewerWindow.saveSnapshot: 'type' must be uppercase \"COLOR\" or \"DEPTH\".";
                return false;
            }
        }
    }

    // 3. Permanent sensitive settings & self-escalation block
    if (api_lower == "llviewercontrol")
    {
        if (params.isMap() && params.has("key"))
        {
            const std::string key = params["key"].asString();
            if (isSensitiveControlKey(key))
            {
                error_out = "Security policy: access to sensitive or MCP-opt-in control '" + key + "' is blocked.";
                return false;
            }
        }
    }

    // 3. Permanent L$ currency / purchase confirmation bypass block
    if (api_lower == "llfloaterreg" || api_lower == "ui" || api_lower == "llwindow" || api_lower == "llcommanddispatcher" || api_lower == "llurldispatcher")
    {
        std::string combined;
        if (params.isMap())
        {
            for (const auto& kv : llsd::inMap(params))
            {
                if (kv.second.isString())
                {
                    combined += ' ';
                    combined += toLowerAscii(kv.second.asString());
                }
            }
        }
        if (containsAnySubstring(combined, {
                "floater_pay", "pay_resident", "pay_object",
                "buy_currency", "buy_land", "buy_object", "buy_contents",
                "floater_buy", "confirm_money", "linden_dollar"
            }))
        {
            error_out = "Security policy: L$ financial and purchase UI actions are permanently blocked over MCP.";
            return false;
        }
    }

    // 4. Active RLVa behavioral restriction enforcement
    if (RlvHandler::isEnabled())
    {
        if (api_lower == "llviewercontrol" &&
            (method_lower == "set" || method_lower == "set_notation" || method_lower == "toggle"))
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_SETDEBUG))
            {
                error_out = "RLVa restriction active (@setdebug): modifying viewer debug settings is blocked.";
                return false;
            }
        }

        if (api_lower == "llchatbar")
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_SENDCHAT))
            {
                error_out = "RLVa restriction active (@sendchat): sending chat via MCP is blocked.";
                return false;
            }
        }

        if (api_lower == "groupchat" && method_lower == "sendgroupim")
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_SENDIM))
            {
                error_out = "RLVa restriction active (@sendim): sending group IMs via MCP is blocked.";
                return false;
            }
        }

        if ((api_lower == "llagent" && method_lower == "requestteleport") ||
            api_lower == "llteleporthandler" ||
            (api_lower == "llurldispatcher" && params.isMap() && toLowerAscii(params["url"].asString()).find("teleport") != std::string::npos))
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_TPLOC) || gRlvHandler.hasBehaviour(RLV_BHVR_TPLM))
            {
                error_out = "RLVa restriction active (@tploc/@tplm): teleporting via MCP is blocked.";
                return false;
            }
        }

        if (api_lower == "llagent" && method_lower == "requeststand")
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_UNSIT))
            {
                error_out = "RLVa restriction active (@unsit): standing up via MCP is blocked.";
                return false;
            }
        }

        if (api_lower == "llagent" && method_lower == "requestsit")
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_SIT))
            {
                error_out = "RLVa restriction active (@sit): sitting via MCP is blocked.";
                return false;
            }
        }

        if (api_lower == "llagent" && method_lower == "getposition")
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_SHOWLOC))
            {
                error_out = "RLVa restriction active (@showloc): location queries via MCP are blocked.";
                return false;
            }
        }

        if (api_lower == "llagent" && method_lower == "getnearbyavatarslist")
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_SHOWNAMES) || gRlvHandler.hasBehaviour(RLV_BHVR_SHOWNEARBY))
            {
                error_out = "RLVa restriction active (@shownames/@shownearby): nearby avatar queries are blocked.";
                return false;
            }
        }

        if (api_lower == "llinventory")
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_SHOWINV))
            {
                error_out = "RLVa restriction active (@showinv): inventory access via MCP is blocked.";
                return false;
            }
        }

        if (api_lower == "prismcamera" && method_lower == "setpose")
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_SETCAM))
            {
                error_out = "RLVa restriction active (@setcam): camera override via MCP is blocked.";
                return false;
            }
        }

        if (api_lower == "prismlsl")
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_VIEWSCRIPT) ||
                ((method_lower == "saveandcompilescript" || method_lower == "createscript" ||
                  method_lower == "setscriptrunning" || method_lower == "resetscript") &&
                 gRlvHandler.hasBehaviour(RLV_BHVR_EDIT)))
            {
                error_out = "RLVa restriction active (@viewscript/@edit): LSL script operations via MCP are blocked.";
                return false;
            }
        }

        if (api_lower == "prismchat")
        {
            if (method_lower == "sendchat")
            {
                const S32 ch = (params.isMap() && params.has("channel")) ? params["channel"].asInteger() : 0;
                if (ch == 0 && gRlvHandler.hasBehaviour(RLV_BHVR_SENDCHAT))
                {
                    error_out = "RLVa restriction active (@sendchat): sending nearby chat via MCP is blocked.";
                    return false;
                }
                if (ch != 0 && !RlvActions::canSendChannel(ch))
                {
                    error_out = "RLVa restriction active (@sendchannel): sending chat on channel " + std::to_string(ch) + " via MCP is blocked.";
                    return false;
                }
            }
            else if (method_lower == "getchathistory" && gRlvHandler.hasBehaviour(RLV_BHVR_RECVCHAT))
            {
                error_out = "RLVa restriction active (@recvchat): reading nearby chat history via MCP is blocked.";
                return false;
            }
            else if ((method_lower == "sendim" || method_lower == "startim" || method_lower == "sendtypingstate") &&
                     gRlvHandler.hasBehaviour(RLV_BHVR_SENDIM) && !gRlvHandler.hasException(RLV_BHVR_SENDIM))
            {
                error_out = "RLVa restriction active (@sendim): sending instant messages via MCP is blocked.";
                return false;
            }
            else if ((method_lower == "getimhistory" || method_lower == "listimsessions") &&
                     gRlvHandler.hasBehaviour(RLV_BHVR_RECVIM) && !gRlvHandler.hasException(RLV_BHVR_RECVIM))
            {
                error_out = "RLVa restriction active (@recvim): reading instant message history via MCP is blocked.";
                return false;
            }
        }

        if (api_lower == "prismsocial")
        {
            if (method_lower == "offerteleport" && gRlvHandler.hasBehaviour(RLV_BHVR_TPLURE) && !gRlvHandler.hasException(RLV_BHVR_TPLURE))
            {
                error_out = "RLVa restriction active (@tplure): offering teleports via MCP is blocked.";
                return false;
            }
            if (method_lower == "requestteleport" && gRlvHandler.hasBehaviour(RLV_BHVR_TPREQUEST) && !gRlvHandler.hasException(RLV_BHVR_TPREQUEST))
            {
                error_out = "RLVa restriction active (@tprequest): requesting teleports via MCP is blocked.";
                return false;
            }
        }

        if (api_lower == "prismgroups" && method_lower == "setactivegroup")
        {
            if (!RlvActions::canChangeActiveGroup())
            {
                error_out = "RLVa restriction active (@setgroup): changing the active group via MCP is blocked.";
                return false;
            }
        }

        if (api_lower == "prismworld")
        {
            if ((method_lower == "createprim" || method_lower == "rezfrominventory") &&
                (gRlvHandler.hasBehaviour(RLV_BHVR_REZ) || gRlvHandler.hasBehaviour(RLV_BHVR_INTERACT)))
            {
                error_out = "RLVa restriction active (@rez/@interact): rezzing or creating prims via MCP is blocked.";
                return false;
            }
            if (method_lower != "createprim" && method_lower != "rezfrominventory" &&
                (gRlvHandler.hasBehaviour(RLV_BHVR_EDIT) || gRlvHandler.hasBehaviour(RLV_BHVR_INTERACT)))
            {
                error_out = "RLVa restriction active (@edit/@interact): editing or derezzing objects via MCP is blocked.";
                return false;
            }
        }

        if (api_lower == "prisminventory")
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_SHOWINV))
            {
                error_out = "RLVa restriction active (@showinv): inventory operations via MCP are blocked.";
                return false;
            }
            if (method_lower == "readnotecard" && gRlvHandler.hasBehaviour(RLV_BHVR_VIEWNOTE))
            {
                error_out = "RLVa restriction active (@viewnote): reading notecards via MCP is blocked.";
                return false;
            }
            if (method_lower == "giveinventory" && !RlvActions::canGiveInventory())
            {
                error_out = "RLVa restriction active (@share): giving inventory items via MCP is blocked.";
                return false;
            }
        }

        if (api_lower == "prismnav" && method_lower == "locatefriendonmap")
        {
            if (gRlvHandler.hasBehaviour(RLV_BHVR_SHOWWORLDMAP) || gRlvHandler.hasBehaviour(RLV_BHVR_SHOWLOC))
            {
                error_out = "RLVa restriction active (@showworldmap/@showloc): locating friends on map via MCP is blocked.";
                return false;
            }
        }
    }

    return true;
}

void PrismMCPBridge::init()
{
    if (mInitialized)
    {
        return;
    }
    mInitialized = true;

    // Ensure custom Prism LLEventAPI listeners are registered without risking startup termination.
    try
    {
        PrismMCPListeners::initListeners();
    }
    catch (const std::exception& ex)
    {
        LL_WARNS("PrismMCP") << "Exception registering Prism MCP listeners: " << ex.what() << LL_ENDL;
    }

#if LL_WINDOWS
    mUserSid = queryCurrentProcessUserSid();
    if (!mUserSid.empty())
    {
        mPipeName = "\\\\.\\pipe\\PrismMCP_" + mUserSid;
    }
    else
    {
        mPipeName = "\\\\.\\pipe\\PrismMCP_LocalUser";
    }

    LLControlVariable* ctrl = gSavedSettings.getControl("PrismMCPEnabled").get();
    if (ctrl)
    {
        mSettingConnection = ctrl->getSignal()->connect(
            [this](LLControlVariable*, const LLSD& new_val, const LLSD&)
            {
                if (new_val.asBoolean())
                {
                    startServer();
                }
                else
                {
                    stopServer();
                }
            });

        if (ctrl->get().asBoolean())
        {
            startServer();
        }
    }
#endif
}

void PrismMCPBridge::shutdown()
{
    mSettingConnection.disconnect();
    mMainloopTickConnection.disconnect();
    stopServer();
    mPendingAsync.clear();
    PrismMCPListeners::shutdownListeners();
    mInitialized = false;
}

void PrismMCPBridge::markReplyAsync(const std::string& reply_pump_name, F64 timeout_seconds)
{
    if (reply_pump_name.empty())
    {
        return;
    }
    PrismMCPBridge& self = instance();
    auto it = self.mPendingAsync.find(reply_pump_name);
    if (it != self.mPendingAsync.end() && it->second)
    {
        it->second->mMarkedAsync = true;
        it->second->mTimeoutDuration = timeout_seconds;
        it->second->mDeadlineSeconds = LLTimer::getTotalSeconds() + timeout_seconds;
    }
}

void PrismMCPBridge::startServer()
{
#if LL_WINDOWS
    if (mRunning.load(std::memory_order_acquire))
    {
        return;
    }

    if (LLAppViewer::instance() && LLAppViewer::instance()->isSecondInstance())
    {
        LL_INFOS("PrismMCP") << "Secondary Prism instance detected; skipping single-instance MCP Named Pipe bind." << LL_ENDL;
        return;
    }

    stopServer();

    mStopRequested.store(false, std::memory_order_release);
    mStopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    mWriteWakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!mStopEvent || !mWriteWakeEvent)
    {
        if (mStopEvent) { CloseHandle(static_cast<HANDLE>(mStopEvent)); mStopEvent = nullptr; }
        if (mWriteWakeEvent) { CloseHandle(static_cast<HANDLE>(mWriteWakeEvent)); mWriteWakeEvent = nullptr; }
        LL_WARNS("PrismMCP") << "Failed to allocate Win32 synchronization events for MCP bridge." << LL_ENDL;
        return;
    }

    mRunning.store(true, std::memory_order_release);
    mWorkerThread = std::thread(&PrismMCPBridge::pipeWorkerLoop, this);
#endif
}

void PrismMCPBridge::stopServer()
{
#if LL_WINDOWS
    mStopRequested.store(true, std::memory_order_release);
    if (mStopEvent)
    {
        SetEvent(static_cast<HANDLE>(mStopEvent));
    }
    if (mWorkerThread.joinable())
    {
        mWorkerThread.join();
    }
    if (mStopEvent)
    {
        CloseHandle(static_cast<HANDLE>(mStopEvent));
        mStopEvent = nullptr;
    }
    if (mWriteWakeEvent)
    {
        CloseHandle(static_cast<HANDLE>(mWriteWakeEvent));
        mWriteWakeEvent = nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(mWriteMutex);
        mOutboundLines.clear();
    }
    mClientConnected.store(false, std::memory_order_release);
    mRunning.store(false, std::memory_order_release);
#endif
}

void PrismMCPBridge::enqueuePipeLine(uint64_t session_epoch, std::string json_line)
{
#if LL_WINDOWS
    if (mSessionEpoch.load(std::memory_order_acquire) != session_epoch)
    {
        return;
    }
    if (json_line.empty() || json_line.back() != '\n')
    {
        json_line.push_back('\n');
    }
    {
        std::lock_guard<std::mutex> lock(mWriteMutex);
        mOutboundLines.push_back(std::move(json_line));
    }
    if (mWriteWakeEvent)
    {
        SetEvent(static_cast<HANDLE>(mWriteWakeEvent));
    }
#endif
}

void PrismMCPBridge::pruneTimedOutAsyncReplies()
{
    if (mPendingAsync.empty())
    {
        mMainloopTickConnection.disconnect();
        return;
    }

    const F64 now = LLTimer::getTotalSeconds();
    for (auto it = mPendingAsync.begin(); it != mPendingAsync.end(); )
    {
        const auto& slot = it->second;
        if (!slot || slot->mCompleted)
        {
            it = mPendingAsync.erase(it);
            continue;
        }
        if (now >= slot->mDeadlineSeconds)
        {
            slot->mCompleted = true;
            boost::json::object env;
            boost::system::error_code ec;
            env["id"] = boost::json::parse(slot->mReqIdJson, ec);
            env["ok"] = false;
            env["error"] = "Async viewer operation timed out after " + std::to_string(static_cast<int>(slot->mTimeoutDuration)) + "s.";
            enqueuePipeLine(slot->mSessionEpoch, boost::json::serialize(env));
            it = mPendingAsync.erase(it);
            continue;
        }
        ++it;
    }

    if (mPendingAsync.empty())
    {
        mMainloopTickConnection.disconnect();
    }
}

void PrismMCPBridge::pipeWorkerLoop()
{
#if LL_WINDOWS
    PSECURITY_DESCRIPTOR pSD = nullptr;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = FALSE;

    if (!mUserSid.empty())
    {
        const std::string sddl = "D:P(A;;GA;;;" + mUserSid + ")";
        if (ConvertStringSecurityDescriptorToSecurityDescriptorA(sddl.c_str(), SDDL_REVISION_1, &pSD, nullptr))
        {
            sa.lpSecurityDescriptor = pSD;
        }
    }

    HANDLE hPipe = CreateNamedPipeA(
        mPipeName.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1,
        256 * 1024,
        256 * 1024,
        0,
        sa.lpSecurityDescriptor ? &sa : nullptr);

    if (pSD)
    {
        LocalFree(pSD);
        pSD = nullptr;
    }

    if (hPipe == INVALID_HANDLE_VALUE)
    {
        const DWORD err = GetLastError();
        if (err == ERROR_ACCESS_DENIED)
        {
            LL_INFOS("PrismMCP") << "Primary Prism MCP pipe already owned by another local Prism instance; skipping." << LL_ENDL;
        }
        else
        {
            LL_WARNS("PrismMCP") << "CreateNamedPipe failed on " << mPipeName << " (Win32 error " << err << ")" << LL_ENDL;
        }
        mRunning.store(false, std::memory_order_release);
        return;
    }

    LL_INFOS("PrismMCP") << "Prism MCP Named Pipe bridge listening on " << mPipeName << LL_ENDL;

    HANDLE hConnectEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE hReadEvent    = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE hWriteEvent   = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE hStop         = static_cast<HANDLE>(mStopEvent);
    HANDLE hWriteWake    = static_cast<HANDLE>(mWriteWakeEvent);

    auto writeAllBlockingOrStop = [&](const std::string& payload) -> bool
    {
        size_t offset = 0;
        while (offset < payload.size())
        {
            ResetEvent(hWriteEvent);
            OVERLAPPED ovWrite{};
            ovWrite.hEvent = hWriteEvent;
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(payload.size() - offset, 64 * 1024));
            DWORD written = 0;
            BOOL ok = WriteFile(hPipe, payload.data() + offset, chunk, &written, &ovWrite);
            if (!ok)
            {
                const DWORD werr = GetLastError();
                if (werr != ERROR_IO_PENDING)
                {
                    return false;
                }
                HANDLE waitHandles[2] = { hStop, hWriteEvent };
                const DWORD wr = WaitForMultipleObjects(2, waitHandles, FALSE, 15000);
                if (wr != WAIT_OBJECT_0 + 1)
                {
                    CancelIoEx(hPipe, &ovWrite);
                    GetOverlappedResult(hPipe, &ovWrite, &written, TRUE);
                    return false;
                }
                if (!GetOverlappedResult(hPipe, &ovWrite, &written, FALSE))
                {
                    return false;
                }
            }
            offset += written;
        }
        return true;
    };

    while (!mStopRequested.load(std::memory_order_acquire))
    {
        ResetEvent(hConnectEvent);
        OVERLAPPED ovConn{};
        ovConn.hEvent = hConnectEvent;

        BOOL connected = ConnectNamedPipe(hPipe, &ovConn);
        if (!connected)
        {
            const DWORD cerr = GetLastError();
            if (cerr == ERROR_PIPE_CONNECTED)
            {
                connected = TRUE;
            }
            else if (cerr == ERROR_IO_PENDING)
            {
                HANDLE waitConn[2] = { hStop, hConnectEvent };
                const DWORD wr = WaitForMultipleObjects(2, waitConn, FALSE, INFINITE);
                if (wr != WAIT_OBJECT_0 + 1)
                {
                    CancelIoEx(hPipe, &ovConn);
                    DWORD dummy = 0;
                    GetOverlappedResult(hPipe, &ovConn, &dummy, TRUE);
                    break;
                }
                DWORD dummy = 0;
                connected = GetOverlappedResult(hPipe, &ovConn, &dummy, FALSE);
            }
        }

        if (!connected)
        {
            if (mStopRequested.load(std::memory_order_acquire))
            {
                break;
            }
            DisconnectNamedPipe(hPipe);
            continue;
        }

        const uint64_t epoch = mSessionEpoch.fetch_add(1, std::memory_order_acq_rel) + 1;
        {
            std::lock_guard<std::mutex> lock(mWriteMutex);
            mOutboundLines.clear();
        }
        mClientConnected.store(true, std::memory_order_release);

        std::string rxBuffer;
        rxBuffer.reserve(16384);
        std::vector<char> readChunk(65536);
        bool readPending = false;
        OVERLAPPED ovRead{};
        bool clientAlive = true;

        while (clientAlive && !mStopRequested.load(std::memory_order_acquire))
        {
            // Drain any queued outbound responses first
            std::vector<std::string> pendingWrites;
            {
                std::lock_guard<std::mutex> lock(mWriteMutex);
                if (!mOutboundLines.empty())
                {
                    pendingWrites.swap(mOutboundLines);
                }
            }
            for (const std::string& line : pendingWrites)
            {
                if (!writeAllBlockingOrStop(line))
                {
                    clientAlive = false;
                    break;
                }
            }
            if (!clientAlive)
            {
                break;
            }

            // Issue overlapped read if none in flight
            if (!readPending)
            {
                ResetEvent(hReadEvent);
                ZeroMemory(&ovRead, sizeof(ovRead));
                ovRead.hEvent = hReadEvent;
                DWORD bytesRead = 0;
                BOOL rok = ReadFile(hPipe, readChunk.data(), static_cast<DWORD>(readChunk.size()), &bytesRead, &ovRead);
                if (rok)
                {
                    if (bytesRead == 0)
                    {
                        clientAlive = false;
                        break;
                    }
                    rxBuffer.append(readChunk.data(), bytesRead);
                }
                else
                {
                    const DWORD rerr = GetLastError();
                    if (rerr == ERROR_IO_PENDING)
                    {
                        readPending = true;
                    }
                    else
                    {
                        clientAlive = false;
                        break;
                    }
                }
            }

            // Extract and dispatch any complete '\n'-delimited lines already in rxBuffer
            size_t nl = 0;
            while ((nl = rxBuffer.find('\n')) != std::string::npos)
            {
                std::string line = rxBuffer.substr(0, nl);
                if (!line.empty() && line.back() == '\r')
                {
                    line.pop_back();
                }
                rxBuffer.erase(0, nl + 1);
                if (!line.empty())
                {
                    handleClientLine(line, epoch);
                }
            }

            if (!readPending)
            {
                continue;
            }

            HANDLE waitIo[3] = { hStop, hReadEvent, hWriteWake };
            const DWORD wr = WaitForMultipleObjects(3, waitIo, FALSE, INFINITE);
            if (wr == WAIT_OBJECT_0)
            {
                clientAlive = false;
                break;
            }
            else if (wr == WAIT_OBJECT_0 + 1)
            {
                readPending = false;
                DWORD bytesRead = 0;
                if (!GetOverlappedResult(hPipe, &ovRead, &bytesRead, FALSE) || bytesRead == 0)
                {
                    clientAlive = false;
                    break;
                }
                rxBuffer.append(readChunk.data(), bytesRead);
            }
            // WAIT_OBJECT_0 + 2 (hWriteWake): loop around and drain mOutboundLines while keeping readPending active
        }

        if (readPending)
        {
            CancelIoEx(hPipe, &ovRead);
            DWORD dummy = 0;
            GetOverlappedResult(hPipe, &ovRead, &dummy, TRUE);
        }

        mClientConnected.store(false, std::memory_order_release);
        mSessionEpoch.fetch_add(1, std::memory_order_acq_rel);
        DisconnectNamedPipe(hPipe);
    }

    if (hConnectEvent) CloseHandle(hConnectEvent);
    if (hReadEvent)    CloseHandle(hReadEvent);
    if (hWriteEvent)   CloseHandle(hWriteEvent);
    CloseHandle(hPipe);
#endif
}

void PrismMCPBridge::handleClientLine(const std::string& line, uint64_t session_epoch)
{
    boost::system::error_code ec;
    boost::json::value parsed = boost::json::parse(line, ec);
    if (ec || !parsed.is_object())
    {
        boost::json::object err;
        err["id"] = nullptr;
        err["ok"] = false;
        err["error"] = "Invalid JSON payload received by PrismMCPBridge.";
        enqueuePipeLine(session_epoch, boost::json::serialize(err));
        return;
    }

    const boost::json::object& reqObj = parsed.as_object();
    const boost::json::value reqId = reqObj.contains("id") ? reqObj.at("id") : boost::json::value(nullptr);
    const std::string reqIdJson = boost::json::serialize(reqId);
    const std::string op = reqObj.contains("op") && reqObj.at("op").is_string()
        ? std::string(reqObj.at("op").as_string())
        : std::string("call");

    LL::WorkQueue::ptr_t mainQueue = LL::WorkQueue::getInstance("mainloop");
    if (!mainQueue)
    {
        boost::json::object err;
        err["id"] = reqId;
        err["ok"] = false;
        err["error"] = "Prism mainloop work queue is not yet initialized.";
        enqueuePipeLine(session_epoch, boost::json::serialize(err));
        return;
    }

    if (op == "hello" || op == "status")
    {
        const bool is_hello = (op == "hello");
        mainQueue->post([this, session_epoch, reqIdJson, is_hello]()
        {
            if (is_hello && gSavedSettings.getBOOL("PrismMCPShowConnectToast") && LLStartUp::getStartupState() >= STATE_STARTED)
            {
                LLNotificationsUtil::add("SystemMessageTip", LLSD().with("MESSAGE", "Prism MCP client connected."));
            }

            boost::system::error_code id_ec;
            boost::json::object env;
            env["id"] = boost::json::parse(reqIdJson, id_ec);
            env["ok"] = true;

            boost::json::object result;
            result["viewer"] = LLVersionInfo::instance().getChannel();
            result["version"] = LLVersionInfo::instance().getVersion();
            result["startup_state"] = LLStartUp::getStartupStateString();
            result["logged_in"] = (LLStartUp::getStartupState() >= STATE_STARTED);
            result["grid"] = LLGridManager::getInstance()->getGridLabel();
            result["rlva_enabled"] = RlvHandler::isEnabled();
#if LL_WINDOWS
            result["pid"] = static_cast<std::uint64_t>(GetCurrentProcessId());
#endif
            if (gAgent.getRegion() && (!RlvHandler::isEnabled() || !gRlvHandler.hasBehaviour(RLV_BHVR_SHOWLOC)))
            {
                result["region"] = gAgent.getRegion()->getName();
            }
            env["result"] = std::move(result);
            enqueuePipeLine(session_epoch, boost::json::serialize(env));
        });
        return;
    }

    if (op == "list_apis")
    {
        mainQueue->post([this, session_epoch, reqIdJson]()
        {
            LLSD apis = LLSD::emptyMap();
            std::set<std::string> seen;

            for (auto& ea : LLEventAPI::instance_snapshot())
            {
                const std::string name = ea.getName();
                if (toLowerAscii(name) == "llpanellogin")
                {
                    continue;
                }
                seen.insert(name);
                LLSD entry;
                entry["desc"] = ea.getDesc();
                entry["key"] = ea.getDispatchKey();
                LLSD ops = LLSD::emptyArray();
                for (const auto& namedesc : ea)
                {
                    ops.append(ea.getMetadata(namedesc.first));
                }
                entry["ops"] = ops;
                apis[name] = entry;
            }

            for (const auto& lea : LL::LazyEventAPIBase::instance_snapshot())
            {
                const std::string name = lea.getName();
                if (seen.find(name) != seen.end() || toLowerAscii(name) == "llpanellogin")
                {
                    continue;
                }
                LLSD entry;
                entry["desc"] = lea.getDesc();
                entry["key"] = lea.getDispatchKey();
                LLSD ops = LLSD::emptyArray();
                for (const auto& namedesc : lea)
                {
                    ops.append(lea.getMetadata(namedesc.first));
                }
                entry["ops"] = ops;
                apis[name] = entry;
            }

            boost::system::error_code id_ec;
            boost::json::object env;
            env["id"] = boost::json::parse(reqIdJson, id_ec);
            env["ok"] = true;
            env["result"] = safeLlsdToJson(apis);
            enqueuePipeLine(session_epoch, boost::json::serialize(env));
        });
        return;
    }

    // Standard LLEventAPI invocation: {"id", "op": "call", "api", "method", "params"}
    const std::string api = reqObj.contains("api") && reqObj.at("api").is_string()
        ? std::string(reqObj.at("api").as_string())
        : std::string();
    const std::string method = reqObj.contains("method") && reqObj.at("method").is_string()
        ? std::string(reqObj.at("method").as_string())
        : std::string();
    const boost::json::value paramsVal = reqObj.contains("params")
        ? reqObj.at("params")
        : boost::json::value(boost::json::object_kind);
    const std::string paramsJson = boost::json::serialize(paramsVal);

    if (api.empty() || method.empty())
    {
        boost::json::object err;
        err["id"] = reqId;
        err["ok"] = false;
        err["error"] = "Missing 'api' or 'method' in MCP bridge call.";
        enqueuePipeLine(session_epoch, boost::json::serialize(err));
        return;
    }

    mainQueue->post([this, session_epoch, reqIdJson, api, method, paramsJson]()
    {
        boost::system::error_code pec;
        const boost::json::value pval = boost::json::parse(paramsJson, pec);
        LLSD params = (!pec && pval.is_object()) ? LlsdFromJson(pval) : LLSD::emptyMap();

        auto sendError = [this, session_epoch, &reqIdJson](const std::string& msg)
        {
            boost::system::error_code id_ec;
            boost::json::object env;
            env["id"] = boost::json::parse(reqIdJson, id_ec);
            env["ok"] = false;
            env["error"] = msg;
            enqueuePipeLine(session_epoch, boost::json::serialize(env));
        };

        std::string secError;
        if (!validateRequestSecurity(api, method, params, secError))
        {
            sendError(secError);
            return;
        }

        if (toLowerAscii(api) == "llviewercontrol" && params.isMap() && params.has("group"))
        {
            const std::string grp_lower = toLowerAscii(params["group"].asString());
            if (grp_lower == "savedsettings")
            {
                params["group"] = "Global";
            }
            else if (grp_lower == "warningsettings")
            {
                params["group"] = "Warnings";
            }
        }

        std::string resolved_api = api;
        if (toLowerAscii(resolved_api) == "llchatbar")
        {
            resolved_api = "PrismChat";
        }

        // Obtain the target pump first (triggers LazyEventAPI construction if registered lazily).
        LLEventPump& targetPump = LLEventPumps::instance().obtain(resolved_api);
        auto apiPtr = LLEventAPI::getInstance(resolved_api);
        if (!apiPtr)
        {
            sendError("Unknown viewer LLEventAPI '" + resolved_api + "'.");
            return;
        }

        const LLSD opMeta = apiPtr->getMetadata(method);
        if (opMeta.isUndefined())
        {
            sendError("Unknown operation '" + method + "' on LLEventAPI '" + resolved_api + "'.");
            return;
        }

        auto slot = std::make_shared<PendingAsyncSlot>();
        slot->mSessionEpoch = session_epoch;
        slot->mReqIdJson = reqIdJson;
        slot->mReplyPump = std::make_unique<LLEventStream>("prism_mcp.reply", true);
        slot->mPumpName = slot->mReplyPump->getName();
        slot->mDeadlineSeconds = LLTimer::getTotalSeconds() + 60.0;

        mPendingAsync[slot->mPumpName] = slot;

        const std::string apiCopy = api;
        const std::string methodCopy = method;
        slot->mReplyPump->listen("prism_mcp", [this, weakSlot = std::weak_ptr<PendingAsyncSlot>(slot), apiCopy, methodCopy](const LLSD& replyData) -> bool
        {
            auto locked = weakSlot.lock();
            if (!locked || locked->mCompleted)
            {
                return false;
            }
            locked->mCompleted = true;

            LLSD cleaned = replyData;
            if (toLowerAscii(apiCopy) == "llviewercontrol" && toLowerAscii(methodCopy) == "vars")
            {
                scrubControlVarsReply(cleaned);
            }

            boost::system::error_code id_ec;
            boost::json::object env;
            env["id"] = boost::json::parse(locked->mReqIdJson, id_ec);
            if (cleaned.isMap() && cleaned.has("error") && !cleaned["error"].asString().empty())
            {
                env["ok"] = false;
                env["error"] = cleaned["error"].asString();
                env["result"] = safeLlsdToJson(cleaned);
            }
            else
            {
                env["ok"] = true;
                env["result"] = safeLlsdToJson(cleaned);
            }
            enqueuePipeLine(locked->mSessionEpoch, boost::json::serialize(env));
            mPendingAsync.erase(locked->mPumpName);
            if (mPendingAsync.empty())
            {
                mMainloopTickConnection.disconnect();
            }
            return false;
        });

        const std::string dispatchKey = apiPtr->getDispatchKey();
        params[dispatchKey] = method;
        params["reply"] = slot->mPumpName;

        try
        {
            targetPump.post(params);
        }
        catch (const std::exception& ex)
        {
            slot->mCompleted = true;
            mPendingAsync.erase(slot->mPumpName);
            sendError(std::string("LLEventAPI dispatch exception: ") + ex.what());
            return;
        }
        catch (...)
        {
            slot->mCompleted = true;
            mPendingAsync.erase(slot->mPumpName);
            sendError("Unhandled exception while invoking " + api + "." + method);
            return;
        }

        if (slot->mCompleted)
        {
            // Synchronous LLEventAPI::Response already fired and cleaned up the slot.
            return;
        }

        if (slot->mMarkedAsync)
        {
            // Async handler claimed `slot->mPumpName`; arm timeout watchdog on mainloop if not already connected.
            if (!mMainloopTickConnection.connected())
            {
                mMainloopTickConnection = LLEventPumps::instance().obtain("mainloop").listen(
                    "PrismMCPBridgeTimeout",
                    [this](const LLSD&) -> bool
                    {
                        pruneTimedOutAsyncReplies();
                        return false;
                    });
            }
            return;
        }

        // Fire-and-forget void LLEventAPI operation completed synchronously without posting to "reply".
        slot->mCompleted = true;
        mPendingAsync.erase(slot->mPumpName);
        boost::system::error_code id_ec;
        boost::json::object env;
        env["id"] = boost::json::parse(reqIdJson, id_ec);
        env["ok"] = true;
        boost::json::object ack;
        ack["ok"] = true;
        ack["api"] = api;
        ack["op"] = method;
        env["result"] = std::move(ack);
        enqueuePipeLine(session_epoch, boost::json::serialize(env));
    });
}
