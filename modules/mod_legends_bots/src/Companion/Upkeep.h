#ifndef LOA_LEGENDS_COMPANION_UPKEEP_H
#define LOA_LEGENDS_COMPANION_UPKEEP_H

// Pure policy for bound-companion catch-up and talent upkeep. No game headers:
// contrib/playerbots/test_legends_companion_upkeep.cpp compiles it standalone.
//
// Catch-up raises a summoned companion that is below its owner to the owner's
// level, with spells, talents, glyphs and gear for empty or outleveled slots.
// Upkeep keeps spells, talents and glyphs current as the companion levels
// itself. Neither lowers a level or touches gear the companion still uses.

namespace LegendsBots::Companion::Upkeep
{
// A worn item this many levels or more below the companion is outleveled.
// Generated gear comes from the last ten levels, so an outleveled item is
// older than anything catch-up could choose for that slot.
constexpr unsigned OutlevelGap = 10;

enum class Step
{
    None,
    CatchUp,
    Respec,
    Upkeep,
};

struct State
{
    unsigned owner;      // the owner's level, already clamped to the realm maximum
    unsigned bot;        // the companion's level
    unsigned maintained; // companion level after this summon's last catch-up or upkeep; 0 = none yet
    unsigned attempted;  // owner level of this summon's last catch-up attempt; 0 = none yet
    bool respec = false; // the chosen role needs another specialization, not yet tried this summon (Roles.h)
};

// One step per call. A catch-up is attempted once per owner level, so a raise
// that did not take is not retried every second. Upkeep runs once per summon
// and again whenever the companion's level changes. A catch-up takes up the
// chosen role itself, so a respecialization waits for it.
inline Step Next(bool catchUp, bool upkeep, State const& state)
{
    if (catchUp && state.bot < state.owner && state.attempted != state.owner)
        return Step::CatchUp;
    if (state.respec)
        return Step::Respec;
    if (upkeep && state.bot != state.maintained)
        return Step::Upkeep;
    return Step::None;
}

struct Worn
{
    bool present;
    bool heirloom;
    unsigned requiredLevel;
};

// True when catch-up must leave the slot alone: something is worn there and it
// is either an heirloom (it scales) or not yet outleveled.
inline bool Keep(Worn const& item, unsigned level)
{
    return item.present && (item.heirloom || item.requiredLevel + OutlevelGap > level);
}
}

#endif
