/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU GPL v2 license, you may redistribute it
 * and/or modify it under version 2 of the License, or (at your option), any later version.
 */

#include "ChatCommandTrigger.h"

#include "Event.h"
#include "Playerbots.h"

ChatCommandTrigger::ChatCommandTrigger(PlayerbotAI* botAI, std::string const command)
    : Trigger(botAI, command), triggered(false), owner(nullptr)
{
}

void ChatCommandTrigger::ExternalEvent(std::string const paramName, Player* eventPlayer)
{
    param = paramName;
    owner = eventPlayer;
    recruitment.reset();
    triggered = true;
}

void ChatCommandTrigger::QueueRecruitment(std::string const& paramName,
    std::shared_ptr<LfgRecruitmentRequest const> const& request)
{
    ExternalEvent(paramName, nullptr);
    recruitment = request;
}

Event ChatCommandTrigger::Check()
{
    if (!triggered)
        return Event();

    return Event(getName(), param, owner, recruitment);
}

void ChatCommandTrigger::Reset()
{
    triggered = false;
    recruitment.reset();
}
