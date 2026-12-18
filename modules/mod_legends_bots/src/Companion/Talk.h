#ifndef LOA_LEGENDS_COMPANION_TALK_H
#define LOA_LEGENDS_COMPANION_TALK_H

// Pure policy for companion chat (doc/Companion-Chat-Design.md). No game headers:
// contrib/playerbots/test_legends_companion_chat.cpp compiles it standalone.
//
// - Intake: is a chat line from a companion's owner a playerbots command, or
//   conversation? Commands stay commands, except that three or more words
//   ending in '?' are conversation ("who are you?" is not the `who` command).
// - Addressing: which companions that heard a line answer it, and in what order.
// - Clean (player text into the prompt) and Sanitise (model text into chat).
// - Limiter: per speaker cooldown, hourly cap and one scene in flight, plus a
//   global in-flight cap.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <deque>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace LegendsBots::Companion::Talk
{
// Chat lines are at most 255 bytes in the 5.4.8 client.
constexpr std::size_t MaxText = 255;

inline char LowerAscii(char c)
{
    return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
}

inline std::string Lower(std::string_view text)
{
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), LowerAscii);
    return out;
}

inline bool Space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline std::string_view Trim(std::string_view text)
{
    while (!text.empty() && Space(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && Space(text.back()))
        text.remove_suffix(1);
    return text;
}

// Cut to at most `limit` bytes without splitting a UTF-8 sequence.
inline std::string Cap(std::string text, std::size_t limit = MaxText)
{
    if (text.size() <= limit)
        return text;
    std::size_t cut = limit;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
        --cut;
    text.resize(cut);
    return text;
}

inline std::vector<std::string> Words(std::string_view text)
{
    std::vector<std::string> words;
    std::size_t i = 0;
    while (i < text.size())
    {
        while (i < text.size() && Space(text[i]))
            ++i;
        std::size_t const start = i;
        while (i < text.size() && !Space(text[i]))
            ++i;
        if (i > start)
            words.emplace_back(text.substr(start, i - start));
    }
    return words;
}

// A word without surrounding punctuation, lower case, and without a trailing 's
// ("Compabot's" -> "compabot"). Non-ASCII bytes are kept as they are.
inline std::string Bare(std::string_view word)
{
    auto punct = [](char c)
    {
        return c == ',' || c == '.' || c == '!' || c == '?' || c == ':' || c == ';' || c == '"' || c == '\'' ||
            c == '(' || c == ')' || c == '-' || c == '*' || c == '~';
    };
    while (!word.empty() && punct(word.front()))
        word.remove_prefix(1);
    while (!word.empty() && punct(word.back()))
        word.remove_suffix(1);
    std::string out = Lower(word);
    if (out.size() > 2 && out.compare(out.size() - 2, 2, "'s") == 0)
        out.resize(out.size() - 2);
    return out;
}

// Three or more words and a question mark at the end.
inline bool Question(std::string_view text)
{
    text = Trim(text);
    return !text.empty() && text.back() == '?' && Words(text).size() >= 3;
}

inline bool HasItemLink(std::string_view text)
{
    return text.find("|Hitem:") != std::string_view::npos;
}

// "equip the linen cloak please", "unequip your helm", "respec into fury": a request the companion
// can carry out itself from chat (Act.h) when companion actions are on. Lines with an item link stay
// playerbots commands ("e [Linen Cloak]").
inline bool ActionRequest(std::string_view text)
{
    text = Trim(text);
    if (HasItemLink(text) || text.find('@') != std::string_view::npos)
        return false;
    std::vector<std::string> const words = Words(text);
    if (words.size() < 2)
        return false;
    std::string const first = Bare(words[0]);
    return first == "equip" || first == "unequip" || first == "respec";
}

// "go to a vendor and sell the junk", "help me clean up my bags": a sentence that only starts with a
// one-word playerbots command whose sense is open ("go", "help", "talk", "who", "repair"). Four or more
// words with an everyday small word after the first. Orders that mean the same as a sentence ("stay here
// until I come back", "follow me to the inn") and commands taking a name ("cast mark of the wild") stay
// commands.
inline bool Sentence(std::string_view text)
{
    std::vector<std::string> const words = Words(Trim(text));
    if (words.size() < 4)
        return false;
    std::string const first = Bare(words[0]);
    if (first != "go" && first != "help" && first != "talk" && first != "who" && first != "repair")
        return false;
    static char const* const small[] = {"to", "the", "a", "an", "and", "some", "stuff", "please", "your", "me", "it", "them",
        "that", "this", "for", "up", "can", "could", "would", "i", "we", "you", "our", "us", "my", "of", "out", "all", "with"};
    for (std::size_t i = 1; i < words.size(); ++i)
    {
        std::string const word = Bare(words[i]);
        for (char const* each : small)
            if (word == each)
                return true;
    }
    return false;
}

// Would playerbots (PlayerbotAI::HandleCommand, ExternalEventHelper::ParseChatCommand)
// run this line from the bot's master as a command? `trigger(name)` answers for a
// lower-case chat trigger name. Only the master's lines can be commands for a
// companion; this answers for the master.
template <class Trigger>
bool IsCommand(std::string_view text, std::string_view prefix, std::string_view separator, Trigger const& trigger)
{
    text = Trim(text);
    if (text.empty())
        return false;
    // With a configured command prefix only prefixed lines reach the parser, and
    // a prefixed line is always meant as a command.
    if (!prefix.empty())
        return text.substr(0, prefix.size()) == prefix;
    if (HasItemLink(text) || text.find('@') != std::string_view::npos)
        return true;
    std::string const lower = Lower(text);
    for (char const* chat : {"#w ", "#p ", "#r ", "#a ", "#g "})
        if (lower.compare(0, 3, chat) == 0)
            return true;
    if (Question(text))
        return false;
    if (!separator.empty() && text.find(separator) != std::string_view::npos)
    {
        std::size_t start = 0;
        while (start <= text.size())
        {
            std::size_t const end = text.find(separator, start);
            std::string_view const part = text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
            if (IsCommand(part, prefix, {}, trigger))
                return true;
            if (end == std::string_view::npos)
                break;
            start = end + separator.size();
        }
        return false;
    }
    if (lower == "reset" || lower.compare(0, 2, "d ") == 0 || lower.compare(0, 3, "do ") == 0 ||
        lower.compare(0, 6, "queue ") == 0)
        return true;
    // The whole line, then shorter prefixes cut at spaces.
    if (trigger(lower))
        return true;
    std::size_t i = std::string::npos;
    while (true)
    {
        std::size_t const found = lower.rfind(' ', i);
        if (found == std::string::npos || !found)
            break;
        if (trigger(lower.substr(0, found)))
            // A one-word command at the start of a sentence: the sentence is meant for the companion.
            return lower.find(' ') != found || !Sentence(text);
        i = found - 1;
    }
    return false;
}

// Escapes out, control characters to spaces, spaces collapsed: a link becomes its
// shown text ("[Hogger's Claw]"), colour codes and any other '|' sequence go.
inline std::string Plain(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        char const c = text[i];
        if (c == '|')
        {
            char const code = i + 1 < text.size() ? text[i + 1] : '\0';
            if (code == 'c' && i + 9 < text.size())
                i += 9; // |cAARRGGBB
            else if (code == 'H')
            {
                std::size_t const end = text.find("|h", i + 2);
                if (end == std::string_view::npos)
                    break;
                i = end + 1; // the shown text follows, up to the closing |h
            }
            else if (code)
                ++i; // |r, |h, || and anything else
            continue;
        }
        unsigned char const u = static_cast<unsigned char>(c);
        bool const space = u < 32 || u == 127 || c == ' ';
        if (space)
        {
            if (!out.empty() && out.back() != ' ')
                out += ' ';
            continue;
        }
        out += c;
    }
    return std::string(Trim(out));
}

// Player text for the prompt.
inline std::string Clean(std::string_view text)
{
    return Cap(Plain(text));
}

// Model text for chat: one line of plain text that nothing parses as a command
// or a link. Empty means stay silent.
inline std::string Sanitise(std::string_view reply, std::string_view speaker, std::string_view prefix)
{
    std::string const out = Plain(reply);
    std::string_view view = out;
    // A speaker label the model sometimes adds ("Compabot: ...").
    if (!speaker.empty() && view.size() > speaker.size() + 1 && Lower(view.substr(0, speaker.size())) == Lower(speaker) &&
        view[speaker.size()] == ':')
        view = Trim(view.substr(speaker.size() + 1));
    // Whole reply in quotes.
    if (view.size() >= 2 && view.front() == '"' && view.back() == '"')
        view = Trim(view.substr(1, view.size() - 2));
    // Nothing that a client or server reads as a command.
    while (true)
    {
        if (!prefix.empty() && view.substr(0, prefix.size()) == prefix)
            view = Trim(view.substr(prefix.size()));
        else if (!view.empty() && (view.front() == '.' || view.front() == '!' || view.front() == '#' ||
                 view.front() == '@' || view.front() == '/' || view.front() == '\\' || view.front() == '$'))
            view = Trim(view.substr(1));
        else
            break;
    }
    return Cap(std::string(view));
}

// How a companion heard the line.
enum class Reach : unsigned char
{
    Whisper,  // whispered to that companion
    Group,    // party, raid or instance chat of its group
    Say,      // say or emote within range
    Yell,
    Guild,
    Channel,
};

struct Listener
{
    std::string name;
    bool owned = false; // the speaker's own companion
};

// Group addresses: these words anywhere, or the edge words at the start or end.
inline bool GroupAddress(std::vector<std::string> const& bare)
{
    static constexpr std::string_view anywhere[] = {"everyone", "everybody", "guys", "folks", "y'all", "yall",
        "companions", "companion"};
    static constexpr std::string_view edge[] = {"all", "team", "party", "both", "gang"};
    for (auto const& word : bare)
        if (std::find(std::begin(anywhere), std::end(anywhere), word) != std::end(anywhere))
            return true;
    if (bare.empty())
        return false;
    for (std::string_view word : edge)
        if (bare.front() == word || bare.back() == word)
            return true;
    return false;
}

// The companions that answer, in order (indexes into listeners), at most `size`.
// 1. a whisper: the whispered companion (listeners holds only it);
// 2. named companions, in order of mention;
// 3. a group address reaches the rest (group and say only), the speaker's own first;
// 4. unaddressed, the speaker's own companion answers when no other real player hears;
// 5. otherwise nobody.
inline std::vector<std::size_t> Responders(Reach reach, std::string_view text, std::vector<Listener> const& listeners,
    bool othersHear, std::size_t size)
{
    std::vector<std::size_t> out;
    if (listeners.empty() || !size)
        return out;
    if (reach == Reach::Whisper)
    {
        out.push_back(0);
        return out;
    }
    std::vector<std::string> bare;
    for (auto const& word : Words(text))
        bare.push_back(Bare(word));
    for (auto const& word : bare)
        for (std::size_t i = 0; i < listeners.size(); ++i)
            if (word == Lower(listeners[i].name) && std::find(out.begin(), out.end(), i) == out.end())
                out.push_back(i);
    bool const groupWords = (reach == Reach::Group || reach == Reach::Say) && GroupAddress(bare);
    if (groupWords)
    {
        for (int pass = 0; pass < 2; ++pass)
            for (std::size_t i = 0; i < listeners.size(); ++i)
                if (listeners[i].owned == (pass == 0) && std::find(out.begin(), out.end(), i) == out.end())
                    out.push_back(i);
    }
    else if (out.empty() && !othersHear && reach != Reach::Channel && reach != Reach::Guild && reach != Reach::Yell)
        for (std::size_t i = 0; i < listeners.size(); ++i)
            if (listeners[i].owned)
            {
                out.push_back(i);
                break;
            }
    if (out.size() > size)
        out.resize(size);
    return out;
}

// World-thread rate limits. Speakers are raw GUIDs.
class Limiter
{
public:
    using Clock = std::chrono::steady_clock;

    struct Settings
    {
        std::chrono::milliseconds cooldown{3000};
        unsigned hourly = 60;
        unsigned global = 32;
    };

    void Configure(Settings settings) { Limits = settings; }

    bool Allow(unsigned long long speaker, Clock::time_point now)
    {
        Expire(now);
        if (InFlight >= Limits.global)
            return false;
        auto it = Speakers.find(speaker);
        if (it == Speakers.end())
            return true;
        State const& state = it->second;
        return !state.busy && now >= state.next && state.recent.size() < Limits.hourly;
    }

    void Start(unsigned long long speaker, Clock::time_point now)
    {
        State& state = Speakers[speaker];
        state.busy = true;
        state.next = now + Limits.cooldown;
        state.recent.push_back(now);
        ++InFlight;
    }

    void Finish(unsigned long long speaker)
    {
        auto it = Speakers.find(speaker);
        if (it == Speakers.end() || !it->second.busy)
            return;
        it->second.busy = false;
        --InFlight;
    }

    unsigned Busy() const { return InFlight; }

private:
    struct State
    {
        bool busy = false;
        Clock::time_point next{};
        std::deque<Clock::time_point> recent;
    };

    void Expire(Clock::time_point now)
    {
        for (auto it = Speakers.begin(); it != Speakers.end(); )
        {
            auto& recent = it->second.recent;
            while (!recent.empty() && now - recent.front() >= std::chrono::hours(1))
                recent.pop_front();
            if (!it->second.busy && recent.empty() && now >= it->second.next)
                it = Speakers.erase(it);
            else
                ++it;
        }
    }

    Settings Limits;
    unsigned InFlight = 0;
    std::map<unsigned long long, State> Speakers;
};
}

#endif
