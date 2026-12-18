// g++ -std=c++17 -Wall -Wextra -o /tmp/test_legends_companion_chat contrib/playerbots/test_legends_companion_chat.cpp
#include "../../modules/mod_legends_bots/src/Companion/Journal.h"
#include "../../modules/mod_legends_bots/src/Companion/Talk.h"

#include <cassert>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

namespace T = LegendsBots::Companion::Talk;
namespace J = LegendsBots::Companion::Journal;
using namespace std::chrono_literals;

namespace
{
std::set<std::string> const Triggers = {"who", "follow", "stay", "co", "nc", "help", "attack", "tell", "talents",
    "move from group", "max dps", "summon", "release", "rti", "go", "cast", "s", "use", "repair"};

bool Command(std::string const& text, std::string const& prefix = "", std::string const& separator = "\\\\")
{
    return T::IsCommand(text, prefix, separator, [](std::string const& name) { return Triggers.count(name) != 0; });
}

std::vector<std::size_t> Answer(T::Reach reach, std::string const& text, std::vector<T::Listener> const& listeners,
    bool othersHear = false, std::size_t size = 3)
{
    return T::Responders(reach, text, listeners, othersHear, size);
}
}

int main()
{
    // Intake: commands stay commands.
    assert(Command("follow"));
    assert(Command("Follow"));
    assert(Command("  stay "));
    assert(Command("co ?"));
    assert(Command("co +dps"));
    assert(Command("who"));
    assert(Command("move from group now"));
    assert(Command("max dps"));
    assert(Command("tell me about Halfhill"));
    assert(Command("@tank follow"));
    assert(Command("#p follow"));
    assert(Command("d attack my target"));
    assert(Command("do something useful"));
    assert(Command("reset"));
    assert(Command("give me |cff1eff00|Hitem:2589:0|h[Linen Cloth]|h|r"));
    assert(Command("hello\\\\follow"));
    // ...except three or more words ending in a question mark.
    assert(!Command("who are you?"));
    assert(!Command("tell me about Halfhill?"));
    assert(!Command("do you like fish?"));
    assert(!Command("help me out here?"));
    // Playerbots only matches whole words, so these were never commands.
    assert(!Command("who?"));
    assert(!Command("help?"));
    // Not commands: conversation.
    assert(!Command("hello there"));
    assert(!Command("nice pull"));
    assert(!Command("lol"));
    assert(!Command("how are you holding up"));
    assert(!Command(""));
    // With a command prefix only prefixed lines are commands.
    assert(Command("!follow", "!"));
    assert(Command("!how are you?", "!"));
    assert(!Command("follow", "!"));
    // Sentences that only start with a one-word command are for the companion.
    assert(!Command("go to a vendor and sell stuff to clean up bag space"));
    assert(!Command("help me clean up my bags"));
    assert(Command("follow me to the inn please") && Command("stay here until I come back"));
    assert(!Command("repair your gear at the smith"));
    assert(Command("go 45,60") && Command("go Innkeeper Farley") && Command("follow me please") && Command("s gray"));
    assert(Command("cast mark of the wild") && Command("use the hearthstone now") && Command("attack my target"));
    assert(Command("move from group to the left") && Command("s all the gray junk"));
    assert(T::Sentence("go to the inn now") && !T::Sentence("go to inn") && !T::Sentence("cast mark of the wild"));
    assert(T::Question("are you ok?"));
    assert(!T::Question("ok?"));
    assert(!T::Question("are you ok"));
    assert(T::ActionRequest("equip the linen cloak please") && T::ActionRequest("Respec into Fury!") && T::ActionRequest("unequip helm"));
    assert(!T::ActionRequest("equip") && !T::ActionRequest("e linen cloak") && !T::ActionRequest("equip |cff1eff00|Hitem:2570:0|h[Linen Cloak]|h|r"));
    assert(!T::ActionRequest("talents spec fury") && !T::ActionRequest("please equip it"));

    // Clean: links become their shown text, escapes and control characters go.
    assert(T::Clean("seen |cff1eff00|Hitem:2589:0|h[Linen Cloth]|h|r anywhere?") == "seen [Linen Cloth] anywhere?");
    assert(T::Clean("|cffffff00|Hquest:26209:10|h[Murder Was The Case That They Gave Me]|h|r done") ==
        "[Murder Was The Case That They Gave Me] done");
    assert(T::Clean("a\tb\nc") == "a b c");
    assert(T::Clean("  many    spaces  ") == "many spaces");
    assert(T::Clean("pipe | alone") == "pipe alone");
    assert(T::Clean(std::string(400, 'x')).size() == T::MaxText);

    // Sanitise: plain text, no commands, links or labels; capped on a UTF-8 boundary.
    assert(T::Sanitise("Compabot: Lead the way.", "Compabot", "") == "Lead the way.");
    assert(T::Sanitise("\"Lead the way.\"", "Compabot", "") == "Lead the way.");
    assert(T::Sanitise(".gm on", "Compabot", "") == "gm on");
    assert(T::Sanitise("!!#@/follow", "Compabot", "") == "follow");
    assert(T::Sanitise("~follow", "Compabot", "~") == "follow");
    assert(T::Sanitise("a |cffff0000red|r word", "Compabot", "") == "a red word");
    assert(T::Sanitise("see |Hitem:6948|h[Hearthstone]|h now", "Compabot", "") == "see [Hearthstone] now");
    assert(T::Sanitise("a || b", "Compabot", "") == "a b");
    assert(T::Sanitise("line one\nline two", "Compabot", "") == "line one line two");
    assert(T::Sanitise("   ", "Compabot", "").empty());
    {
        std::string longer;
        for (int i = 0; i < 200; ++i)
            longer += "\xC3\xA9"; // é, two bytes each
        std::string const cut = T::Sanitise(longer, "Compabot", "");
        assert(cut.size() == 254);
        assert((static_cast<unsigned char>(cut.back()) & 0xC0) == 0x80);
    }

    // Addressing.
    std::vector<T::Listener> const party = {{"Compabot", true}, {"Otherbot", false}, {"Thirdbot", false}};
    // A whisper: the whispered companion.
    assert((Answer(T::Reach::Whisper, "hey", {{"Otherbot", false}}) == std::vector<std::size_t>{0}));
    // Named, in order of mention, any punctuation or case.
    assert((Answer(T::Reach::Group, "otherbot, and you COMPABOT's tea?", party) == std::vector<std::size_t>{1, 0}));
    // A group address: the speaker's own first, then the rest.
    assert((Answer(T::Reach::Group, "everyone ready?", party, true) == std::vector<std::size_t>{0, 1, 2}));
    assert((Answer(T::Reach::Group, "ready all", party, true) == std::vector<std::size_t>{0, 1, 2}));
    assert((Answer(T::Reach::Group, "ready all", party, true, 2) == std::vector<std::size_t>{0, 1}));
    assert((Answer(T::Reach::Group, "Thirdbot and everyone else", party, true) == std::vector<std::size_t>{2, 0, 1}));
    assert(Answer(T::Reach::Group, "we all know", party, true).empty());
    // Unaddressed: the speaker's own companion answers when no other real player hears.
    assert((Answer(T::Reach::Group, "nice pull", party, false) == std::vector<std::size_t>{0}));
    assert(Answer(T::Reach::Group, "nice pull", party, true).empty());
    assert(Answer(T::Reach::Group, "nice pull", {{"Otherbot", false}}, false).empty());
    assert((Answer(T::Reach::Say, "what a view", party, false) == std::vector<std::size_t>{0}));
    // Yell, guild and channels: only names count.
    assert(Answer(T::Reach::Yell, "everyone run", party, false).empty());
    assert(Answer(T::Reach::Channel, "anyone selling cloth", party, false).empty());
    assert((Answer(T::Reach::Channel, "compabot you there", party, true) == std::vector<std::size_t>{0}));
    assert((Answer(T::Reach::Guild, "otherbot hi", party, true) == std::vector<std::size_t>{1}));

    // Limiter: cooldown, one scene in flight per speaker, hourly cap, global cap.
    {
        T::Limiter limiter;
        limiter.Configure({3000ms, 3, 2});
        auto t = T::Limiter::Clock::time_point{} + 10h;
        assert(limiter.Allow(1, t));
        limiter.Start(1, t);
        assert(!limiter.Allow(1, t + 5s)); // in flight
        limiter.Finish(1);
        assert(!limiter.Allow(1, t + 1s)); // cooldown
        assert(limiter.Allow(1, t + 3s));
        limiter.Start(1, t + 3s);
        limiter.Finish(1);
        limiter.Start(1, t + 6s);
        limiter.Finish(1);
        assert(!limiter.Allow(1, t + 10s)); // three in the hour
        assert(limiter.Allow(1, t + 1h + 1s));
        limiter.Start(2, t);
        limiter.Start(3, t);
        assert(!limiter.Allow(4, t)); // global cap
        limiter.Finish(2);
        assert(limiter.Allow(4, t));
        assert(limiter.Busy() == 1);
    }

    // Journal: zone visits fold ordinary activity.
    {
        auto t = J::Clock::time_point{} + 100h;
        J::Visit visit;
        visit.Start(40, "Westfall", t);
        assert(visit.Compose(t + 1min).empty());
        for (int i = 0; i < 12; ++i)
            visit.Kill("Defias Thug");
        for (int i = 0; i < 9; ++i)
            visit.Kill("Harvest Watcher");
        for (int i = 0; i < 20; ++i)
            visit.Kill(i % 2 ? "Riverpaw Gnoll" : "Young Goretusk");
        for (int i = 0; i < 6; ++i)
            visit.Quest(i ? "Quest " + std::to_string(i) : "The Defias Brotherhood");
        visit.Death();
        visit.Area("Sentinel Hill");
        visit.Area("Moonbrook");
        visit.Area("Moonbrook");
        visit.Area("Westfall");
        assert(!visit.Due(t + 29min));
        assert(visit.Due(t + 30min));
        std::string const text = visit.Compose(t + 52min);
        assert(text == "Westfall, 52 minutes: 41 kills, mostly Defias Thug (12) and Young Goretusk (10); "
            "6 quests turned in, including The Defias Brotherhood, Quest 1 and Quest 2; 1 death; "
            "through Sentinel Hill and Moonbrook.");
        assert(text.size() <= T::MaxText);

        // A short visit with a kill still counts; a short empty one does not.
        J::Visit quick;
        quick.Start(12, "Elwynn Forest", t);
        assert(quick.Compose(t + 10min).empty());
        quick.Kill("Hogger");
        assert(quick.Compose(t + 1min) == "Elwynn Forest, 1 minute: 1 kill: Hogger.");

        // Very long names stay within one chat line.
        J::Visit wordy;
        wordy.Start(1, "Zone", t);
        for (int i = 0; i < 3; ++i)
            wordy.Quest(std::string(120, 'q'));
        wordy.Kill(std::string(120, 'k'));
        assert(wordy.Compose(t + 5min).size() <= T::MaxText);
    }

    // Journal: about 20 entries per rolling hour.
    {
        J::Cap cap(3);
        auto t = J::Clock::time_point{} + 100h;
        assert(cap.Take(t) && cap.Take(t + 1min) && cap.Take(t + 2min));
        assert(!cap.Take(t + 3min));
        assert(cap.Take(t + 1h + 1s));
    }

    // Journal: close calls are fights survived below 15% health.
    {
        J::CloseCall call;
        assert(call.Update(80, true, true) < 0);
        assert(call.Update(9, true, true) < 0);
        assert(call.Update(40, true, true) < 0);
        assert(call.Update(60, false, true) == 9);
        assert(call.Update(60, false, true) < 0);
        assert(call.Update(5, true, true) < 0);
        assert(call.Update(0, true, false) < 0); // died: not a close call
        assert(call.Update(100, false, true) < 0);
        assert(call.Update(20, true, true) < 0);
        assert(call.Update(20, false, true) < 0);
    }
    assert(J::Weight(J::Kind::Boss) > J::Weight(J::Kind::Visit));

    std::puts("companion chat policy: ok");
    return 0;
}
