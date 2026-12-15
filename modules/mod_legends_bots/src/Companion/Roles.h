#ifndef LOA_LEGENDS_COMPANION_ROLES_H
#define LOA_LEGENDS_COMPANION_ROLES_H

// Pure policy for choosing a bound companion's class and role. No game headers:
// contrib/playerbots/test_legends_companion_upkeep.cpp compiles it standalone.
//
// `.legends companion bind [class] [role]` claims a free pool companion of that
// class, or of any class with a specialization for that role. The role is kept
// with the binding; from level 10, when the companion is out and settled, it
// plays a specialization of that role. `role <role>` changes it later.

#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace LegendsBots::Companion::Roles
{
// Specializations start at level 10 in 5.4.8.
constexpr unsigned SpecLevel = 10;

// Stored in legends_companion_role.role. Same values as SharedDefines Roles,
// so Player::GetRoleForGroup converts directly.
enum class Role : unsigned char
{
    Any = 0,
    Healer = 1,
    Damage = 2,
    Tank = 3,
};

struct ClassWord
{
    char const* word;
    unsigned id;
};

// The first word for each class id is the one shown to players.
inline constexpr ClassWord ClassWords[] = {
    {"warrior", 1}, {"paladin", 2}, {"hunter", 3}, {"rogue", 4}, {"priest", 5}, {"deathknight", 6}, {"dk", 6},
    {"shaman", 7}, {"mage", 8}, {"warlock", 9}, {"monk", 10}, {"druid", 11},
};

inline char const* ClassName(unsigned id)
{
    for (auto const& entry : ClassWords)
        if (entry.id == id)
            return entry.word;
    return "unknown class";
}

inline char const* RoleName(Role role)
{
    switch (role)
    {
        case Role::Tank: return "tank";
        case Role::Healer: return "healer";
        case Role::Damage: return "damage";
        default: return "any";
    }
}

inline bool ParseRole(std::string_view word, Role& role)
{
    if (word == "tank")
        role = Role::Tank;
    else if (word == "healer" || word == "heal" || word == "heals")
        role = Role::Healer;
    else if (word == "damage" || word == "dps")
        role = Role::Damage;
    else if (word == "any")
        role = Role::Any;
    else
        return false;
    return true;
}

struct Choice
{
    bool ok = true;
    unsigned cls = 0; // 0 = any class
    Role role = Role::Any;
};

// At most one class word and one role word, in either order, case-insensitive.
inline Choice Parse(std::string_view text)
{
    Choice choice;
    bool haveClass = false, haveRole = false;
    std::size_t pos = 0;
    while (pos < text.size())
    {
        while (pos < text.size() && text[pos] == ' ')
            ++pos;
        std::size_t end = pos;
        while (end < text.size() && text[end] != ' ')
            ++end;
        if (end == pos)
            break;
        std::string word(text.substr(pos, end - pos));
        for (char& c : word)
            c = char(std::tolower(static_cast<unsigned char>(c)));
        pos = end;

        Role role;
        if (!haveRole && ParseRole(word, role))
        {
            choice.role = role;
            haveRole = true;
            continue;
        }
        bool matched = false;
        for (auto const& entry : ClassWords)
            if (!haveClass && word == entry.word)
            {
                choice.cls = entry.id;
                haveClass = matched = true;
                break;
            }
        if (!matched)
        {
            choice.ok = false;
            return choice;
        }
    }
    return choice;
}

// One of the class's specializations: its talent tab (ChrSpecialization TabPage),
// role, and AiPlayerbot.RandomClassSpecProb weight.
struct Spec
{
    unsigned tab;
    Role role;
    unsigned weight;
};

inline bool CanFill(std::vector<Spec> const& specs, Role role)
{
    if (role == Role::Any)
        return !specs.empty();
    for (auto const& spec : specs)
        if (spec.role == role)
            return true;
    return false;
}

// Total of the draw over the specializations that fill the role. When none of
// them has a configured weight, each counts once.
inline unsigned Weight(std::vector<Spec> const& specs, Role role)
{
    unsigned total = 0, count = 0;
    for (auto const& spec : specs)
        if (role == Role::Any || spec.role == role)
        {
            total += spec.weight;
            ++count;
        }
    return total ? total : count;
}

// roll in [0, Weight(specs, role)). Returns the chosen tab, or -1 if none fills the role.
inline int Pick(std::vector<Spec> const& specs, Role role, unsigned roll)
{
    bool const weighted = [&]
    {
        for (auto const& spec : specs)
            if ((role == Role::Any || spec.role == role) && spec.weight)
                return true;
        return false;
    }();
    unsigned at = 0;
    for (auto const& spec : specs)
    {
        if (role != Role::Any && spec.role != role)
            continue;
        at += weighted ? spec.weight : 1;
        if (roll < at)
            return int(spec.tab);
    }
    return -1;
}

// The companion must change specialization: a role is chosen, it is old enough
// for one, and its current specialization (Any when none yet) plays another role.
inline bool NeedsSpec(Role wanted, Role current, unsigned level)
{
    return wanted != Role::Any && level >= SpecLevel && current != wanted;
}
}

#endif
