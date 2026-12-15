#ifndef LOA_CHAT_TEXT_HANDLERS_H
#define LOA_CHAT_TEXT_HANDLERS_H

#include <cstdint>
#include <string>
#include <vector>

class Group;
class Player;

// Opt-in handlers for validated, non-addon say and party text. Matchers must
// have no side effects: a match consumes the message only after moderation.
namespace ChatTextHandlers
{
using Handler = void (*)(Player*);
using Matcher = Handler (*)(Player*, std::string const&);

inline std::vector<Matcher>& Matchers()
{
    static std::vector<Matcher> matchers;
    return matchers;
}

// Register during script loading, before the realm starts accepting sessions.
inline void Register(Matcher matcher)
{
    Matchers().push_back(matcher);
}

inline Handler Find(Player* sender, std::string const& message)
{
    for (Matcher matcher : Matchers())
        if (Handler handler = matcher(sender, message))
            return handler;
    return nullptr;
}

// A route-specific counterpart for player whispers and party chat. Exactly
// one destination is supplied; matching itself must not enqueue any work.
namespace Directed
{
using Handler = void (*)(Player*, Player*, Group*, std::string const&);
using Matcher = Handler (*)(Player*, Player*, Group*, std::string const&);

inline std::vector<Matcher>& Matchers()
{
    static std::vector<Matcher> matchers;
    return matchers;
}

inline void Register(Matcher matcher)
{
    Matchers().push_back(matcher);
}

inline Handler Find(Player* sender, Player* receiver, Group* group, std::string const& message)
{
    for (Matcher matcher : Matchers())
        if (Handler handler = matcher(sender, receiver, group, message))
            return handler;
    return nullptr;
}
}

// Conversation claims: a module may claim a player's chat line to a bot as
// conversation, so the bot's command parser leaves it alone and the bot sends
// no canned chat reply to it. The line is still delivered as usual. Claims must
// be pure, cheap and thread-safe: they run on the thread that hands the line to
// the bot, which is a map thread for some chat.
namespace Conversation
{
using Claim = bool (*)(Player* speaker, Player* bot, uint32_t type, std::string const& text);

inline std::vector<Claim>& Claims()
{
    static std::vector<Claim> claims;
    return claims;
}

// Register during script loading, before the realm starts accepting sessions.
inline void Register(Claim claim)
{
    Claims().push_back(claim);
}

inline bool Claimed(Player* speaker, Player* bot, uint32_t type, std::string const& text)
{
    for (Claim claim : Claims())
        if (claim(speaker, bot, type, text))
            return true;
    return false;
}
}
}

#endif
