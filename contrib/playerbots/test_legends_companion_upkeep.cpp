// g++ -std=c++17 -Wall -Wextra -o /tmp/test_legends_companion_upkeep contrib/playerbots/test_legends_companion_upkeep.cpp
#include "../../modules/mod_legends_bots/src/Companion/Upkeep.h"

#include <cassert>
#include <cstdio>

using namespace LegendsBots::Companion::Upkeep;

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

    std::puts("companion upkeep policy: ok");
    return 0;
}
