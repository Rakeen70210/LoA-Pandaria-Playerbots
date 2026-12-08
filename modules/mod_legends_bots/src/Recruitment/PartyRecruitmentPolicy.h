#ifndef LOA_LEGENDS_PARTY_RECRUITMENT_POLICY_H
#define LOA_LEGENDS_PARTY_RECRUITMENT_POLICY_H

#include <array>
#include <cstdint>
#include <tuple>
#include <vector>

namespace LegendsBots::Recruitment
{
using Guid = std::uint64_t;

enum class Role { Tank, Healer, Damage, Unknown };
enum class Status { Ready, Full, UnknownOccupiedRole, IncompatibleComposition };

struct Candidate
{
    Guid guid;
    Role role;
    // Supply UINT32_MAX when no comparable distance is available (e.g. another map).
    std::uint32_t distance;
    std::uint32_t levelGap;
    // The world-thread caller checks identity, security, availability and reservations.
    bool eligible;
};

struct Plan
{
    Status status = Status::Ready;
    std::vector<Guid> selected;
    // Remaining slots by Tank, Healer, Damage. Only meaningful for Ready.
    std::array<unsigned, 3> missing{};
};

// Each entry in occupied is one seat, including offline members. The caller resolves an
// unambiguous assigned role first, then an active spec, or passes Unknown. Candidate
// snapshots contain one record per GUID. This function never reserves or invites a bot.
inline Plan SelectPartyRecruits(std::vector<Role> const& occupied, std::vector<Candidate> const& candidates)
{
    constexpr std::array<unsigned, 3> target{1, 1, 3};
    auto const partySize = target[0] + target[1] + target[2];
    if (occupied.empty() || occupied.size() > partySize)
        return {Status::IncompatibleComposition, {}, {}};

    auto remaining = target;
    bool unknown = false;
    for (Role role : occupied)
    {
        auto const index = static_cast<unsigned>(role);
        if (index >= remaining.size())
        {
            unknown = true;
            continue;
        }
        if (!remaining[index])
            return {Status::IncompatibleComposition, {}, {}};
        --remaining[index];
    }

    if (occupied.size() == partySize)
        return {Status::Full, {}, {}};
    if (unknown)
        return {Status::UnknownOccupiedRole, {}, {}};

    Plan result{Status::Ready, {}, remaining};
    for (unsigned index = 0; index < remaining.size(); ++index)
    {
        while (result.missing[index])
        {
            Candidate const* best = nullptr;
            for (Candidate const& candidate : candidates)
            {
                if (!candidate.eligible || !candidate.guid || candidate.role != static_cast<Role>(index))
                    continue;
                bool alreadySelected = false;
                for (Guid guid : result.selected)
                    alreadySelected |= guid == candidate.guid;
                if (alreadySelected)
                    continue;
                if (!best || std::tie(candidate.distance, candidate.levelGap, candidate.guid) <
                    std::tie(best->distance, best->levelGap, best->guid))
                    best = &candidate;
            }
            if (!best)
                break;
            result.selected.push_back(best->guid);
            --result.missing[index];
        }
    }
    return result;
}
}

#endif
