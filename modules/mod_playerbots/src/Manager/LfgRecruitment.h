// This file is part of mod_playerbots, released under the GNU GPL v2 or later.
#ifndef LOA_PLAYERBOTS_LFG_RECRUITMENT_H
#define LOA_PLAYERBOTS_LFG_RECRUITMENT_H

#include "ObjectGuid.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>

// Requests from the same player share a cancellation token until they leave the group
// or log out. In particular, going from solo to grouped must NOT invalidate the other
// responses to the initial broadcast. No Player* survives in a deferred lfg command.
struct LfgRecruitmentRequest
{
    explicit LfgRecruitmentRequest(ObjectGuid requester) : Requester(requester) { }
    ObjectGuid const Requester;
    std::atomic<bool> Cancelled{false};
};

class LfgRecruitment
{
public:
    using Ticket = std::shared_ptr<LfgRecruitmentRequest const>;

    static Ticket Capture(ObjectGuid requester)
    {
        std::lock_guard<std::mutex> lock(Mutex);
        auto& entry = Requests[requester];
        auto request = entry.lock();
        if (!request)
            entry = request = std::make_shared<LfgRecruitmentRequest>(requester);
        return request;
    }

    static void Cancel(ObjectGuid requester)
    {
        std::lock_guard<std::mutex> lock(Mutex);
        auto it = Requests.find(requester);
        if (it == Requests.end())
            return;
        if (auto request = it->second.lock())
            request->Cancelled = true;
        Requests.erase(it);
    }

private:
    inline static std::mutex Mutex;
    inline static std::unordered_map<ObjectGuid, std::weak_ptr<LfgRecruitmentRequest>> Requests;
};

#endif
