/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU GPL v2 license, you may redistribute it
 * and/or modify it under version 2 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_EVENT_H
#define _PLAYERBOT_EVENT_H

#include "WorldPacket.h"

#include <memory>

class ObjectGuid;
class Player;
struct LfgRecruitmentRequest;

class Event
{
public:
    Event(Event const&) = default;
    Event() {}
    Event(std::string const source) : source(source) {}
    Event(std::string const source, std::string const param, Player* owner = nullptr,
        std::shared_ptr<LfgRecruitmentRequest const> recruitment = {})
        : source(source), param(param), owner(owner), recruitment(std::move(recruitment))
    {
    }
    Event(std::string const source, WorldPacket& packet, Player* owner = nullptr)
        : source(source), packet(packet), owner(owner)
    {
    }
    Event(std::string const source, ObjectGuid object, Player* owner = nullptr);
    virtual ~Event() {}

    std::string const GetSource() { return source; }
    std::string const getParam() { return param; }
    WorldPacket& getPacket() { return packet; }
    ObjectGuid getObject();
    Player* getOwner() { return owner; }
    std::shared_ptr<LfgRecruitmentRequest const> const& GetRecruitment() const { return recruitment; }
    bool operator!() const { return source.empty(); }

protected:
    std::string source;
    std::string param;
    WorldPacket packet;
    Player* owner = nullptr;
    std::shared_ptr<LfgRecruitmentRequest const> recruitment;
};

#endif
