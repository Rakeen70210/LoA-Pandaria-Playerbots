// g++ -std=c++17 -Wall -Wextra -o /tmp/test_legends_companion_upkeep contrib/playerbots/test_legends_companion_upkeep.cpp
#include "../../modules/mod_legends_bots/src/Companion/Roles.h"
#include "../../modules/mod_legends_bots/src/Companion/Upkeep.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using namespace LegendsBots::Companion::Upkeep;
namespace R = LegendsBots::Companion::Roles;

int main()
{
    // Both switches off: nothing happens.
    assert(Next(false, false, {40, 1, 0, 0}) == Step::None);

    // A level 1 companion summoned by a level 40 owner catches up once.
    assert(Next(true, false, {40, 1, 0, 0}) == Step::CatchUp);
    assert(Next(true, true, {40, 1, 0, 0}) == Step::CatchUp);
    // After the raise it is maintained at 40: nothing more to do.
    assert(Next(true, true, {40, 40, 40, 40}) == Step::None);
    // A raise that did not take is not retried at the same owner level...
    assert(Next(true, false, {40, 1, 1, 40}) == Step::None);
    // ...but upkeep still runs if its level is not the maintained one.
    assert(Next(true, true, {40, 2, 1, 40}) == Step::Upkeep);
    // The owner dings while the companion is out: catch up again.
    assert(Next(true, true, {41, 40, 40, 40}) == Step::CatchUp);

    // Never lowered: a companion above or at its owner's level is left alone.
    assert(Next(true, false, {20, 25, 0, 0}) == Step::None);
    assert(Next(true, false, {20, 20, 0, 0}) == Step::None);

    // Upkeep alone: once per summon, then on each of the companion's own level-ups.
    assert(Next(false, true, {40, 1, 0, 0}) == Step::Upkeep);
    assert(Next(false, true, {40, 22, 22, 0}) == Step::None);
    assert(Next(false, true, {40, 23, 22, 0}) == Step::Upkeep);
    assert(Next(false, true, {20, 25, 0, 0}) == Step::Upkeep);

    // Gear: empty slots and outleveled items are filled; heirlooms and current items stay.
    assert(!Keep({false, false, 0}, 40));
    assert(Keep({true, true, 1}, 90));
    assert(!Keep({true, false, 30}, 40));
    assert(Keep({true, false, 31}, 40));
    assert(Keep({true, false, 40}, 40));
    assert(Keep({true, false, 0}, 9));
    assert(!Keep({true, false, 0}, 10));
    assert(!Keep({true, false, 1}, 40));

    // A chosen role needing another specialization: after any catch-up, before upkeep.
    assert(Next(false, false, {40, 40, 40, 40, true}) == Step::Respec);
    assert(Next(true, true, {40, 1, 0, 0, true}) == Step::CatchUp);
    assert(Next(true, true, {40, 40, 40, 40, true}) == Step::Respec);
    assert(Next(false, true, {40, 22, 21, 0, true}) == Step::Respec);

    // Parsing: class and role words in either order, any case, one of each.
    auto c = R::Parse("priest healer");
    assert(c.ok && c.cls == 5 && c.role == R::Role::Healer);
    c = R::Parse("  DPS   Mage ");
    assert(c.ok && c.cls == 8 && c.role == R::Role::Damage);
    c = R::Parse("tank");
    assert(c.ok && c.cls == 0 && c.role == R::Role::Tank);
    c = R::Parse("druid");
    assert(c.ok && c.cls == 11 && c.role == R::Role::Any);
    c = R::Parse("");
    assert(c.ok && c.cls == 0 && c.role == R::Role::Any);
    assert(!R::Parse("priest mage").ok);
    assert(!R::Parse("tank healer").ok);
    assert(!R::Parse("wizard").ok);
    assert(R::Parse("heal").role == R::Role::Healer && R::Parse("damage").role == R::Role::Damage);
    assert(R::Parse("dk").cls == 6 && R::ClassName(6) == std::string("deathknight"));
    assert(R::RoleName(R::Role::Any) == std::string("any") && R::ClassName(99) == std::string("unknown class"));

    // 5.4.8 specializations (ChrSpecialization TabPage, role, weight).
    std::vector<R::Spec> const warrior{{0, R::Role::Damage, 0}, {1, R::Role::Damage, 0}, {2, R::Role::Tank, 0}};
    std::vector<R::Spec> const priest{{0, R::Role::Healer, 40}, {1, R::Role::Healer, 20}, {2, R::Role::Damage, 40}};
    std::vector<R::Spec> const mage{{0, R::Role::Damage, 30}, {1, R::Role::Damage, 30}, {2, R::Role::Damage, 40}};
    assert(R::CanFill(warrior, R::Role::Tank) && !R::CanFill(warrior, R::Role::Healer));
    assert(!R::CanFill(mage, R::Role::Tank) && R::CanFill(mage, R::Role::Any) && !R::CanFill({}, R::Role::Any));
    // Only the warrior's tank tab can be drawn for a tank; unweighted tabs count once.
    assert(R::Weight(warrior, R::Role::Tank) == 1 && R::Pick(warrior, R::Role::Tank, 0) == 2);
    assert(R::Weight(warrior, R::Role::Damage) == 2);
    assert(R::Pick(warrior, R::Role::Damage, 0) == 0 && R::Pick(warrior, R::Role::Damage, 1) == 1);
    assert(R::Pick(warrior, R::Role::Healer, 0) == -1 && R::Weight(warrior, R::Role::Healer) == 0);
    // Weighted: discipline 40, holy 20 of 60; shadow never for a healer.
    assert(R::Weight(priest, R::Role::Healer) == 60);
    assert(R::Pick(priest, R::Role::Healer, 0) == 0 && R::Pick(priest, R::Role::Healer, 39) == 0);
    assert(R::Pick(priest, R::Role::Healer, 40) == 1 && R::Pick(priest, R::Role::Healer, 59) == 1);
    assert(R::Pick(priest, R::Role::Healer, 60) == -1);
    assert(R::Pick(priest, R::Role::Damage, 0) == 2);
    for (unsigned roll = 0; roll < R::Weight(priest, R::Role::Healer); ++roll)
        assert(R::Pick(priest, R::Role::Healer, roll) != 2);

    // Respecialization: only from level 10, only for a chosen role the current one does not play.
    assert(!R::NeedsSpec(R::Role::Healer, R::Role::Any, 9));
    assert(R::NeedsSpec(R::Role::Healer, R::Role::Any, 10));
    assert(R::NeedsSpec(R::Role::Tank, R::Role::Damage, 40));
    assert(!R::NeedsSpec(R::Role::Tank, R::Role::Tank, 40));
    assert(!R::NeedsSpec(R::Role::Any, R::Role::Damage, 40));

    std::puts("companion upkeep policy: ok");
    return 0;
}
