#pragma once
// The open group conversation (GroupConversation.cpp). Moved out of launcher/main.cpp unchanged
// (docs/engine/modularization_plan.md, Part C section 13, batch L7).
#include <cstdint>
#include "LauncherShared.hpp"
#include "okay/Platform/Friends.hpp"
#include "okay/Platform/Messages.hpp"
#include <map>
#include <set>
#include <string>
#include <vector>

namespace okl {

// The open group conversation (header + members menu + multi-sender thread + composer), drawn inside DrawChatWindow.
void DrawGroupConversation(   // dup-allow: a declaration repeats its definition's signature
    okay::Messages& dm,
    const std::vector<okay::Messages::GroupConvo>& groups,
    const std::vector<okay::Messages::GroupMessage>& glog,
    const std::map<std::int64_t, std::map<std::string,std::int64_t>>& greacts,
    const std::map<std::int64_t, std::set<std::string>>& gmyreacts,
    const std::map<std::string, const okay::Friend*>& fById,
    char* gInput, std::int64_t& gEditId, std::int64_t& gReplyTo,
    std::string& gReplyName, std::string& gReplySnippet,
    std::map<std::int64_t,std::int64_t>& gSeenId,
    const std::string& myName);
} // namespace okl
