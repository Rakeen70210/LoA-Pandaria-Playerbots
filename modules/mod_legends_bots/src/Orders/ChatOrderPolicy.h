#ifndef LOA_LEGENDS_CHAT_ORDER_POLICY_H
#define LOA_LEGENDS_CHAT_ORDER_POLICY_H

#include <string_view>

namespace LegendsBots::Orders
{
enum class Intent { None, Follow, Stay, Attack, Cancel };

constexpr Intent Parse(std::string_view text, std::string_view prefix, std::string_view separator)
{
    // Leave compound commands and reply-channel overrides to the legacy parser.
    if ((!separator.empty() && text.find(separator) != std::string_view::npos) ||
        text.substr(0, prefix.size()) != prefix)
        return Intent::None;
    text.remove_prefix(prefix.size());
    if (text == "follow me")
        return Intent::Follow;
    if (text == "stay here")
        return Intent::Stay;
    if (text == "attack my target")
        return Intent::Attack;
    if (text == "cancel")
        return Intent::Cancel;
    return Intent::None;
}
}

#endif
