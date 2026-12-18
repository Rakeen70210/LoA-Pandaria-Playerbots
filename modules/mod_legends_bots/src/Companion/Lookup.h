#ifndef LOA_LEGENDS_COMPANION_LOOKUP_H
#define LOA_LEGENDS_COMPANION_LOOKUP_H

// Companion realm lookups, pure parts (doc/Companion-Chat-Design.md, "Realm lookups").
//
// While answering its owner, a companion may ask the world for facts from this realm's
// own data: a spell, item, NPC, quest or zone by name, or its owner's quest log, what to
// do next and gear. These helpers parse the request, match names the way a person types
// them, and phrase numbers, distances and directions for chat. No game headers, so
// contrib/playerbots/test_legends_companion_lookup.cpp can test them directly.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace LegendsBots::Companion::Lookup
{
// Bags to Unequip are actions on the companion itself (Act.h), on their own switch.
enum class Ask : uint8_t { Spell, Item, Npc, Quest, Zone, MyQuests, Next, MyGear, Me, Specs, Bags, Respec, RespecConfirmed, Equip,
    EquipConfirmed, Unequip, Sell, SellConfirmed, Repair };

// The words the bridge sends in `kind`.
inline std::optional<Ask> ParseAsk(std::string_view kind)
{
    static constexpr std::pair<std::string_view, Ask> kinds[] = {{"spell", Ask::Spell}, {"item", Ask::Item},
        {"npc", Ask::Npc}, {"quest", Ask::Quest}, {"zone", Ask::Zone}, {"my_quests", Ask::MyQuests},
        {"next", Ask::Next}, {"my_gear", Ask::MyGear}, {"me", Ask::Me}, {"specs", Ask::Specs}, {"bags", Ask::Bags}, {"respec", Ask::Respec},
        {"respec_ok", Ask::RespecConfirmed}, {"equip", Ask::Equip}, {"equip_ok", Ask::EquipConfirmed}, {"unequip", Ask::Unequip},
        {"sell", Ask::Sell}, {"sell_ok", Ask::SellConfirmed}, {"repair", Ask::Repair}};
    for (auto const& [word, ask] : kinds)
        if (kind == word)
            return ask;
    return std::nullopt;
}

inline bool NeedsName(Ask ask) { return ask <= Ask::Zone || (ask >= Ask::Respec && ask <= Ask::Unequip); }

inline bool IsAction(Ask ask) { return ask >= Ask::Bags; }

// Lower-case words of letters and digits. Apostrophes (straight or curly) join their word and
// a possessive "'s" is dropped, so "Kardris' Toxic Totem", "kardris toxic totem", "Hogger's
// Claw" and "hogger claw" match, and "Lor'themar" stays one word.
inline std::vector<std::string> Words(std::string_view text)
{
    std::vector<std::string> words;
    std::string word;
    auto const alnum = [&](std::size_t at)
    {
        if (at >= text.size())
            return false;
        unsigned char const c = static_cast<unsigned char>(text[at]);
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c >= 0x80;
    };
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        unsigned char const c = static_cast<unsigned char>(text[i]);
        std::size_t apostrophe = 0;
        if (c == '\'' || c == '`')
            apostrophe = 1;
        else if (c == 0xE2 && i + 2 < text.size() && static_cast<unsigned char>(text[i + 1]) == 0x80 &&
            (static_cast<unsigned char>(text[i + 2]) == 0x98 || static_cast<unsigned char>(text[i + 2]) == 0x99))
            apostrophe = 3; // ‘ ’
        if (apostrophe)
        {
            std::size_t const next = i + apostrophe;
            if (next < text.size() && (text[next] == 's' || text[next] == 'S') && !alnum(next + 1))
                i = next; // possessive: skip the "s" too
            else
                i = next - 1;
            continue;
        }
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            word += char(c);
        else if (c >= 'A' && c <= 'Z')
            word += char(c - 'A' + 'a');
        else if (c >= 0x80)
            word += char(c); // keep other UTF-8 bytes (accented names) as part of the word
        else if (!word.empty())
        {
            words.push_back(std::move(word));
            word.clear();
        }
    }
    if (!word.empty())
        words.push_back(std::move(word));
    return words;
}

inline std::string Key(std::string_view text)
{
    std::string key;
    for (auto const& word : Words(text))
        key += (key.empty() ? "" : " ") + word;
    return key;
}

// Words people put around a name that are not part of it.
inline bool Filler(std::string const& word)
{
    static constexpr std::string_view fillers[] = {"the", "a", "an", "of", "my", "your", "spell", "ability", "item",
        "quest", "npc", "zone", "boss", "drop", "where", "is", "whats", "what", "who"};
    for (auto const filler : fillers)
        if (word == filler)
            return true;
    return false;
}

// How well `name` matches the query words: 0 exact, higher is looser, nothing when some
// query word is missing. Fillers in the query may be missing from the name.
inline std::optional<uint32_t> Score(std::vector<std::string> const& query, std::string_view name)
{
    if (std::all_of(query.begin(), query.end(), Filler))
        return std::nullopt;
    std::vector<std::string> const words = Words(name);
    if (words == query)
        return 0u;
    uint32_t missingFillers = 0;
    for (auto const& want : query)
        if (std::find(words.begin(), words.end(), want) == words.end())
        {
            if (!Filler(want))
                return std::nullopt;
            ++missingFillers;
        }
    // Extra words in the name, then fillers that were not there.
    return 1u + uint32_t(words.size() - (query.size() - missingFillers)) * 4u + missingFillers;
}

// Requests from the bridge: a known kind and, where needed, a short printable name.
inline bool ValidQuery(Ask ask, std::string_view query)
{
    if (query.size() > 100)
        return false;
    for (char c : query)
        if (static_cast<unsigned char>(c) < 0x20 || c == '|')
            return false;
    return !NeedsName(ask) || !Key(query).empty();
}

inline std::string Format(char const* format, double value)
{
    char text[32];
    std::snprintf(text, sizeof(text), format, value);
    return text;
}

// 1500 -> "1.5 sec", 300000 -> "5 min", 5400000 -> "1.5 hours".
inline std::string Duration(uint64_t ms)
{
    if (!ms)
        return "none";
    auto const trim = [](double value)
    {
        std::string text = Format("%.1f", value);
        if (text.size() > 2 && text.compare(text.size() - 2, 2, ".0") == 0)
            text.resize(text.size() - 2);
        return text;
    };
    if (ms < 60000)
        return trim(ms / 1000.0) + " sec";
    if (ms < 3600000)
        return trim(ms / 60000.0) + " min";
    double const hours = ms / 3600000.0;
    return trim(hours) + (hours == 1.0 ? " hour" : " hours");
}

// Compass direction from one point to another in world coordinates (+x north, +y west).
inline char const* Direction(float fromX, float fromY, float toX, float toY)
{
    static char const* const names[] = {"north", "north-east", "east", "south-east", "south", "south-west", "west",
        "north-west"};
    double const north = toX - fromX;
    double const east = -(toY - fromY);
    if (std::abs(north) < 1e-3 && std::abs(east) < 1e-3)
        return "here";
    double bearing = std::atan2(east, north) * 180.0 / 3.14159265358979323846;
    if (bearing < 0)
        bearing += 360.0;
    return names[int((bearing + 22.5) / 45.0) % 8];
}

// "right here", "about 40 yards north-east", "about 1200 yards south".
inline std::string Away(float fromX, float fromY, float toX, float toY)
{
    double const distance = std::hypot(double(toX - fromX), double(toY - fromY));
    if (distance < 15.0)
        return "right here";
    long const rounded = distance < 100.0 ? long(std::lround(distance / 5.0) * 5) : long(std::lround(distance / 10.0) * 10);
    return "about " + std::to_string(rounded) + " yards " + Direction(fromX, fromY, toX, toY);
}

// Map coordinates as players read them: "53.2, 51.6".
inline std::string MapPoint(float x, float y)
{
    return Format("%.1f", x) + ", " + Format("%.1f", y);
}

// The level band most of a zone's quests fall in, ignoring the odd outlier.
inline std::string LevelBand(std::vector<int32_t> levels)
{
    levels.erase(std::remove_if(levels.begin(), levels.end(), [](int32_t level) { return level <= 0; }), levels.end());
    if (levels.empty())
        return "";
    std::sort(levels.begin(), levels.end());
    int32_t const low = levels[(levels.size() - 1) / 5];
    int32_t const high = levels[(levels.size() - 1) * 4 / 5];
    return low == high ? std::to_string(low) : std::to_string(low) + "-" + std::to_string(high);
}

// "a", "a and b", "a, b and c", "a, b, c and 4 more".
inline std::string List(std::vector<std::string> const& items, std::size_t shown = 3)
{
    std::string text;
    std::size_t const count = std::min(items.size(), shown);
    for (std::size_t i = 0; i < count; ++i)
    {
        if (i)
            text += i + 1 == count && items.size() <= shown ? " and " : ", ";
        text += items[i];
    }
    if (items.size() > shown)
        text += " and " + std::to_string(items.size() - shown) + " more";
    return text;
}

// Cut long results at a sentence end (or word end) within `limit` bytes, never mid UTF-8.
inline std::string Clip(std::string text, std::size_t limit)
{
    if (text.size() <= limit)
        return text;
    std::size_t cut = limit;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
        --cut;
    std::size_t const sentence = text.rfind(". ", cut);
    if (sentence != std::string::npos && sentence >= limit / 3)
        cut = sentence + 1;
    else
    {
        std::size_t const space = text.rfind(' ', cut);
        if (space != std::string::npos && space > limit / 2)
            cut = space;
    }
    text.resize(cut);
    return text + " ...";
}

// Percent better or worse, as people say it: "+12%", "-3%".
inline std::string Gain(float better, float worse)
{
    if (worse <= 0.0f)
        return better > 0.0f ? "new" : "+0%";
    long const percent = std::lround((better - worse) * 100.0 / worse);
    if (percent >= 200)
        return "far better";
    if (percent <= -75)
        return "far worse";
    return (percent >= 0 ? "+" : "") + std::to_string(percent) + "%";
}
}

#endif
