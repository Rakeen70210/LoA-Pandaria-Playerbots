#include "PartyRecruitmentPolicy.h"

#include <algorithm>
#include <cassert>

using namespace LegendsBots::Recruitment;

int main()
{
    std::vector<Candidate> roster{
        {20, Role::Tank, 10, 2, true},
        {21, Role::Tank, 10, 1, true},
        {22, Role::Tank, 9, 4, true},
        {23, Role::Healer, 10, 1, true},
        {9, Role::Healer, 10, 1, true},
        {25, Role::Damage, 10, 1, true},
        {26, Role::Damage, 10, 1, true},
        {27, Role::Damage, 10, 1, true},
        {28, Role::Unknown, 0, 0, true},
        {29, Role::Healer, 0, 0, false},
        {0, Role::Healer, 0, 0, true},
    };

    auto const solo = SelectPartyRecruits({Role::Damage}, roster);
    assert(solo.status == Status::Ready);
    assert((solo.selected == std::vector<Guid>{22, 9, 25, 26}));
    assert((solo.missing == std::array<unsigned, 3>{0, 0, 0}));
    std::reverse(roster.begin(), roster.end());
    assert(SelectPartyRecruits({Role::Damage}, roster).selected == solo.selected);

    auto const withHealer = SelectPartyRecruits({Role::Damage, Role::Healer}, roster);
    assert((withHealer.selected == std::vector<Guid>{22, 25, 26}));
    // All occupied seats count, regardless of whether the owner can be contacted.
    auto const oneSeat = SelectPartyRecruits({Role::Tank, Role::Healer, Role::Damage, Role::Damage}, roster);
    assert((oneSeat.selected == std::vector<Guid>{25}));
    auto const full = SelectPartyRecruits({Role::Tank, Role::Healer, Role::Damage, Role::Damage, Role::Damage}, roster);
    assert(full.status == Status::Full && full.selected.empty());

    auto const uncertain = SelectPartyRecruits({Role::Damage, Role::Unknown}, roster);
    assert(uncertain.status == Status::UnknownOccupiedRole && uncertain.selected.empty());
    auto const incompatible = SelectPartyRecruits({Role::Tank, Role::Tank}, roster);
    assert(incompatible.status == Status::IncompatibleComposition && incompatible.selected.empty());
    assert(SelectPartyRecruits({}, roster).status == Status::IncompatibleComposition);
    assert(SelectPartyRecruits(std::vector<Role>(6, Role::Unknown), roster).status == Status::IncompatibleComposition);

    // Never replace a missing healer with another DPS; don't reuse a GUID supplied twice.
    auto const partial = SelectPartyRecruits({Role::Damage}, {
        {20, Role::Tank, 10, 2, true}, {21, Role::Tank, 10, 1, true},
        {25, Role::Damage, 10, 1, true}, {25, Role::Damage, 10, 1, true},
        {29, Role::Healer, 0, 0, false},
    });
    assert(partial.status == Status::Ready);
    assert((partial.selected == std::vector<Guid>{21, 25}));
    assert((partial.missing == std::array<unsigned, 3>{0, 1, 1}));
    auto const none = SelectPartyRecruits({Role::Damage}, {});
    assert(none.status == Status::Ready && none.selected.empty());
    assert((none.missing == std::array<unsigned, 3>{1, 1, 2}));
}
