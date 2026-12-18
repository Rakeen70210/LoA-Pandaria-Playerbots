// g++ -std=c++17 -Wall -Wextra -o /tmp/test_legends_companion_lookup contrib/playerbots/test_legends_companion_lookup.cpp
#include "../../modules/mod_legends_bots/src/Companion/Act.h"
#include "../../modules/mod_legends_bots/src/Companion/Lookup.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace L = LegendsBots::Companion::Lookup;
namespace A = LegendsBots::Companion::Act;

int main()
{
    // Kinds the bridge may send; only the first five need a name.
    assert(L::ParseAsk("spell") == L::Ask::Spell);
    assert(L::ParseAsk("my_gear") == L::Ask::MyGear);
    assert(L::ParseAsk("me") == L::Ask::Me && !L::NeedsName(L::Ask::Me) && L::ValidQuery(L::Ask::Me, ""));
    assert(A::SellWhat("junk") == A::Sell::Junk && A::SellWhat("the grey stuff") == A::Sell::Junk && A::SellWhat("") == A::Sell::Junk);
    assert(A::SellWhat("spare gear") == A::Sell::Spare && A::SellWhat("everything you don't need") == A::Sell::Spare);
    assert(A::SellWhat("Worn Battleaxe") == A::Sell::Named && A::SellWhat("linen cloth") == A::Sell::Named);
    assert(A::UselessWeapon(1, 2, 2) && !A::UselessWeapon(3, 2, 2) && !A::UselessWeapon(1, 2, 1) && !A::UselessWeapon(1, 4, 2));
    assert(L::ParseAsk("sell") == L::Ask::Sell && L::IsAction(L::Ask::Sell) && L::IsAction(L::Ask::SellConfirmed) && L::IsAction(L::Ask::Repair));
    assert(L::ValidQuery(L::Ask::Sell, "") && L::ValidQuery(L::Ask::Repair, "") && L::ValidQuery(L::Ask::SellConfirmed, "spare"));
    assert(L::ParseAsk("specs") == L::Ask::Specs && !L::NeedsName(L::Ask::Specs) && !L::IsAction(L::Ask::Specs) && L::ValidQuery(L::Ask::Specs, ""));
    assert(!L::ParseAsk("SPELL"));
    assert(!L::ParseAsk("drop table"));
    assert(L::NeedsName(L::Ask::Zone) && !L::NeedsName(L::Ask::Next));
    assert(L::ValidQuery(L::Ask::Spell, "Ice Block"));
    assert(!L::ValidQuery(L::Ask::Spell, "  "));
    assert(!L::ValidQuery(L::Ask::Item, "|cff0070dd|Hitem:2589|h[Linen]|h|r"));
    assert(!L::ValidQuery(L::Ask::Npc, "line\nbreak"));
    assert(!L::ValidQuery(L::Ask::Quest, std::string(101, 'a')));
    assert(L::ValidQuery(L::Ask::Next, ""));

    // Names as people type them.
    assert(L::Key("Kardris' Toxic Totem") == "kardris toxic totem");
    assert(L::Key("kardris\xE2\x80\x99 toxic  totem") == "kardris toxic totem");
    assert(L::Key("Gina Mudclaw <The Tillers Quartermaster>") == "gina mudclaw the tillers quartermaster");
    assert(L::Key("Lor'themar") == "lorthemar");
    assert(L::Key("Hogger's Claw") == "hogger claw");
    assert(L::Key("Kardris\xE2\x80\x99s Totem") == "kardris totem");
    assert(L::Key("Shado-Pan") == "shado pan");
    auto const query = L::Words("the Tillers quartermaster");
    assert(L::Score(query, "The Tillers Quartermaster") == 0u);
    assert(L::Score(L::Words("tillers quartermaster"), "The Tillers Quartermaster").value() > 0u);
    assert(!L::Score(L::Words("tillers vendor"), "The Tillers Quartermaster"));
    assert(!L::Score(L::Words("the"), "The Tillers"));
    // Closer names score lower (better).
    auto const block = L::Words("ice block");
    assert(*L::Score(block, "Ice Block") < *L::Score(block, "Glyph of Ice Block"));
    assert(*L::Score(L::Words("where is hogger"), "Hogger") < *L::Score(L::Words("hogger"), "Hogger's Claw"));

    // Numbers, distances, directions.
    assert(L::Duration(0) == "none");
    assert(L::Duration(1500) == "1.5 sec");
    assert(L::Duration(10000) == "10 sec");
    assert(L::Duration(300000) == "5 min");
    assert(L::Duration(90000) == "1.5 min");
    assert(L::Duration(3600000) == "1 hour");
    assert(L::Duration(5400000) == "1.5 hours");
    assert(std::string(L::Direction(0, 0, 10, 0)) == "north");
    assert(std::string(L::Direction(0, 0, 0, 10)) == "west");
    assert(std::string(L::Direction(0, 0, 0, -10)) == "east");
    assert(std::string(L::Direction(0, 0, -10, -10)) == "south-east");
    assert(std::string(L::Direction(0, 0, 10, 10)) == "north-west");
    assert(L::Away(0, 0, 5, 5) == "right here");
    assert(L::Away(0, 0, 41, 0) == "about 40 yards north");
    assert(L::Away(0, 0, 0, -1234) == "about 1230 yards east");
    assert(L::MapPoint(53.24f, 51.56f) == "53.2, 51.6");

    // Quest level band ignores scaled quests and outliers.
    assert(L::LevelBand({}) == "");
    assert(L::LevelBand({-1, 0}) == "");
    assert(L::LevelBand({87, 87, 87, 88, 88, 88, 87, 88, 60, 90}) == "87-88");
    assert(L::LevelBand({10}) == "10");

    assert(L::List({}) == "");
    assert(L::List({"a"}) == "a");
    assert(L::List({"a", "b"}) == "a and b");
    assert(L::List({"a", "b", "c"}) == "a, b and c");
    assert(L::List({"a", "b", "c", "d", "e"}) == "a, b, c and 2 more");

    std::string const longText = "First sentence here. Second sentence is much longer than the first one is.";
    assert(L::Clip(longText, 200) == longText);
    assert(L::Clip(longText, 40) == "First sentence here. ...");
    std::string const utf = "Caf\xC3\xA9 caf\xC3\xA9 caf\xC3\xA9 caf\xC3\xA9";
    std::string const clipped = L::Clip(utf, 9);
    assert(clipped.find("\xC3 ") == std::string::npos);

    assert(L::Gain(112.0f, 100.0f) == "+12%");
    assert(L::Gain(97.0f, 100.0f) == "-3%");
    assert(L::Gain(50.0f, 0.0f) == "new");
    assert(L::Gain(354.0f, 1.0f) == "far better" && L::Gain(1.0f, 100.0f) == "far worse");

    // Actions: kinds, names and confirmations.
    assert(L::ParseAsk("bags") == L::Ask::Bags && L::IsAction(L::Ask::Bags) && !L::NeedsName(L::Ask::Bags));
    assert(L::ParseAsk("respec_ok") == L::Ask::RespecConfirmed && L::NeedsName(L::Ask::RespecConfirmed));
    assert(L::ParseAsk("unequip") == L::Ask::Unequip && !L::IsAction(L::Ask::Me));
    assert(!L::ValidQuery(L::Ask::Equip, " "));
    std::vector<std::string> const warrior = {"Arms", "Fury", "Protection"};
    assert(A::MatchName(warrior, "fury") == 1);
    assert(A::MatchName(warrior, "Fury spec") == 1);
    assert(A::MatchName(warrior, "into prot") == 2);
    assert(A::MatchName(warrior, "pr") == -1);
    assert(A::MatchName(warrior, "holy") == -1);
    assert(A::MatchName(warrior, "spec") == -1);
    std::vector<std::string> const hunter = {"Beast Mastery", "Marksmanship", "Survival"};
    assert(A::MatchName(hunter, "bm") == 0 && A::MatchName(hunter, "beast") == 0 && A::MatchName(hunter, "MM") == 1);
    std::vector<std::string> const priest = {"Discipline", "Holy", "Shadow"};
    assert(A::MatchName(priest, "disc") == 0 && A::MatchName(priest, "shadow priest") == -1);
    std::vector<std::string> const twins = {"Frost", "Frostfire"};
    assert(A::MatchName(twins, "frost") == 0 && A::MatchName(twins, "fros") == -2);
    assert(A::RoleWord("tank") == 3 && A::RoleWord("a healer") == 1 && A::RoleWord("dps") == 2 && A::RoleWord("fury") == 0);
    assert(A::SlotWord("your cloak") == 14 && A::SlotWord("helm") == 0 && A::SlotWord("main hand") == 15);
    assert(A::SlotWord("Shadewood Cloak") == -1);
    assert(A::EquipReason(1, 20) == "You must reach level 20 to use it.");
    assert(A::EquipReason(60) == "Not while fighting." && A::EquipReason(999) == "It cannot be worn right now.");
    A::Asked const asked{"respec", "fury", 10, 1000};
    assert(A::Confirms(asked, "respec", "fury", 11, 2000));
    assert(!A::Confirms(asked, "respec", "fury", 10, 2000));                 // same message: no answer yet
    assert(!A::Confirms(asked, "respec", "arms", 11, 2000));                 // something else
    assert(!A::Confirms(asked, "equip", "fury", 11, 2000));
    assert(!A::Confirms(asked, "respec", "fury", 11, 1000 + A::ConfirmMs + 1)); // too late
    assert(!A::Confirms(std::nullopt, "respec", "fury", 11, 2000));

    namespace T = A::Tend;
    T::State s;
    s.settled = true; s.ownerStillMs = 5000; s.ownerYards = 5.0f; s.toSell = 3; s.vendor = true; s.smith = true; s.worstPercent = 50;
    assert(T::Next(s) == T::Go::Sell);                          // sells first, repairs next
    s.toSell = 0;
    assert(T::Next(s) == T::Go::Repair);
    s.worstPercent = 80;
    assert(T::Next(s) == T::Go::None);                          // barely worn
    s.worstPercent = 50; s.ownerStillMs = 1000;
    assert(T::Next(s) == T::Go::None);                          // owner just passing through
    s.ownerStillMs = 5000; s.ownerYards = 30.0f;
    assert(T::Next(s) == T::Go::None);                          // owner too far
    s.ownerYards = 5.0f; s.instance = true;
    assert(T::Next(s) == T::Go::None);                          // never in a dungeon
    s.instance = false; s.guiding = true;
    assert(T::Next(s) == T::Go::None);
    s.guiding = false; s.busy = true;
    assert(T::Next(s) == T::Go::None);
    s.busy = false; s.settled = false;
    assert(T::Next(s) == T::Go::None);                          // combat, death, flight
    T::State m;
    m.settled = true; m.toSell = 2;
    assert(T::Mention(m, 1, T::MentionMs, T::MentionMs) == T::Say::Bags);
    assert(T::Mention(m, 1, T::MentionMs - 1, T::MentionMs) == T::Say::None);   // said it lately
    m.vendor = true;
    assert(T::Mention(m, 1, T::MentionMs, T::MentionMs) == T::Say::None);       // about to sell anyway
    m.vendor = false; m.worstPercent = 20;
    assert(T::Mention(m, 10, T::MentionMs, T::MentionMs) == T::Say::Worn);
    m.smith = true;
    assert(T::Mention(m, 10, T::MentionMs, T::MentionMs) == T::Say::None);

    std::puts("companion lookup policy: ok");
    return 0;
}
