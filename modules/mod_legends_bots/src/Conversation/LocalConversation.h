#ifndef LOA_LEGENDS_LOCAL_CONVERSATION_H
#define LOA_LEGENDS_LOCAL_CONVERSATION_H

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <string_view>
#include <unordered_map>

namespace LegendsBots::Conversation
{
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr std::string_view Prefix = "legends talk";
constexpr std::size_t MaxPrompt = 160;
constexpr std::size_t MaxPending = 16;
constexpr std::size_t MaxCooldowns = 128;
constexpr auto Lifetime = 2s;
constexpr auto Cooldown = 5s;

enum class Topic { Greeting, Thanks, Help, Other };

inline bool Matches(std::string_view text)
{
    return text.substr(0, Prefix.size()) == Prefix &&
        (text.size() == Prefix.size() || text[Prefix.size()] == ' ');
}

inline std::optional<Topic> Parse(std::string_view text)
{
    if (!Matches(text))
        return std::nullopt;
    text.remove_prefix(Prefix.size());
    if (text.size() > MaxPrompt + 1 || std::any_of(text.begin(), text.end(), [](unsigned char ch)
        { return ch < 32 || ch > 126 || ch == '|'; }))
        return std::nullopt;
    while (!text.empty() && text.front() == ' ')
        text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ')
        text.remove_suffix(1);
    if (text.empty())
        return std::nullopt;
    if (text == "hello" || text == "hi")
        return Topic::Greeting;
    if (text == "thanks" || text == "thank you")
        return Topic::Thanks;
    if (text == "help")
        return Topic::Help;
    return Topic::Other;
}

// Fixed plain text only: never echo the prompt or pass it to the bot command parser.
inline char const* Reply(Topic topic)
{
    switch (topic)
    {
        case Topic::Greeting: return "Hello! Good to see you.";
        case Topic::Thanks: return "You're welcome.";
        case Topic::Help: return "Try hello or thanks. For realm facts, use .legends sage.";
        case Topic::Other: return "I only have a few local replies. Try help.";
    }
    return "I don't have a reply for that.";
}

enum class Result { Queued, Limited, Busy };

// World thread only. A request contains no session pointers and retains no prompt text.
// Cooldowns deliberately survive logout and reload; both collections are strictly bounded.
template<class Guid>
class Queue
{
public:
    struct Request
    {
        Guid sender;
        Guid bot;
        Guid group;
        std::uint32_t account;
        Topic topic;
        Clock::time_point deadline;
    };

    Result Push(Guid sender, Guid bot, Guid group, std::uint32_t account, Topic topic, Clock::time_point now)
    {
        for (auto it = _cooldowns.begin(); it != _cooldowns.end(); )
            if (it->second <= now)
                it = _cooldowns.erase(it);
            else
                ++it;
        Prune(now);
        if (_cooldowns.count(account))
            return Result::Limited;
        if (_pending.size() >= MaxPending || _cooldowns.size() >= MaxCooldowns ||
            std::any_of(_pending.begin(), _pending.end(), [bot](Request const& work) { return work.bot == bot; }))
            return Result::Busy;
        _pending.push_back({sender, bot, group, account, topic, now + Lifetime});
        _cooldowns.emplace(account, now + Cooldown);
        return Result::Queued;
    }

    std::optional<Request> Pop(Clock::time_point now)
    {
        Prune(now);
        if (_pending.empty())
            return std::nullopt;
        Request request = _pending.front();
        _pending.pop_front();
        return request;
    }

    void Cancel(Guid player)
    {
        _pending.erase(std::remove_if(_pending.begin(), _pending.end(), [player](Request const& work)
            { return work.sender == player || work.bot == player; }), _pending.end());
    }

    void Clear() { _pending.clear(); }

private:
    void Prune(Clock::time_point now)
    {
        while (!_pending.empty() && _pending.front().deadline <= now)
            _pending.pop_front();
    }

    std::deque<Request> _pending;
    std::unordered_map<std::uint32_t, Clock::time_point> _cooldowns;
};
}

#endif
