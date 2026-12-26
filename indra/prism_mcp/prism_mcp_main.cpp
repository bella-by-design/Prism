#include <windows.h>
#include <sddl.h>
#include <fcntl.h>
#include <io.h>

#include <boost/json/src.hpp>

#include "prism_mcp_catalog.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
    std::string resolveCurrentUserPipeName()
    {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        {
            return "\\\\.\\pipe\\PrismMCP_LocalUser";
        }

        DWORD needed = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
        if (needed == 0)
        {
            CloseHandle(token);
            return "\\\\.\\pipe\\PrismMCP_LocalUser";
        }

        std::vector<unsigned char> buf(needed);
        if (!GetTokenInformation(token, TokenUser, buf.data(), needed, &needed))
        {
            CloseHandle(token);
            return "\\\\.\\pipe\\PrismMCP_LocalUser";
        }

        TOKEN_USER* tu = reinterpret_cast<TOKEN_USER*>(buf.data());
        LPSTR sid_str = nullptr;
        std::string pipe_name = "\\\\.\\pipe\\PrismMCP_LocalUser";
        if (ConvertSidToStringSidA(tu->User.Sid, &sid_str) && sid_str != nullptr)
        {
            pipe_name = std::string("\\\\.\\pipe\\PrismMCP_") + sid_str;
            LocalFree(sid_str);
        }
        CloseHandle(token);
        return pipe_name;
    }

    class ViewerPipeClient
    {
    public:
        ViewerPipeClient()
            : mPipeName(resolveCurrentUserPipeName())
        {
        }

        ~ViewerPipeClient()
        {
            disconnect();
        }

        const std::string& pipeName() const { return mPipeName; }

        void disconnect()
        {
            if (mPipe != INVALID_HANDLE_VALUE)
            {
                CloseHandle(mPipe);
                mPipe = INVALID_HANDLE_VALUE;
            }
            mRxBuffer.clear();
        }

        bool ensureConnected()
        {
            if (mPipe != INVALID_HANDLE_VALUE)
            {
                return true;
            }

            for (int attempt = 0; attempt < 2; ++attempt)
            {
                HANDLE h = CreateFileA(
                    mPipeName.c_str(),
                    GENERIC_READ | GENERIC_WRITE,
                    0,
                    nullptr,
                    OPEN_EXISTING,
                    0,
                    nullptr);
                if (h != INVALID_HANDLE_VALUE)
                {
                    mPipe = h;
                    mRxBuffer.clear();

                    // Perform initial hello handshake so viewer shows connection toast once per session.
                    boost::json::object hello;
                    hello["id"] = 0;
                    hello["op"] = "hello";
                    std::string helloReply;
                    if (!sendAndReceiveRaw(boost::json::serialize(hello), helloReply))
                    {
                        disconnect();
                        return false;
                    }
                    return true;
                }

                const DWORD err = GetLastError();
                if (err == ERROR_PIPE_BUSY)
                {
                    WaitNamedPipeA(mPipeName.c_str(), 1000);
                    continue;
                }
                break;
            }
            return false;
        }

        bool request(const boost::json::object& payload, boost::json::object& response_out, std::string& transport_error_out)
        {
            for (int attempt = 0; attempt < 2; ++attempt)
            {
                if (!ensureConnected())
                {
                    transport_error_out =
                        "Prism viewer is not connected on " + mPipeName +
                        ". Launch Prism and enable Preferences -> Prism -> MCP & Automation (or Develop -> Prism MCP Bridge, or --mcp).";
                    return false;
                }

                const uint64_t req_id = ++mNextId;
                boost::json::object msg = payload;
                msg["id"] = req_id;

                std::string raw_reply;
                if (!sendAndReceiveRaw(boost::json::serialize(msg), raw_reply))
                {
                    disconnect();
                    continue;
                }

                boost::system::error_code ec;
                boost::json::value val = boost::json::parse(raw_reply, ec);
                if (ec || !val.is_object())
                {
                    transport_error_out = "Received malformed JSON reply from PrismMCPBridge.";
                    return false;
                }

                response_out = val.as_object();
                return true;
            }

            transport_error_out =
                "Lost Named Pipe connection to Prism (" + mPipeName + "). Verify Prism is running and PrismMCPEnabled is TRUE.";
            return false;
        }

    private:
        bool sendAndReceiveRaw(std::string line, std::string& reply_line_out)
        {
            if (mPipe == INVALID_HANDLE_VALUE)
            {
                return false;
            }
            if (line.empty() || line.back() != '\n')
            {
                line.push_back('\n');
            }

            size_t offset = 0;
            while (offset < line.size())
            {
                DWORD written = 0;
                const DWORD chunk = static_cast<DWORD>(std::min<size_t>(line.size() - offset, 65536));
                if (!WriteFile(mPipe, line.data() + offset, chunk, &written, nullptr) || written == 0)
                {
                    return false;
                }
                offset += written;
            }

            char buf[32768];
            while (true)
            {
                const size_t nl = mRxBuffer.find('\n');
                if (nl != std::string::npos)
                {
                    reply_line_out = mRxBuffer.substr(0, nl);
                    if (!reply_line_out.empty() && reply_line_out.back() == '\r')
                    {
                        reply_line_out.pop_back();
                    }
                    mRxBuffer.erase(0, nl + 1);
                    return true;
                }

                DWORD bytes_read = 0;
                if (!ReadFile(mPipe, buf, sizeof(buf), &bytes_read, nullptr) || bytes_read == 0)
                {
                    return false;
                }
                mRxBuffer.append(buf, bytes_read);
            }
        }

        std::string mPipeName;
        HANDLE      mPipe{ INVALID_HANDLE_VALUE };
        std::string mRxBuffer;
        uint64_t    mNextId{ 1 };
    };

    enum class FramingMode
    {
        NDJSON,
        CONTENT_LENGTH
    };

    bool readNextStdioRpc(std::string& json_out, FramingMode& mode_out)
    {
        std::string line;
        while (std::getline(std::cin, line))
        {
            if (line.size() >= 3 &&
                static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB &&
                static_cast<unsigned char>(line[2]) == 0xBF)
            {
                line.erase(0, 3);
            }
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            if (line.empty())
            {
                continue;
            }

            // Support Content-Length framing if a client/test harness uses LSP-style headers
            const char* kPrefix = "Content-Length:";
            if (_strnicmp(line.c_str(), kPrefix, std::strlen(kPrefix)) == 0)
            {
                const size_t content_len = static_cast<size_t>(std::strtoull(line.c_str() + std::strlen(kPrefix), nullptr, 10));
                std::string hdr;
                while (std::getline(std::cin, hdr))
                {
                    if (!hdr.empty() && hdr.back() == '\r')
                    {
                        hdr.pop_back();
                    }
                    if (hdr.empty())
                    {
                        break;
                    }
                }
                if (content_len == 0 || content_len > 64 * 1024 * 1024)
                {
                    return false;
                }
                json_out.resize(content_len);
                std::cin.read(json_out.data(), static_cast<std::streamsize>(content_len));
                if (static_cast<size_t>(std::cin.gcount()) != content_len)
                {
                    return false;
                }
                mode_out = FramingMode::CONTENT_LENGTH;
                return true;
            }

            json_out = std::move(line);
            mode_out = FramingMode::NDJSON;
            return true;
        }
        return false;
    }

    void writeStdioRpc(const boost::json::object& msg, FramingMode mode)
    {
        const std::string payload = boost::json::serialize(msg);
        if (mode == FramingMode::CONTENT_LENGTH)
        {
            std::cout << "Content-Length: " << payload.size() << "\r\n\r\n" << payload << std::flush;
        }
        else
        {
            std::cout << payload << '\n' << std::flush;
        }
    }

    boost::json::object makeToolResult(const std::string& text, bool is_error)
    {
        boost::json::object textItem;
        textItem["type"] = "text";
        textItem["text"] = text;

        boost::json::array content;
        content.push_back(std::move(textItem));

        boost::json::object res;
        res["content"] = std::move(content);
        res["isError"] = is_error;
        return res;
    }
} // namespace

int main(int argc, char* argv[])
{
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);

    const auto& tools = PrismMCPCatalog::getTools();
    std::unordered_map<std::string, const PrismMCPCatalog::ToolSpec*> toolLookup;
    toolLookup.reserve(tools.size());
    for (const auto& t : tools)
    {
        toolLookup[t.tool_name] = &t;
    }

    if (argc > 1 && std::strcmp(argv[1], "--version") == 0)
    {
        std::cout << "prism-mcp 1.0.0 (" << tools.size() << " tools)\n";
        return 0;
    }

    ViewerPipeClient pipeClient;

    std::string rawReq;
    FramingMode framing = FramingMode::NDJSON;

    while (readNextStdioRpc(rawReq, framing))
    {
        boost::system::error_code ec;
        boost::json::value parsed = boost::json::parse(rawReq, ec);
        if (ec || !parsed.is_object())
        {
            boost::json::object errResp;
            errResp["jsonrpc"] = "2.0";
            errResp["id"] = nullptr;
            boost::json::object errObj;
            errObj["code"] = -32700;
            errObj["message"] = "Parse error";
            errResp["error"] = std::move(errObj);
            writeStdioRpc(errResp, framing);
            continue;
        }

        const boost::json::object& req = parsed.as_object();
        const bool hasId = req.contains("id");
        const boost::json::value reqId = hasId ? req.at("id") : boost::json::value(nullptr);
        const std::string method = (req.contains("method") && req.at("method").is_string())
            ? std::string(req.at("method").as_string())
            : std::string();

        // JSON-RPC notifications (no "id") require no response
        if (!hasId)
        {
            continue;
        }

        auto replyResult = [&](boost::json::value resultVal)
        {
            boost::json::object resp;
            resp["jsonrpc"] = "2.0";
            resp["id"] = reqId;
            resp["result"] = std::move(resultVal);
            writeStdioRpc(resp, framing);
        };

        auto replyError = [&](int code, const std::string& message)
        {
            boost::json::object resp;
            resp["jsonrpc"] = "2.0";
            resp["id"] = reqId;
            boost::json::object err;
            err["code"] = code;
            err["message"] = message;
            resp["error"] = std::move(err);
            writeStdioRpc(resp, framing);
        };

        if (method == "initialize")
        {
            std::string clientProto = "2024-11-05";
            if (req.contains("params") && req.at("params").is_object())
            {
                const auto& p = req.at("params").as_object();
                if (p.contains("protocolVersion") && p.at("protocolVersion").is_string())
                {
                    const std::string requested = std::string(p.at("protocolVersion").as_string());
                    if (requested == "2025-03-26" || requested == "2024-11-05")
                    {
                        clientProto = requested;
                    }
                }
            }

            boost::json::object serverInfo;
            serverInfo["name"] = "prism-mcp";
            serverInfo["version"] = "1.0.0";

            boost::json::object toolsCap;
            toolsCap["listChanged"] = false;

            boost::json::object capabilities;
            capabilities["tools"] = std::move(toolsCap);

            boost::json::object initRes;
            initRes["protocolVersion"] = clientProto;
            initRes["capabilities"] = std::move(capabilities);
            initRes["serverInfo"] = std::move(serverInfo);
            initRes["instructions"] =
                "Prism Viewer MCP Server. Exposes GPU shader profiling, automated A/B benchmarks, deterministic camera control, "
                "3D scene/avatar/object inspection, LSL script read/compile/debug tools, and all safe Prism LLEventAPI interfaces.";

            replyResult(std::move(initRes));
            continue;
        }

        if (method == "ping")
        {
            replyResult(boost::json::object{});
            continue;
        }

        if (method == "tools/list")
        {
            boost::json::array toolArr;
            toolArr.reserve(tools.size());
            for (const auto& t : tools)
            {
                toolArr.push_back(PrismMCPCatalog::buildToolSchemaJson(t));
            }
            boost::json::object listRes;
            listRes["tools"] = std::move(toolArr);
            replyResult(std::move(listRes));
            continue;
        }

        if (method == "resources/list")
        {
            boost::json::object res;
            res["resources"] = boost::json::array{};
            replyResult(std::move(res));
            continue;
        }

        if (method == "prompts/list")
        {
            boost::json::object res;
            res["prompts"] = boost::json::array{};
            replyResult(std::move(res));
            continue;
        }

        if (method == "tools/call")
        {
            if (!req.contains("params") || !req.at("params").is_object())
            {
                replyError(-32602, "tools/call requires a 'params' object.");
                continue;
            }
            const boost::json::object& callParams = req.at("params").as_object();
            if (!callParams.contains("name") || !callParams.at("name").is_string())
            {
                replyError(-32602, "tools/call requires string 'params.name'.");
                continue;
            }

            const std::string toolName = std::string(callParams.at("name").as_string());
            const boost::json::object args = (callParams.contains("arguments") && callParams.at("arguments").is_object())
                ? callParams.at("arguments").as_object()
                : boost::json::object{};

            auto it = toolLookup.find(toolName);
            if (it == toolLookup.end())
            {
                replyError(-32602, "Unknown Prism MCP tool: " + toolName);
                continue;
            }

            const PrismMCPCatalog::ToolSpec* spec = it->second;
            boost::json::object bridgePayload;

            if (std::strcmp(spec->method_name, "status") == 0 && std::strlen(spec->api_name) == 0)
            {
                bridgePayload["op"] = "status";
                boost::json::object bridgeResp;
                std::string transportErr;
                if (!pipeClient.request(bridgePayload, bridgeResp, transportErr))
                {
                    boost::json::object offline;
                    offline["connected"] = false;
                    offline["pipe"] = pipeClient.pipeName();
                    offline["message"] = transportErr;
                    replyResult(makeToolResult(boost::json::serialize(offline), false));
                    continue;
                }
                boost::json::object online;
                online["connected"] = true;
                online["pipe"] = pipeClient.pipeName();
                if (bridgeResp.contains("result"))
                {
                    online["viewer_status"] = bridgeResp.at("result");
                }
                replyResult(makeToolResult(boost::json::serialize(online), false));
                continue;
            }
            else if (std::strcmp(spec->method_name, "list_apis") == 0 && std::strlen(spec->api_name) == 0)
            {
                bridgePayload["op"] = "list_apis";
            }
            else if (std::strcmp(spec->method_name, "raw_call") == 0 && std::strlen(spec->api_name) == 0)
            {
                bridgePayload["op"] = "call";
                bridgePayload["api"] = (args.contains("api") && args.at("api").is_string()) ? args.at("api") : boost::json::value("");
                bridgePayload["method"] = (args.contains("method") && args.at("method").is_string()) ? args.at("method") : boost::json::value("");
                bridgePayload["params"] = (args.contains("params") && args.at("params").is_object()) ? args.at("params") : boost::json::object{};
            }
            else
            {
                bridgePayload["op"] = "call";
                bridgePayload["api"] = spec->api_name;
                bridgePayload["method"] = spec->method_name;
                bridgePayload["params"] = args;
            }

            boost::json::object bridgeResp;
            std::string transportErr;
            if (!pipeClient.request(bridgePayload, bridgeResp, transportErr))
            {
                replyResult(makeToolResult(transportErr, true));
                continue;
            }

            const bool ok = bridgeResp.contains("ok") && bridgeResp.at("ok").is_bool() && bridgeResp.at("ok").as_bool();
            if (!ok)
            {
                std::string errMsg = "Prism viewer reported an error.";
                if (bridgeResp.contains("error") && bridgeResp.at("error").is_string())
                {
                    errMsg = std::string(bridgeResp.at("error").as_string());
                }
                if (bridgeResp.contains("result") && !bridgeResp.at("result").is_null())
                {
                    errMsg += "\nDetails: " + boost::json::serialize(bridgeResp.at("result"));
                }
                replyResult(makeToolResult(errMsg, true));
                continue;
            }

            const boost::json::value resVal = bridgeResp.contains("result")
                ? bridgeResp.at("result")
                : boost::json::value(boost::json::object{});
            replyResult(makeToolResult(boost::json::serialize(resVal), false));
            continue;
        }

        replyError(-32601, "Method not found: " + method);
    }

    return 0;
}
