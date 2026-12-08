#ifndef LOA_CHAT_TEXT_HANDLERS_H
#define LOA_CHAT_TEXT_HANDLERS_H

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
}

#endif
