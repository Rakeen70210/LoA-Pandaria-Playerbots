#ifndef LOA_LEGENDS_COMPANION_JOURNAL_H
#define LOA_LEGENDS_COMPANION_JOURNAL_H

// Pure policy for a bound companion's journal of shared experiences
// (doc/Companion-Chat-Design.md section 4). No game headers:
// contrib/playerbots/test_legends_companion_chat.cpp compiles it standalone.
//
// Notable events (bosses, rares, deaths, level-ups, firsts, close calls, duels,
// party changes) get an entry each. Ordinary activity in a zone is folded into
// one Visit entry per zone visit, or per 30 minutes in the same zone. A Cap keeps
// a binding to about 20 entries per hour of play. The world server writes the
// text from its own data; players never write journal text.

#include "Talk.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace LegendsBots::Companion::Journal
{
using Clock = std::chrono::steady_clock;

// Stored in legends_companion_journal.kind.
enum class Kind : unsigned char
{
    Visit = 1,     // rolled-up activity in one zone
    FirstVisit = 2,
    Dungeon = 3,   // entered an instance
    Boss = 4,
    Rare = 5,      // rare or rare elite killed
    Death = 6,
    Level = 7,
    Duel = 8,
    Sighting = 9,  // rare, rare elite or world boss seen for the first time
    CloseCall = 10,
    Party = 11,    // someone joined or left the party
};

// Notable kinds carry their own weight; a visit is ordinary.
inline unsigned char Weight(Kind kind)
{
    switch (kind)
    {
        case Kind::Visit: return 1;
        case Kind::Party: case Kind::Level: case Kind::FirstVisit: case Kind::Dungeon: return 2;
        case Kind::Rare: case Kind::Sighting: case Kind::Duel: case Kind::CloseCall: return 3;
        case Kind::Boss: case Kind::Death: return 4;
    }
    return 1;
}

constexpr auto VisitLength = std::chrono::minutes(30);
constexpr auto MinVisit = std::chrono::minutes(2);
constexpr unsigned HourlyCap = 20;
// Health below this percentage, survived, is a close call.
constexpr unsigned CloseCallPct = 15;

// Ordinary activity in one zone visit.
class Visit
{
public:
    void Start(unsigned zone, std::string zoneName, Clock::time_point now)
    {
        *this = Visit();
        ZoneId = zone;
        ZoneName = std::move(zoneName);
        Began = now;
    }

    unsigned Zone() const { return ZoneId; }
    Clock::time_point Started() const { return Began; }

    void Area(std::string const& name)
    {
        if (name.empty() || name == ZoneName || Areas.size() >= 4)
            return;
        for (auto const& known : Areas)
            if (known == name)
                return;
        Areas.push_back(name);
    }

    void Kill(std::string const& name)
    {
        ++Kills;
        for (auto& [known, count] : Killed)
            if (known == name)
            {
                ++count;
                return;
            }
        if (Killed.size() < 16)
            Killed.emplace_back(name, 1u);
    }

    void Quest(std::string const& title)
    {
        ++Quests;
        if (Titles.size() < 3)
            Titles.push_back(title);
    }

    void Death() { ++Deaths; }

    bool Due(Clock::time_point now) const { return ZoneId && now - Began >= VisitLength; }

    bool Empty() const { return !Kills && !Quests && !Deaths && Areas.empty(); }

    // "Westfall, 52 minutes: 41 kills, mostly Defias Thug (12) and Harvest Watcher (9); 6 quests turned in,
    // including The Defias Brotherhood; through Sentinel Hill and Moonbrook." Empty when there is nothing
    // worth a line: a short visit, or a long one where nothing happened and no place was named.
    std::string Compose(Clock::time_point now) const
    {
        if (!ZoneId || ZoneName.empty())
            return {};
        auto const minutes = std::chrono::duration_cast<std::chrono::minutes>(now - Began).count();
        if (minutes < std::chrono::duration_cast<std::chrono::minutes>(MinVisit).count() && !Kills && !Quests)
            return {};
        if (Empty())
            return {};
        std::vector<std::string> parts;
        if (Kills)
        {
            auto ranked = Killed;
            std::stable_sort(ranked.begin(), ranked.end(), [](auto const& a, auto const& b) { return a.second > b.second; });
            std::string part = std::to_string(Kills) + (Kills == 1 ? " kill" : " kills");
            if (ranked.size() == 1)
                part += ": " + ranked[0].first;
            else
            {
                part += ", mostly " + ranked[0].first + " (" + std::to_string(ranked[0].second) + ")";
                if (ranked[1].second > 1)
                    part += " and " + ranked[1].first + " (" + std::to_string(ranked[1].second) + ")";
            }
            parts.push_back(part);
        }
        if (Quests)
        {
            std::string part = std::to_string(Quests) + (Quests == 1 ? " quest turned in: " : " quests turned in, including ");
            part += Join(Titles);
            parts.push_back(part);
        }
        if (Deaths)
            parts.push_back(std::to_string(Deaths) + (Deaths == 1 ? " death" : " deaths"));
        if (!Areas.empty())
            parts.push_back("through " + Join(Areas));
        std::string text = ZoneName + ", " + std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes");
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            std::string const next = (i ? "; " : ": ") + parts[i];
            if (text.size() + next.size() + 1 > Talk::MaxText)
                break;
            text += next;
        }
        return Talk::Cap(text + ".");
    }

private:
    static std::string Join(std::vector<std::string> const& names)
    {
        std::string out;
        for (std::size_t i = 0; i < names.size(); ++i)
            out += (i ? (i + 1 == names.size() ? " and " : ", ") : "") + names[i];
        return out;
    }

    unsigned ZoneId = 0;
    std::string ZoneName;
    Clock::time_point Began{};
    unsigned Kills = 0;
    unsigned Quests = 0;
    unsigned Deaths = 0;
    std::vector<std::pair<std::string, unsigned>> Killed;
    std::vector<std::string> Titles;
    std::vector<std::string> Areas;
};

// At most `limit` entries in any rolling hour.
class Cap
{
public:
    explicit Cap(unsigned limit = HourlyCap) : Limit(limit) { }

    bool Take(Clock::time_point now)
    {
        while (!Recent.empty() && now - Recent.front() >= std::chrono::hours(1))
            Recent.pop_front();
        if (Recent.size() >= Limit)
            return false;
        Recent.push_back(now);
        return true;
    }

private:
    unsigned Limit;
    std::deque<Clock::time_point> Recent;
};

// Lowest health seen in the current fight, for close calls.
class CloseCall
{
public:
    // pct: current health percentage; fighting: in combat now. Returns the lowest
    // percentage when a fight that went below CloseCallPct ends with the player alive.
    int Update(unsigned pct, bool fighting, bool alive)
    {
        if (!alive)
        {
            Lowest = 101;
            return -1;
        }
        if (fighting)
        {
            Lowest = std::min(Lowest, pct);
            return -1;
        }
        unsigned const lowest = Lowest;
        Lowest = 101;
        return lowest < CloseCallPct ? int(lowest) : -1;
    }

private:
    unsigned Lowest = 101;
};
}

#endif
