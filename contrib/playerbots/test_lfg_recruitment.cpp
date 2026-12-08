/* Run from the repository root:
c++ -std=c++17 -pthread -Isrc/common -Isrc/server/game/Entities/Object \
    -Imodules/mod_playerbots/src/Manager contrib/playerbots/test_lfg_recruitment.cpp \
    -o /tmp/test_lfg_recruitment && /tmp/test_lfg_recruitment
*/
#include "LfgRecruitment.h"

#include <cassert>

int main()
{
    ObjectGuid requester(HighGuid::Player, 1u);
    ObjectGuid otherRequester(HighGuid::Player, 2u);
    auto firstResponse = LfgRecruitment::Capture(requester);
    auto lateResponse = LfgRecruitment::Capture(requester);
    auto raidConversion = lateResponse;
    auto unrelatedResponse = LfgRecruitment::Capture(otherRequester);

    // The first bot filling a slot doesn't cancel the other responses.
    assert(firstResponse == lateResponse);
    assert(firstResponse->Requester == requester);
    assert(!lateResponse->Cancelled);

    // Group exit or logout cancels all copies, including work already in another queue.
    LfgRecruitment::Cancel(requester);
    assert(firstResponse->Cancelled);
    assert(lateResponse->Cancelled);
    assert(raidConversion->Cancelled);
    assert(!unrelatedResponse->Cancelled);

    // A fresh command, even on the same character, never revalidates stale work.
    auto freshResponse = LfgRecruitment::Capture(requester);
    assert(freshResponse != firstResponse);
    assert(!freshResponse->Cancelled);
    assert(lateResponse->Cancelled);

    LfgRecruitment::Cancel(requester);
    LfgRecruitment::Cancel(requester);
    assert(freshResponse->Cancelled);
    assert(!unrelatedResponse->Cancelled);
    LfgRecruitment::Cancel(otherRequester);
}
