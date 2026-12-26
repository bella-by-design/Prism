#pragma once

#include "llsd.h"
#include <boost/json.hpp>
#include <string>

class LLChat;

namespace PrismMCPListeners
{
    void initListeners();
    void shutdownListeners();

    // Invoked by dump_shader_profile_report() in llviewerdisplay.cpp at the end of a profiled frame.
    void notifyShaderProfileReport(const boost::json::value& stats, const std::string& report_path);

    // Invoked by NearbyChatHandler when a script debug, owner-say, or object chat message arrives.
    void recordChatOutput(const LLChat& chat_msg);
}
