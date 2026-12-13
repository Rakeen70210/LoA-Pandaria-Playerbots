/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_UKACTIONS_H
#define PLAYERBOTS_UKACTIONS_H

#include "Action.h"
#include "MovementActions.h"
#include "AttackActions.h"  // 5.4.8: AC "AttackAction.h" -> fork strategy/actions/AttackActions.h
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "UKTriggers.h"

// AC Ai/Dungeon/UK/UKActions.h class AttackFrostTombAction
class AttackFrostTombAction : public AttackAction
{
public:
    AttackFrostTombAction(PlayerbotAI* ai) : AttackAction(ai, "attack frost tomb") {}
    bool Execute(Event event) override;
    bool isUseful() override;
};

// AC Ai/Dungeon/UK/UKActions.h class AttackDalronnAction
class AttackDalronnAction : public AttackAction
{
public:
    AttackDalronnAction(PlayerbotAI* ai) : AttackAction(ai, "attack dalronn") {}
    bool Execute(Event event) override;
};

// AC Ai/Dungeon/UK/UKActions.h class IngvarDodgeSmashAction
class IngvarDodgeSmashAction : public MovementAction
{
public:
    IngvarDodgeSmashAction(PlayerbotAI* ai) : MovementAction(ai, "ingvar dodge smash") {}
    bool Execute(Event event) override;
    bool isUseful() override;
};

// AC Ai/Dungeon/UK/UKActions.h class IngvarSmashReturnAction
class IngvarSmashReturnAction : public MovementAction
{
public:
    IngvarSmashReturnAction(PlayerbotAI* ai) : MovementAction(ai, "ingvar smash return") {}
    bool Execute(Event event) override;
    bool isUseful() override;
};

// 5.4.8 fork addition (not in AC): Dark Smash 42723 also stuns and hits every enemy within 200 yards (SpellEffect.dbc
// effects 1 and 2: aura 12 MOD_STUN and 1749 Shadow, radius index 22 = 200 yd), so dodging the cone is not enough: for
// the stun the tank can neither block, parry nor be healed, and Woe Strike and melee land in full. The tank uses one
// damage cooldown that works while stunned before the smash lands; the next smash gets the next cooldown.
class IngvarBraceAction : public Action
{
public:
    IngvarBraceAction(PlayerbotAI* ai) : Action(ai, "ingvar brace") {}
    bool Execute(Event event) override;
    bool isUseful() override;
};

#endif
