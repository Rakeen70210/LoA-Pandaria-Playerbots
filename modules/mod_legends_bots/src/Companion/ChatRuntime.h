#ifndef LOA_LEGENDS_COMPANION_CHAT_RUNTIME_H
#define LOA_LEGENDS_COMPANION_CHAT_RUNTIME_H

// Companion chat and journal, world side (doc/Companion-Chat-Design.md).
//
// Chat: a summoned companion hears chat as a player in its place would. Lines it
// answers become a scene of queue rows in legends_companion_chat; the chat bridge
// (contrib/companion-chat-bridge) writes the answers, and this side delivers them
// in the channel the line came from, in scene order. Commands from a companion's
// owner stay playerbots commands (Talk.h).
//
// Journal: while a companion is summoned, what it and its owner live through is
// written to legends_companion_journal (Journal.h).
//
// Threads: chat hooks and game event hooks only copy small values into inboxes
// under a mutex; everything else, including all database access, runs on the
// world thread after the map update.

#include "Journal.h"
#include "LookupRuntime.h"
#include "Runtime.h"
#include "Talk.h"

#include "CellImpl.h"
#include "Channel.h"
#include "ChannelMgr.h"
#include "ChatTriggerContext.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Guild.h"
#include "GuildMgr.h"
#include "ObjectMgr.h"
#include "QuestDef.h"

#include <atomic>
#include <cstdio>
#include <ctime>
#include <deque>
#include <list>
#include <set>
#include <string>
#include <unordered_set>

namespace LegendsBots::Companion
{
class Chat
{
public:
    explicit Chat(Runtime& companions) : Companions(companions), Facts(companions) { }

    // World thread.
    void Configure(bool enabled)
    {
        ChatSwitch = enabled && sConfigMgr->GetBoolDefault("LegendsBots.Companion", false) &&
            sConfigMgr->GetBoolDefault("LegendsBots.CompanionChat", false);
        JournalSwitch = enabled && sConfigMgr->GetBoolDefault("LegendsBots.Companion", false) &&
            sConfigMgr->GetBoolDefault("LegendsBots.CompanionJournal", false);
        Strangers = sConfigMgr->GetBoolDefault("LegendsBots.CompanionChat.Strangers", true);
        SceneSize = std::clamp<uint32>(sConfigMgr->GetIntDefault("LegendsBots.CompanionChat.SceneSize", 3), 1, 5);
        Timeout = std::chrono::milliseconds(std::clamp<int32>(
            sConfigMgr->GetIntDefault("LegendsBots.CompanionChat.TimeoutMs", 20000), 2000, 120000));
        Limits.Configure({std::chrono::milliseconds(std::clamp<int32>(
                sConfigMgr->GetIntDefault("LegendsBots.CompanionChat.CooldownMs", 3000), 0, 600000)),
            uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("LegendsBots.CompanionChat.HourlyLimit", 60), 1, 10000)),
            uint32(std::clamp<int32>(sConfigMgr->GetIntDefault("LegendsBots.CompanionChat.GlobalLimit", 32), 1, 1000))});
        Facts.Configure(ChatSwitch, enabled && sConfigMgr->GetBoolDefault("LegendsBots.Companion", false));
        std::lock_guard<std::mutex> lock(InboxMutex);
        if (!ChatSwitch)
            Heard.clear();
        if (!JournalSwitch)
            Happenings.clear();
        char const* storage = Companions.HaveChat() ? "" : " (CompanionChat storage not installed: inactive)";
        TC_LOG_INFO("server.loading", "mod_legends_bots: companion chat %s (realm lookups %s, actions %s), journal %s%s; companion errands %s",
            ChatSwitch ? "enabled" : "disabled", Facts.On() ? "on" : "off", Facts.ActionsOn() ? "on" : "off", JournalSwitch ? "enabled" : "disabled",
            (ChatSwitch || JournalSwitch) ? storage : "", Facts.TendingOn() ? "on" : "off");
    }

    // World thread, after Runtime::Startup.
    void Startup()
    {
        // The chat trigger names playerbots matches commands against (ExternalEventHelper).
        for (auto const& name : ChatTriggerContext().supports())
            Triggers.insert(Talk::Lower(name));
        // Scenes are identified across restarts by start time and a counter.
        NextScene = uint64(time(nullptr)) << 20;
        if (Companions.HaveChat())
            CharacterDatabase.DirectExecute("DELETE FROM legends_companion_chat"); // nobody waits for these any more
        TC_LOG_INFO("server.loading", "mod_legends_bots: companion chat storage %s, %u chat trigger names",
            Companions.HaveChat() ? "installed" : "missing", uint32(Triggers.size()));
        if (Companions.HaveChat())
            Facts.Startup();
    }

    // Conversation claim (ChatTextHandlers::Conversation): true when a real player's
    // `text` to active companion `bot` is conversation, so playerbots neither parses it
    // as a command nor sends a canned reply; companion chat answers it or stays silent.
    // Only the owner's commands stay commands. Pure and thread-safe: it runs on the
    // thread that hands the line to the bot.
    bool Claim(Player* speaker, Player* bot, uint32 type, std::string const& text)
    {
        if (!ChatOn() || !speaker || !bot || speaker == bot || type == CHAT_MSG_ADDON || type == CHAT_MSG_SYSTEM ||
            !Human(speaker))
            return false;
        auto const pair = Companions.Pairing(bot->GetGUID());
        if (!pair || pair->binding.bot != bot->GetGUID())
            return false;
        return pair->owner != speaker->GetGUID() || (!Talk::Clean(text).empty() && !Command(text));
    }

    // Chat hooks (PlayerScript::OnChat). Exactly one destination is set, or none for say, yell and emote.
    void Hear(Player* speaker, uint32 type, uint32 lang, std::string const& text, Player* receiver, Group* group,
        Guild* guild, Channel* channel)
    {
        if (!ChatOn() || lang == LANG_ADDON || !speaker || !Human(speaker) || text.empty())
            return;
        Line line;
        line.speaker = speaker->GetGUID();
        line.type = type;
        line.text = text.substr(0, 512);
        if (receiver)
            line.receiver = receiver->GetGUID();
        if (group)
            line.group = group->GetGUID();
        if (guild)
            line.guild = speaker->GetGuildId();
        if (channel)
            line.channel = channel->GetName();
        std::lock_guard<std::mutex> lock(InboxMutex);
        if (Heard.size() < 256)
            Heard.push_back(std::move(line));
    }

    // Game event hooks: any thread. Only lines involving an active pair that is together are kept.
    void Kill(Player& killer, Creature& killed)
    {
        CreatureTemplate const* info = killed.GetCreatureTemplate();
        if (!info || info->type == CREATURE_TYPE_CRITTER)
            return;
        Happening happening;
        happening.entry = killed.GetEntry();
        happening.rank = uint8(info->rank);
        happening.kind = killed.IsDungeonBoss() || killed.isWorldBoss() ? Journal::Kind::Boss :
            info->rank == CREATURE_ELITE_RARE || info->rank == CREATURE_ELITE_RAREELITE ? Journal::Kind::Rare :
            Journal::Kind::Visit;
        Note(killer, std::move(happening));
    }

    void Died(Player& killed, Creature* creature, Player* player)
    {
        Happening happening;
        happening.kind = Journal::Kind::Death;
        if (creature)
            happening.entry = creature->GetEntry();
        if (player)
            happening.other = player->GetName();
        Note(killed, std::move(happening));
    }

    void Levelled(Player& player, uint8 oldLevel)
    {
        if (player.GetLevel() <= oldLevel || Companions.IsRaising(player.GetGUID()))
            return;
        Happening happening;
        happening.kind = Journal::Kind::Level;
        happening.entry = player.GetLevel();
        Note(player, std::move(happening));
    }

    void Rewarded(Player& player, Quest const& quest)
    {
        Happening happening;
        happening.kind = Journal::Kind::Visit;
        happening.quest = true;
        happening.entry = quest.GetQuestId();
        Note(player, std::move(happening));
    }

    void Dueled(Player& winner, Player& loser)
    {
        Happening win;
        win.kind = Journal::Kind::Duel;
        win.won = true;
        win.other = loser.GetName();
        Note(winner, std::move(win));
        Happening loss;
        loss.kind = Journal::Kind::Duel;
        loss.other = winner.GetName();
        Note(loser, std::move(loss));
    }

    // GroupScript: someone joined or left a party that holds an active pair.
    void Membership(Group& group, ObjectGuid member, bool joined)
    {
        if (!JournalOn())
            return;
        for (GroupReference* ref = group.GetFirstMember(); ref; ref = ref->next())
        {
            Player* owner = ref->GetSource();
            if (!owner)
                continue;
            auto const pair = Companions.Pairing(owner->GetGUID());
            if (!pair || pair->owner != owner->GetGUID() || member == pair->owner || member == pair->binding.bot)
                continue;
            Happening happening;
            happening.kind = Journal::Kind::Party;
            happening.pair = *pair;
            happening.member = member;
            happening.won = joined;
            std::lock_guard<std::mutex> lock(InboxMutex);
            if (Happenings.size() < 512)
                Happenings.push_back(std::move(happening));
        }
    }

    // World thread, after the map update.
    void Update()
    {
        auto const now = Clock::now();
        std::deque<Line> heard;
        std::deque<Happening> happenings;
        {
            std::lock_guard<std::mutex> lock(InboxMutex);
            heard.swap(Heard);
            happenings.swap(Happenings);
        }
        if (JournalOn() || !Trips.empty())
            Travel(happenings, now);
        for (auto& line : heard)
            if (ChatOn())
                Listen(line, now);
        if (!Scenes.empty() && now >= NextPoll)
        {
            NextPoll = now + std::chrono::milliseconds(500);
            Poll(now);
        }
        // Realm lookups for answers being written; their own poll and queries are asynchronous.
        Facts.Update(!Scenes.empty() && Companions.HaveChat());
    }

private:
    using Clock = std::chrono::steady_clock;

    struct Line
    {
        ObjectGuid speaker;
        uint32 type = 0;
        std::string text;
        ObjectGuid receiver;
        ObjectGuid group;
        uint32 guild = 0;
        std::string channel;
    };

    struct Happening
    {
        Pair pair;
        bool byCompanion = false;
        Journal::Kind kind = Journal::Kind::Visit;
        bool quest = false;
        bool won = false;
        uint8 rank = 0;
        uint32 entry = 0;
        std::string other;
        ObjectGuid member;
    };

    struct Member
    {
        Pair pair;
        std::string name;
        uint8 state = 0;
        std::string reply;
    };

    struct Scene
    {
        ObjectGuid speaker;
        Talk::Reach reach = Talk::Reach::Say;
        uint32 type = 0;
        ObjectGuid group;
        uint32 guild = 0;
        std::string channel;
        Clock::time_point deadline;
        Clock::time_point last;
        std::size_t next = 0;
        std::vector<Member> members;
    };

    struct Trip
    {
        Pair pair;
        Journal::Visit visit;
        Journal::Cap cap;
        Journal::CloseCall ownerCall;
        Journal::CloseCall botCall;
        std::string ownerFoe;
        std::string botFoe;
        uint32 zone = 0;
        uint32 area = 0;
        uint32 map = 0;
        uint32 instance = 0;
        bool fresh = false;  // nothing recorded yet in this binding epoch
        std::set<std::pair<uint8, uint32>> seen;
        Clock::time_point nextSweep{};
        Clock::time_point nextSight{};
    };

    bool ChatOn() const { return ChatSwitch && Companions.HaveChat() && sPlayerbotAIConfig->enabled; }
    bool JournalOn() const { return JournalSwitch && Companions.HaveChat(); }

    static bool Human(Player* player)
    {
        return player->GetSession() && !player->GetSession()->IsBot() && !GET_PLAYERBOT_AI(player);
    }

    bool Command(std::string const& text) const
    {
        if (Facts.ActionsOn() && Talk::ActionRequest(text))
            return false;
        return Talk::IsCommand(text, sPlayerbotAIConfig->commandPrefix, sPlayerbotAIConfig->commandSeparator,
            [this](std::string const& name) { return Triggers.count(name) != 0; });
    }

    // Owner and companion are both in the world, in one party, close together.
    static bool Together(Player& owner, Player& bot)
    {
        return owner.IsInWorld() && bot.IsInWorld() && owner.GetGroup() && owner.GetGroup() == bot.GetGroup() &&
            owner.IsInMap(&bot) && owner.IsWithinDistInMap(&bot, 100.0f);
    }

    void Note(Player& participant, Happening&& happening)
    {
        if (!JournalOn())
            return;
        auto const pair = Companions.Pairing(participant.GetGUID());
        if (!pair)
            return;
        bool const byCompanion = participant.GetGUID() == pair->binding.bot;
        Player* partner = ObjectAccessor::FindConnectedPlayer(byCompanion ? pair->owner : pair->binding.bot);
        if (!partner || !Together(byCompanion ? *partner : participant, byCompanion ? participant : *partner))
            return;
        // The companion's own quest turn-ins would count each quest twice.
        if (happening.quest && byCompanion)
            return;
        happening.pair = *pair;
        happening.byCompanion = byCompanion;
        std::lock_guard<std::mutex> lock(InboxMutex);
        if (Happenings.size() < 512)
            Happenings.push_back(std::move(happening));
    }

    // ---- Chat -------------------------------------------------------------------------------------

    static bool Reach(uint32 type, Talk::Reach& reach)
    {
        switch (type)
        {
            case CHAT_MSG_WHISPER: reach = Talk::Reach::Whisper; return true;
            case CHAT_MSG_PARTY: case CHAT_MSG_PARTY_LEADER: case CHAT_MSG_RAID: case CHAT_MSG_RAID_LEADER:
            case CHAT_MSG_RAID_WARNING: case CHAT_MSG_INSTANCE_CHAT: case CHAT_MSG_INSTANCE_CHAT_LEADER:
                reach = Talk::Reach::Group; return true;
            case CHAT_MSG_SAY: case CHAT_MSG_EMOTE: reach = Talk::Reach::Say; return true;
            case CHAT_MSG_YELL: reach = Talk::Reach::Yell; return true;
            case CHAT_MSG_GUILD: reach = Talk::Reach::Guild; return true;
            case CHAT_MSG_CHANNEL: reach = Talk::Reach::Channel; return true;
            default: return false;
        }
    }

    static char const* ChannelLabel(uint32 type)
    {
        switch (type)
        {
            case CHAT_MSG_WHISPER: return "whisper";
            case CHAT_MSG_PARTY: case CHAT_MSG_PARTY_LEADER: return "party";
            case CHAT_MSG_RAID: case CHAT_MSG_RAID_LEADER: case CHAT_MSG_RAID_WARNING: return "raid";
            case CHAT_MSG_INSTANCE_CHAT: case CHAT_MSG_INSTANCE_CHAT_LEADER: return "instance";
            case CHAT_MSG_SAY: return "say";
            case CHAT_MSG_EMOTE: return "emote";
            case CHAT_MSG_YELL: return "yell";
            case CHAT_MSG_GUILD: return "guild";
            default: return "channel";
        }
    }

    static float Range(uint32 type)
    {
        return sWorld->getFloatConfig(type == CHAT_MSG_YELL ? CONFIG_LISTEN_RANGE_YELL :
            type == CHAT_MSG_EMOTE ? CONFIG_LISTEN_RANGE_TEXTEMOTE : CONFIG_LISTEN_RANGE_SAY);
    }

    static Channel* FindChannel(Player& player, std::string const& name)
    {
        ChannelMgr* channels = ChannelMgr::forTeam(player.GetTeam());
        Channel* channel = channels && !name.empty() ? channels->GetChannel(name, &player, false) : nullptr;
        return channel && channel->HasMember(player.GetGUID()) ? channel : nullptr;
    }

    // Would `bot` hear this line?
    static bool Hears(Line const& line, Talk::Reach reach, Player& speaker, Player& bot)
    {
        if (reach != Talk::Reach::Whisper && bot.GetTeam() != speaker.GetTeam())
            return false;
        switch (reach)
        {
            case Talk::Reach::Whisper: return bot.GetGUID() == line.receiver;
            case Talk::Reach::Group:
                return line.group && ((bot.GetGroup() && bot.GetGroup()->GetGUID() == line.group) ||
                    (bot.GetOriginalGroup() && bot.GetOriginalGroup()->GetGUID() == line.group));
            case Talk::Reach::Say: case Talk::Reach::Yell:
                return speaker.IsInMap(&bot) && speaker.InSamePhase(&bot) &&
                    speaker.IsWithinDistInMap(&bot, Range(line.type));
            case Talk::Reach::Guild: return line.guild && bot.GetGuildId() == line.guild;
            case Talk::Reach::Channel: return FindChannel(bot, line.channel) != nullptr;
        }
        return false;
    }

    // Real players other than the speaker who read the line, by name (at most 6).
    static std::vector<std::string> Audience(Line const& line, Talk::Reach reach, Player& speaker, bool& any)
    {
        std::vector<std::string> names;
        any = false;
        auto add = [&](Player* player)
        {
            if (!player || player == &speaker || !Human(player))
                return;
            any = true;
            if (names.size() < 6)
                names.push_back(player->GetName());
        };
        switch (reach)
        {
            case Talk::Reach::Whisper: break;
            case Talk::Reach::Group:
                if (Group* group = speaker.GetGroup())
                    for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
                        add(ref->GetSource());
                break;
            case Talk::Reach::Say: case Talk::Reach::Yell:
            {
                std::list<Player*> nearby;
                speaker.GetPlayerListInGrid(nearby, Range(line.type));
                for (Player* player : nearby)
                    if (player->InSamePhase(&speaker))
                        add(player);
                break;
            }
            case Talk::Reach::Guild: case Talk::Reach::Channel:
                any = true; // many readers; none are named
                break;
        }
        return names;
    }

    void Listen(Line const& line, Clock::time_point now)
    {
        Talk::Reach reach;
        Player* speaker = ObjectAccessor::FindConnectedPlayer(line.speaker);
        if (!speaker || !speaker->IsInWorld() || !Reach(line.type, reach))
            return;
        std::string const text = Talk::Clean(line.text);
        if (text.empty())
            return;

        std::vector<Talk::Listener> listeners;
        std::vector<Member> candidates;
        for (Pair const& pair : Companions.Pairs())
        {
            Player* owner = ObjectAccessor::FindConnectedPlayer(pair.owner);
            Player* bot = owner ? Runtime::Managed(*owner, pair.binding.bot) : nullptr;
            if (!bot || !bot->IsInWorld() || bot == speaker || !Hears(line, reach, *speaker, *bot))
                continue;
            bool const owned = pair.owner == speaker->GetGUID();
            // Only a companion's owner gives it commands; those stay commands.
            if ((owned && Command(line.text)) || (!owned && !Strangers))
                continue;
            listeners.push_back({bot->GetName(), owned});
            candidates.push_back({pair, bot->GetName()});
        }
        if (listeners.empty())
            return;
        bool othersHear = false;
        std::vector<std::string> const audience = Audience(line, reach, *speaker, othersHear);
        auto const order = Talk::Responders(reach, text, listeners, othersHear, SceneSize);
        if (order.empty() || !Limits.Allow(speaker->GetGUID().GetRawValue(), now))
            return;

        Scene scene;
        scene.speaker = speaker->GetGUID();
        scene.reach = reach;
        scene.type = line.type;
        scene.group = line.group;
        scene.guild = line.guild;
        scene.channel = line.channel;
        for (std::size_t index : order)
            scene.members.push_back(candidates[index]);
        // Each answer's time from now: later companions wait for earlier ones, and a companion whose
        // personality the bridge has not written yet gets as long again for that first.
        std::vector<int64> within;
        int64 extra = 0;
        for (std::size_t seq = 0; seq < scene.members.size(); ++seq)
        {
            if (!HasPersona(scene.members[seq].pair.binding.bot.GetCounter()))
                extra += Timeout.count();
            within.push_back(Timeout.count() + Timeout.count() / 2 * int64(seq) + extra);
        }
        scene.deadline = now + std::chrono::milliseconds(within.back());
        uint64 const id = ++NextScene;

        std::vector<std::string> names;
        for (auto const& member : scene.members)
            names.push_back(member.name);
        std::string const label = reach == Talk::Reach::Channel ? "channel:" + line.channel : ChannelLabel(line.type);
        std::string zone = ZoneName(speaker->GetZoneId());
        std::string const area = AreaName(speaker->GetAreaId());
        std::string place = area.empty() || area == zone ? zone : area + ", " + zone;
        std::string speakerName = speaker->GetName();
        std::string escapedText = text;
        std::string escapedLabel = label;
        CharacterDatabase.EscapeString(place);
        CharacterDatabase.EscapeString(speakerName);
        CharacterDatabase.EscapeString(escapedText);
        CharacterDatabase.EscapeString(escapedLabel);
        auto tx = CharacterDatabase.BeginTransaction();
        for (std::size_t seq = 0; seq < scene.members.size(); ++seq)
        {
            Member const& member = scene.members[seq];
            std::string context = Context(*speaker, member, label, audience, names, seq, within[seq]);
            CharacterDatabase.EscapeString(context);
            bool const owned = member.pair.owner == speaker->GetGUID();
            tx->PAppend("INSERT INTO legends_companion_chat (scene,seq,generation,memory_epoch,bot_guid,speaker_guid,"
                "speaker_name,owner_speaking,channel,private,zone_id,place,text,context) SELECT " UI64FMTD ",%u,"
                "generation,memory_epoch,%u,%u,'%s',%u,'%s',%u,%u,'%s','%s','%s' FROM legends_companion_binding "
                "WHERE generation=" UI64FMTD " AND memory_epoch=" UI64FMTD " AND bot_guid=%u",
                id, uint32(seq), member.pair.binding.bot.GetCounter(), speaker->GetGUID().GetCounter(),
                speakerName.c_str(), owned ? 1u : 0u, escapedLabel.c_str(), reach == Talk::Reach::Whisper ? 1u : 0u,
                speaker->GetZoneId(), place.c_str(), escapedText.c_str(), context.c_str(),
                member.pair.binding.generation, member.pair.binding.epoch, member.pair.binding.bot.GetCounter());
        }
        CharacterDatabase.CommitTransaction(tx);
        Limits.Start(speaker->GetGUID().GetRawValue(), now);
        Scenes.emplace(id, std::move(scene));
    }

    // The bridge writes a companion's personality before its first answer; until then that takes longer.
    bool HasPersona(uint32 bot)
    {
        if (Personas.count(bot))
            return true;
        if (!CharacterDatabase.PQuery("SELECT 1 FROM legends_companion_persona WHERE bot_guid=%u", bot))
            return false;
        Personas.insert(bot);
        return true;
    }

    void Poll(Clock::time_point now)
    {
        std::string ids;
        for (auto const& [id, scene] : Scenes)
            ids += (ids.empty() ? "" : ",") + std::to_string(id);
        if (auto result = CharacterDatabase.PQuery("SELECT scene,seq,state,reply FROM legends_companion_chat "
                "WHERE scene IN (%s) AND state>=2", ids.c_str()))
        {
            do
            {
                Field* fields = result->Fetch();
                auto it = Scenes.find(fields[0].GetUInt64());
                uint8 const seq = fields[1].GetUInt8();
                if (it == Scenes.end() || seq >= it->second.members.size())
                    continue;
                Member& member = it->second.members[seq];
                member.state = fields[2].GetUInt8();
                member.reply = fields[3].GetString();
            } while (result->NextRow());
        }
        for (auto it = Scenes.begin(); it != Scenes.end(); )
        {
            uint64 const id = it->first;
            Scene& scene = it->second;
            while (scene.next < scene.members.size())
            {
                Member& member = scene.members[scene.next];
                if (member.state == 3)
                {
                    CharacterDatabase.PExecute("DELETE FROM legends_companion_chat WHERE scene=" UI64FMTD " AND seq=%u", id,
                        uint32(scene.next));
                    ++scene.next;
                    continue;
                }
                if (member.state != 2 || (scene.next && now < scene.last + std::chrono::milliseconds(1500)))
                    break;
                Deliver(id, scene, member);
                scene.last = now;
                ++scene.next;
            }
            bool const done = scene.next >= scene.members.size();
            if (done || now >= scene.deadline)
            {
                if (!done)
                    CharacterDatabase.PExecute("DELETE FROM legends_companion_chat WHERE scene=" UI64FMTD, id);
                Limits.Finish(scene.speaker.GetRawValue());
                it = Scenes.erase(it);
            }
            else
                ++it;
        }
    }

    // Send one answer where the line came from, if everyone is still there, and keep it in the history.
    void Deliver(uint64 id, Scene const& scene, Member const& member)
    {
        uint32 const seq = uint32(&member - scene.members.data());
        Player* speaker = ObjectAccessor::FindConnectedPlayer(scene.speaker);
        Player* owner = ObjectAccessor::FindConnectedPlayer(member.pair.owner);
        Player* bot = owner ? Runtime::Managed(*owner, member.pair.binding.bot) : nullptr;
        auto const current = Companions.Pairing(member.pair.binding.bot);
        std::string text = bot ? Talk::Sanitise(member.reply, bot->GetName(), sPlayerbotAIConfig->commandPrefix) : "";
        bool sent = false;
        if (speaker && speaker->IsInWorld() && bot && bot->IsInWorld() && current &&
            current->binding.generation == member.pair.binding.generation &&
            current->binding.epoch == member.pair.binding.epoch && !text.empty())
        {
            Language const spoken = bot->GetTeam() == ALLIANCE ? LANG_COMMON : LANG_ORCISH;
            switch (scene.reach)
            {
                case Talk::Reach::Whisper:
                    bot->Whisper(text, LANG_UNIVERSAL, speaker);
                    sent = true;
                    break;
                case Talk::Reach::Group:
                {
                    Group* group = bot->GetGroup();
                    if (!group || group->GetGUID() != scene.group)
                        group = bot->GetOriginalGroup();
                    if (!group || group->GetGUID() != scene.group)
                        break;
                    ChatMsg const type = scene.type == CHAT_MSG_PARTY || scene.type == CHAT_MSG_PARTY_LEADER ? CHAT_MSG_PARTY :
                        scene.type == CHAT_MSG_INSTANCE_CHAT || scene.type == CHAT_MSG_INSTANCE_CHAT_LEADER ?
                        CHAT_MSG_INSTANCE_CHAT : CHAT_MSG_RAID;
                    WorldPacket data;
                    ChatHandler::BuildChatPacket(data, type, LANG_UNIVERSAL, bot, nullptr, text);
                    group->BroadcastChat(&data, bot->GetGUID(),
                        type == CHAT_MSG_PARTY ? int32(group->GetMemberGroup(bot->GetGUID())) : -1);
                    sent = true;
                    break;
                }
                case Talk::Reach::Say:
                    bot->Say(text, spoken);
                    sent = true;
                    break;
                case Talk::Reach::Yell:
                    bot->Yell(text, spoken);
                    sent = true;
                    break;
                case Talk::Reach::Guild:
                    if (Guild* guild = bot->GetGuildId() == scene.guild ? sGuildMgr->GetGuildById(scene.guild) : nullptr)
                    {
                        guild->BroadcastToGuild(bot->GetSession(), false, text, LANG_UNIVERSAL);
                        sent = true;
                    }
                    break;
                case Talk::Reach::Channel:
                    if (Channel* channel = FindChannel(*bot, scene.channel))
                    {
                        channel->Say(bot->GetGUID(), text, LANG_UNIVERSAL);
                        sent = true;
                    }
                    break;
            }
        }
        auto tx = CharacterDatabase.BeginTransaction();
        if (sent)
        {
            CharacterDatabase.EscapeString(text);
            // Kept only while the binding epoch the line was asked in still exists.
            tx->PAppend("INSERT INTO legends_companion_chat_line (generation,memory_epoch,zone_id,place,speaker_guid,"
                "speaker_name,owner_speaking,channel,private,text,reply,tokens) SELECT q.generation,q.memory_epoch,q.zone_id,"
                "q.place,q.speaker_guid,q.speaker_name,q.owner_speaking,q.channel,q.private,q.text,'%s',q.tokens "
                "FROM legends_companion_chat q JOIN legends_companion_binding b ON b.generation=q.generation "
                "AND b.memory_epoch=q.memory_epoch WHERE q.scene=" UI64FMTD " AND q.seq=%u AND q.state=2",
                text.c_str(), id, seq);
        }
        tx->PAppend("DELETE FROM legends_companion_chat WHERE scene=" UI64FMTD " AND seq=%u", id, seq);
        CharacterDatabase.CommitTransaction(tx);
    }

    // ---- Context for the bridge (live state only, never stored in the history) ---------------------

    static std::string Json(std::string const& text)
    {
        std::string out = "\"";
        for (char c : text)
        {
            unsigned char const u = static_cast<unsigned char>(c);
            if (c == '"' || c == '\\')
                out += '\\', out += c;
            else if (u < 32)
            {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", u);
                out += buffer;
            }
            else
                out += c;
        }
        return out + "\"";
    }

    static std::string Race(uint8 race)
    {
        ChrRacesEntry const* entry = sChrRacesStore.LookupEntry(race);
        return entry && entry->name ? entry->name : "";
    }

    static std::string ClassOf(uint8 cls)
    {
        ChrClassesEntry const* entry = sChrClassesStore.LookupEntry(cls);
        return entry && entry->name ? entry->name : "";
    }

    static std::string Person(Player& player)
    {
        return "{\"name\":" + Json(player.GetName()) + ",\"race\":" + Json(Race(player.GetRace())) + ",\"class\":" +
            Json(ClassOf(player.GetClass())) + ",\"gender\":" + Json(player.GetGender() == GENDER_FEMALE ? "female" : "male") +
            ",\"level\":" + std::to_string(player.GetLevel()) + ",\"health\":" + std::to_string(uint32(player.GetHealthPct())) +
            ",\"combat\":" + (player.IsInCombat() ? "true" : "false") + ",\"alive\":" + (player.IsAlive() ? "true" : "false") + "}";
    }

    std::string Context(Player& speaker, Member const& member, std::string const& channel,
        std::vector<std::string> const& audience, std::vector<std::string> const& scene, std::size_t position, int64 within) const
    {
        Player* owner = ObjectAccessor::FindConnectedPlayer(member.pair.owner);
        Player* bot = owner ? Runtime::Managed(*owner, member.pair.binding.bot) : nullptr;
        if (!owner || !bot)
            return "{}";
        ChrSpecializationEntry const* spec = bot->GetSpecialization() != SPEC_NONE ?
            sChrSpecializationStore.LookupEntry(uint32(bot->GetSpecialization())) : nullptr;
        std::string out = "{\"companion\":" + Person(*bot);
        out.insert(out.size() - 1, ",\"spec\":" + Json(spec && spec->Name ? spec->Name : "") + ",\"role\":" +
            Json(Roles::RoleName(Companions.ChosenRole(member.pair.owner))));
        out += ",\"owner\":" + Person(*owner);
        out += ",\"speaker\":" + (speaker.GetGUID() == owner->GetGUID() ? std::string("\"owner\"") : Person(speaker));
        out += ",\"lookups\":" + std::string(Facts.On() && speaker.GetGUID() == owner->GetGUID() ? "true" : "false");
        out += ",\"actions\":" + std::string(Facts.ActionsOn() && speaker.GetGUID() == owner->GetGUID() ? "true" : "false");
        // How long this answer may take from now before the scene gives up on it.
        out += ",\"within\":" + std::to_string(within);
        out += ",\"channel\":" + Json(channel);
        out += ",\"audience\":[";
        for (std::size_t i = 0; i < audience.size(); ++i)
            out += (i ? "," : "") + Json(audience[i]);
        out += "],\"scene\":{\"position\":" + std::to_string(position) + ",\"names\":[";
        for (std::size_t i = 0; i < scene.size(); ++i)
            out += (i ? "," : "") + Json(scene[i]);
        out += "]}";
        std::string const zone = ZoneName(bot->GetZoneId());
        out += ",\"place\":{\"zone\":" + Json(zone) + ",\"area\":" + Json(AreaName(bot->GetAreaId()));
        if (bot->GetMap()->Instanceable())
            out += ",\"instance\":" + Json(bot->GetMap()->GetMapName()) + ",\"heroic\":" +
                (bot->GetMap()->IsHeroic() ? "true" : "false");
        out += "}";
        time_t const clock = GameTime::GetGameTime();
        tm local{};
        localtime_r(&clock, &local);
        char when[32];
        std::strftime(when, sizeof(when), "%a %d %b %Y %H:%M", &local);
        out += ",\"time\":" + Json(when);
        out += ",\"party\":[";
        bool first = true;
        if (Group* group = bot->GetGroup())
            for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
            {
                Player* member = ref->GetSource();
                if (!member || member == bot || member == owner)
                    continue;
                out += std::string(first ? "" : ",") + "{\"name\":" + Json(member->GetName()) + ",\"race\":" +
                    Json(Race(member->GetRace())) + ",\"class\":" + Json(ClassOf(member->GetClass())) + ",\"level\":" +
                    std::to_string(member->GetLevel()) + ",\"bot\":" + (Human(member) ? "false" : "true") + "}";
                first = false;
            }
        out += "]}";
        return out;
    }

    // ---- Journal ----------------------------------------------------------------------------------

    static std::string ZoneName(uint32 id)
    {
        AreaTableEntry const* entry = id ? sAreaTableStore.LookupEntry(id) : nullptr;
        return entry && entry->area_name ? entry->area_name : "";
    }

    static std::string AreaName(uint32 id) { return ZoneName(id); }

    static std::string CreatureName(uint32 entry)
    {
        CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate(entry);
        return info ? info->Name : "an unknown foe";
    }

    static char const* RankName(uint8 rank)
    {
        return rank == CREATURE_ELITE_RAREELITE ? "a rare elite" : rank == CREATURE_ELITE_WORLDBOSS ? "a world boss" : "a rare";
    }

    // Start, keep or end the trip of every active pair.
    void Travel(std::deque<Happening>& happenings, Clock::time_point now)
    {
        std::map<ObjectGuid, Pair> active;
        if (JournalOn())
            for (Pair const& pair : Companions.Pairs())
                active.emplace(pair.owner, pair);
        for (auto it = Trips.begin(); it != Trips.end(); )
        {
            auto found = active.find(it->first);
            Binding const& had = it->second.pair.binding;
            bool const same = found != active.end() && found->second.binding.bot == had.bot &&
                found->second.binding.generation == had.generation && found->second.binding.epoch == had.epoch;
            if (same)
            {
                ++it;
                continue;
            }
            // A dismissal writes the visit so far; a forgotten epoch, or the journal switched off, keeps nothing.
            bool const forgotten = found != active.end() && found->second.binding.generation == had.generation;
            if (!forgotten && JournalOn())
                EndVisit(it->second, now);
            it = Trips.erase(it);
        }
        for (auto const& [owner, pair] : active)
            if (!Trips.count(owner))
                Begin(pair);
        for (auto& happening : happenings)
        {
            auto it = Trips.find(happening.pair.owner);
            if (it == Trips.end() || it->second.pair.binding.generation != happening.pair.binding.generation ||
                it->second.pair.binding.epoch != happening.pair.binding.epoch)
                continue;
            Record(it->second, happening, now);
        }
        for (auto& [owner, trip] : Trips)
            if (now >= trip.nextSweep)
            {
                trip.nextSweep = now + std::chrono::seconds(1);
                Sweep(trip, now);
            }
    }

    void Begin(Pair const& pair)
    {
        Trip& trip = Trips[pair.owner];
        trip.pair = pair;
        if (auto result = CharacterDatabase.PQuery("SELECT kind,subject_id FROM legends_companion_seen WHERE generation="
                UI64FMTD " AND memory_epoch=" UI64FMTD, pair.binding.generation, pair.binding.epoch))
            do
                trip.seen.emplace(result->Fetch()[0].GetUInt8(), result->Fetch()[1].GetUInt32());
            while (result->NextRow());
        trip.fresh = trip.seen.empty();
    }

    // First time for this binding epoch? Remembered across compactions in legends_companion_seen.
    bool First(Trip& trip, Journal::Kind kind, uint32 subject)
    {
        if (!trip.seen.emplace(uint8(kind), subject).second)
            return false;
        CharacterDatabase.PExecute("INSERT IGNORE INTO legends_companion_seen (generation,memory_epoch,kind,subject_id) "
            "SELECT generation,memory_epoch,%u,%u FROM legends_companion_binding WHERE generation=" UI64FMTD
            " AND memory_epoch=" UI64FMTD, uint32(kind), subject, trip.pair.binding.generation, trip.pair.binding.epoch);
        return true;
    }

    void Write(Trip& trip, Journal::Kind kind, uint32 subject, std::string text, Clock::time_point now)
    {
        if (text.empty() || !trip.cap.Take(now))
            return;
        text = Talk::Cap(text);
        std::string place = ZoneName(trip.zone);
        CharacterDatabase.EscapeString(text);
        CharacterDatabase.EscapeString(place);
        // Only the binding's current epoch can receive entries.
        CharacterDatabase.PExecute("INSERT INTO legends_companion_journal (generation,memory_epoch,zone_id,place,kind,"
            "subject_id,weight,text) SELECT generation,memory_epoch,%u,'%s',%u,%u,%u,'%s' FROM legends_companion_binding "
            "WHERE generation=" UI64FMTD " AND memory_epoch=" UI64FMTD, trip.zone, place.c_str(), uint32(kind), subject,
            uint32(Journal::Weight(kind)), text.c_str(), trip.pair.binding.generation, trip.pair.binding.epoch);
        trip.fresh = false;
    }

    void EndVisit(Trip& trip, Clock::time_point now)
    {
        if (trip.zone)
            Write(trip, Journal::Kind::Visit, trip.zone, trip.visit.Compose(now), now);
    }

    std::string OwnerName(Trip const& trip) const
    {
        std::string name;
        sCharacterCache->GetCharacterNameByGuid(trip.pair.owner, name);
        return name.empty() ? "your companion" : name;
    }

    void Record(Trip& trip, Happening const& happening, Clock::time_point now)
    {
        std::string const owner = OwnerName(trip);
        std::string const who = happening.byCompanion ? "You" : owner;
        switch (happening.kind)
        {
            case Journal::Kind::Visit:
                if (happening.quest)
                {
                    Quest const* quest = sObjectMgr->GetQuestTemplate(happening.entry);
                    if (quest)
                        trip.visit.Quest(quest->GetLogTitle());
                }
                else
                    trip.visit.Kill(CreatureName(happening.entry));
                break;
            case Journal::Kind::Boss:
                trip.visit.Kill(CreatureName(happening.entry));
                Write(trip, happening.kind, happening.entry, "You and " + owner + " defeated " +
                    CreatureName(happening.entry) + ".", now);
                break;
            case Journal::Kind::Rare:
                trip.visit.Kill(CreatureName(happening.entry));
                Write(trip, happening.kind, happening.entry, "You and " + owner + " killed " + CreatureName(happening.entry) +
                    ", " + RankName(happening.rank) + ".", now);
                break;
            case Journal::Kind::Death:
                trip.visit.Death();
                Write(trip, happening.kind, happening.entry, !happening.other.empty() ?
                    who + (happening.byCompanion ? " were killed by " : " was killed by ") + happening.other + " in a fight." :
                    who + " died to " + (happening.entry ? CreatureName(happening.entry) : std::string("a mishap")) + ".", now);
                break;
            case Journal::Kind::Level:
                Write(trip, happening.kind, happening.entry, who + " reached level " + std::to_string(happening.entry) + ".", now);
                break;
            case Journal::Kind::Duel:
                Write(trip, happening.kind, 0, who + (happening.won ? " won a duel against " : " lost a duel to ") +
                    happening.other + ".", now);
                break;
            case Journal::Kind::Party:
            {
                CharacterCacheEntry const* entry = sCharacterCache->GetCharacterCacheByGuid(happening.member);
                if (!entry)
                    break;
                std::string const cls = ClassOf(entry->Class);
                std::string text = entry->Name + " (" + Race(entry->Race) + " " + cls + ") " +
                    (happening.won ? "joined" : "left") + " the party.";
                Write(trip, happening.kind, happening.member.GetCounter(), text, now);
                break;
            }
            default:
                break;
        }
    }

    // Once a second: zone and area changes, visits, close calls; every few seconds, sightings.
    void Sweep(Trip& trip, Clock::time_point now)
    {
        Player* owner = ObjectAccessor::FindConnectedPlayer(trip.pair.owner);
        Player* bot = owner ? Runtime::Managed(*owner, trip.pair.binding.bot) : nullptr;
        if (!bot || !Together(*owner, *bot) || owner->IsBeingTeleported() || bot->IsBeingTeleported())
            return;
        uint32 const zone = owner->GetZoneId();
        uint32 const area = owner->GetAreaId();
        Map* map = owner->GetMap();
        if (zone && zone != trip.zone)
        {
            EndVisit(trip, now);
            bool const instance = map->Instanceable();
            bool const newInstance = instance && (map->GetId() != trip.map || map->GetInstanceId() != trip.instance);
            bool const fresh = trip.fresh;
            trip.zone = zone;
            trip.visit.Start(zone, ZoneName(zone), now);
            std::string const owned = OwnerName(trip);
            if (newInstance)
                Write(trip, Journal::Kind::Dungeon, map->GetId(), "You and " + owned + " entered " + map->GetMapName() +
                    (map->IsHeroic() ? " (Heroic)." : "."), now);
            else if (!instance && First(trip, Journal::Kind::FirstVisit, zone))
            {
                AreaTableEntry const* entry = sAreaTableStore.LookupEntry(zone);
                std::string const name = ZoneName(zone);
                Write(trip, Journal::Kind::FirstVisit, zone, fresh ? "Your journey with " + owned + " began in " + name + "." :
                    entry && (entry->Flags & AREA_FLAG_CAPITAL) ? "Your first visit to " + name + " with " + owned + "." :
                    "Your first time in " + name + " with " + owned + ".", now);
            }
        }
        else if (area != trip.area)
            trip.visit.Area(AreaName(area));
        trip.area = area;
        trip.map = map->GetId();
        trip.instance = map->GetInstanceId();
        if (trip.visit.Due(now))
        {
            EndVisit(trip, now);
            trip.visit.Start(zone, ZoneName(zone), now);
        }
        CloseCalls(trip, *owner, trip.ownerCall, trip.ownerFoe, OwnerName(trip), now);
        CloseCalls(trip, *bot, trip.botCall, trip.botFoe, "You", now);
        if (now >= trip.nextSight)
        {
            trip.nextSight = now + std::chrono::seconds(3);
            Sightings(trip, *bot, now);
        }
    }

    void CloseCalls(Trip& trip, Player& player, Journal::CloseCall& call, std::string& foe, std::string const& who,
        Clock::time_point now)
    {
        uint32 const pct = uint32(player.GetHealthPct());
        if (player.IsInCombat() && pct < Journal::CloseCallPct && foe.empty())
            if (Unit* victim = player.GetVictim())
                foe = victim->GetName();
        int const lowest = call.Update(pct, player.IsInCombat(), player.IsAlive());
        if (lowest >= 0)
            Write(trip, Journal::Kind::CloseCall, 0, "Close call: " + who + " dropped to " +
                std::to_string(lowest) + "% health" + (foe.empty() ? std::string() : " fighting " + foe) + ", and lived.", now);
        if (!player.IsInCombat())
            foe.clear();
    }

    struct NotableCreature
    {
        WorldObject const* origin;
        float range;
        bool operator()(Creature* creature) const
        {
            CreatureTemplate const* info = creature->GetCreatureTemplate();
            return info && creature->IsAlive() && !creature->IsPet() &&
                (info->rank == CREATURE_ELITE_RARE || info->rank == CREATURE_ELITE_RAREELITE ||
                 info->rank == CREATURE_ELITE_WORLDBOSS) && origin->IsWithinDistInMap(creature, range);
        }
    };

    void Sightings(Trip& trip, Player& bot, Clock::time_point now)
    {
        std::list<Creature*> found;
        NotableCreature check{&bot, 40.0f};
        Trinity::CreatureListSearcher<NotableCreature> searcher(&bot, found, check);
        bot.VisitNearbyGridObject(40.0f, searcher);
        for (Creature* creature : found)
            if (bot.IsWithinLOSInMap(creature) && First(trip, Journal::Kind::Sighting, creature->GetEntry()))
            {
                std::string const area = AreaName(bot.GetAreaId());
                Write(trip, Journal::Kind::Sighting, creature->GetEntry(), "You spotted " + CreatureName(creature->GetEntry()) +
                    ", " + RankName(uint8(creature->GetCreatureTemplate()->rank)) + (area.empty() ? "." : ", near " + area + "."),
                    now);
            }
    }

    Runtime& Companions;
    Lookups Facts;                          // world thread
    std::atomic<bool> ChatSwitch{false};    // read by claims on other threads
    std::atomic<bool> JournalSwitch{false};
    std::atomic<bool> Strangers{true};
    uint32 SceneSize = 3;
    std::chrono::milliseconds Timeout{20000};
    std::set<std::string> Triggers;     // built once at startup, then read-only
    Talk::Limiter Limits;               // world thread
    uint64 NextScene = 0;
    Clock::time_point NextPoll{};
    std::map<uint64, Scene> Scenes;     // world thread
    std::unordered_set<uint32> Personas; // world thread: pool characters known to have a personality
    std::map<ObjectGuid, Trip> Trips;   // world thread, by owner
    std::mutex InboxMutex;
    std::deque<Line> Heard;             // InboxMutex
    std::deque<Happening> Happenings;   // InboxMutex
};

class ChatEvents final : public PlayerScript
{
public:
    explicit ChatEvents(Chat& chat) : PlayerScript("LegendsCompanionChatEvents"), Service(chat) { }

    void OnChat(Player* player, uint32 type, uint32 lang, std::string& msg) override
    {
        if (type == CHAT_MSG_SAY || type == CHAT_MSG_YELL || type == CHAT_MSG_EMOTE)
            Service.Hear(player, type, lang, msg, nullptr, nullptr, nullptr, nullptr);
    }
    void OnChat(Player* player, uint32 type, uint32 lang, std::string& msg, Player* receiver) override
    {
        if (type == CHAT_MSG_WHISPER && receiver)
            Service.Hear(player, type, lang, msg, receiver, nullptr, nullptr, nullptr);
    }
    void OnChat(Player* player, uint32 type, uint32 lang, std::string& msg, Group* group) override
    {
        if (group)
            Service.Hear(player, type, lang, msg, nullptr, group, nullptr, nullptr);
    }
    void OnChat(Player* player, uint32 type, uint32 lang, std::string& msg, Guild* guild) override
    {
        if (guild && type == CHAT_MSG_GUILD)
            Service.Hear(player, type, lang, msg, nullptr, nullptr, guild, nullptr);
    }
    void OnChat(Player* player, uint32 type, uint32 lang, std::string& msg, Channel* channel) override
    {
        if (channel)
            Service.Hear(player, type, lang, msg, nullptr, nullptr, nullptr, channel);
    }

    void OnCreatureKill(Player* killer, Creature* killed) override { Service.Kill(*killer, *killed); }
    void OnPlayerKilledByCreature(Creature* killer, Player* killed) override { Service.Died(*killed, killer, nullptr); }
    void OnPVPKill(Player* killer, Player* killed) override { Service.Died(*killed, nullptr, killer); }
    void OnLevelChanged(Player* player, uint8 oldLevel) override { Service.Levelled(*player, oldLevel); }
    void OnQuestRewarded(Player* player, Quest const* quest) override
    {
        if (quest)
            Service.Rewarded(*player, *quest);
    }
    void OnDuelEnd(Player* winner, Player* loser, DuelCompleteType type) override
    {
        if (type == DUEL_WON && winner && loser)
            Service.Dueled(*winner, *loser);
    }

private:
    Chat& Service;
};

class ChatGroupEvents final : public GroupScript
{
public:
    explicit ChatGroupEvents(Chat& chat) : GroupScript("LegendsCompanionChatGroupEvents"), Service(chat) { }

    void OnAddMember(Group* group, ObjectGuid guid) override { Service.Membership(*group, guid, true); }
    void OnRemoveMember(Group* group, ObjectGuid guid, RemoveMethod, ObjectGuid, char const*) override
    {
        Service.Membership(*group, guid, false);
    }

private:
    Chat& Service;
};
}

#endif
