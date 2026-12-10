#include "../../modules/mod_legends_bots/src/Guide/Progress.h"

#include <cassert>

using LegendsBots::Guide::Progress;
using Decision = Progress::Decision;
using namespace std::chrono_literals;

int main()
{
    Progress::Clock::time_point start{};
    Progress::Sample sample{true, false, true, false, 5, 80};
    Progress route(start);
    assert(route.Update(start, sample) == Decision::Move);
    sample.ownerDistance = 26;
    assert(route.Update(start + 2s, sample) == Decision::WaitForOwner);
    sample.ownerDistance = 20;
    assert(route.Update(start + 3s, sample) == Decision::WaitForOwner);
    sample.ownerDistance = 15;
    sample.inCombat = true;
    assert(route.Update(start + 22s, sample) == Decision::WaitForCombat);
    sample.inCombat = false;
    assert(route.Update(start + 23s, sample) == Decision::Move);
    assert(route.Update(start + 37s, sample) == Decision::Move);
    sample.remainingDistance = 75;
    assert(route.Update(start + 38s, sample) == Decision::Move);
    assert(route.Update(start + 53s, sample) == Decision::Stop);
    sample.remainingDistance = 60;
    assert(route.Update(start + 54s, sample) == Decision::Stop);

    Progress completed(start);
    sample.atDestination = true;
    assert(completed.Update(start, sample) == Decision::Arrived);
    sample.authorized = false;
    sample.inCombat = true;
    Progress revoked(start);
    assert(revoked.Update(start, sample) == Decision::Stop);

    sample = {true, true, true, false, 5, 80};
    Progress cap(start);
    assert(cap.Update(start + 5min, sample) == Decision::Stop);
    sample = {true, false, false, false, 5, 80};
    Progress noPath(start);
    assert(noPath.Update(start, sample) == Decision::Stop);
}
