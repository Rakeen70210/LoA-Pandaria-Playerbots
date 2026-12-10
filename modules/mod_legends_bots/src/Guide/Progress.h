#ifndef LEGENDS_BOTS_GUIDE_PROGRESS_H
#define LEGENDS_BOTS_GUIDE_PROGRESS_H

#include <chrono>

namespace LegendsBots::Guide
{
// Coordinates, authorization and movement belong to the world-thread adapter.
// Distances here are along the current route, except for owner separation.
class Progress
{
public:
    using Clock = std::chrono::steady_clock;
    enum class Decision { Move, WaitForCombat, WaitForOwner, Arrived, Stop };

    struct Sample
    {
        bool authorized;
        bool inCombat;
        bool routeValid;
        bool atDestination;
        float ownerDistance;
        float remainingDistance;
    };

    explicit Progress(Clock::time_point start) : _lastProgress(start), _started(start) { }

    Decision Update(Clock::time_point now, Sample const& sample)
    {
        if (_terminal)
            return _result;
        if (!sample.authorized || now - _started >= std::chrono::minutes(5))
            return Finish(Decision::Stop);
        if (sample.inCombat || sample.ownerDistance > (_waitingForOwner ? 15.0f : 25.0f))
        {
            _waitingForOwner = sample.ownerDistance > (_waitingForOwner ? 15.0f : 25.0f);
            _tracking = false;
            return sample.inCombat ? Decision::WaitForCombat : Decision::WaitForOwner;
        }
        _waitingForOwner = false;
        if (sample.atDestination)
            return Finish(Decision::Arrived);
        if (!sample.routeValid)
            return Finish(Decision::Stop);
        if (!_tracking || sample.remainingDistance <= _bestDistance - 1.0f)
        {
            _bestDistance = sample.remainingDistance;
            _lastProgress = now;
            _tracking = true;
        }
        if (now - _lastProgress >= std::chrono::seconds(15))
            return Finish(Decision::Stop);
        return Decision::Move;
    }

private:
    Decision Finish(Decision result)
    {
        _terminal = true;
        return _result = result;
    }

    Clock::time_point _lastProgress;
    Clock::time_point _started;
    float _bestDistance = 0.0f;
    bool _tracking = false;
    bool _waitingForOwner = false;
    bool _terminal = false;
    Decision _result = Decision::Stop;
};
}

#endif
