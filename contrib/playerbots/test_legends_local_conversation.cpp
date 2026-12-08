#include "../../modules/mod_legends_bots/src/Conversation/LocalConversation.h"

#include <cassert>
#include <string>

using namespace LegendsBots::Conversation;

int main()
{
    assert(!Matches("hello"));
    assert(!Matches("legends talks hello"));
    assert(!Matches("follow me"));
    assert(Matches("legends talk")); // Consumed rather than forwarded to the old bot parser.
    assert(!Parse("legends talk"));
    assert(!Parse("legends talk  "));
    assert(Parse("legends talk   hello ") == Topic::Greeting);
    assert(Parse("legends talk thank you") == Topic::Thanks);
    assert(Parse("legends talk help") == Topic::Help);
    assert(!Parse("legends talk |cffffff00hello"));
    assert(!Parse("legends talk hello\n.stay"));
    assert(!Parse("legends talk h\xff"));
    std::string const limit = "legends talk " + std::string(MaxPrompt, 'x');
    assert(Parse(limit) == Topic::Other);
    assert(!Parse(limit + " "));
    auto const topic = Parse("legends talk attack my target");
    assert(topic == Topic::Other);
    assert(std::string_view(Reply(*topic)).find("attack") == std::string_view::npos);

    Queue<unsigned> queue;
    Clock::time_point const now{};
    assert(queue.Push(1, 2, 3, 10, Topic::Help, now) == Result::Queued);
    assert(queue.Push(4, 5, 3, 10, Topic::Thanks, now) == Result::Limited);
    assert(queue.Push(4, 2, 0, 11, Topic::Other, now) == Result::Busy);
    auto work = queue.Pop(now + Lifetime - 1ms);
    assert(work && work->sender == 1 && work->bot == 2 && work->group == 3 && work->account == 10 && work->topic == Topic::Help);
    assert(!queue.Pop(now + Lifetime - 1ms));
    assert(queue.Push(4, 2, 3, 11, Topic::Greeting, now + Lifetime) == Result::Queued);
    assert(!queue.Pop(now + 2 * Lifetime));
    assert(queue.Push(1, 2, 0, 10, Topic::Help, now + Cooldown) == Result::Queued);
    queue.Cancel(1); // Requester logs out.
    assert(!queue.Pop(now + Cooldown));
    assert(queue.Push(4, 2, 0, 11, Topic::Help, now + Lifetime + Cooldown) == Result::Queued);
    queue.Cancel(2); // Recipient logs out.
    assert(!queue.Pop(now + Lifetime + Cooldown));
    assert(queue.Push(1, 2, 0, 10, Topic::Help, now + 2 * Cooldown) == Result::Queued);
    queue.Clear(); // Reload or shutdown; cannot use this to evade the cooldown.
    assert(!queue.Pop(now + 2 * Cooldown));
    assert(queue.Push(1, 2, 0, 10, Topic::Help, now + 2 * Cooldown) == Result::Limited);

    Queue<unsigned> full;
    for (unsigned i = 0; i < MaxPending; ++i)
        assert(full.Push(i, i + 1000, 0, i, Topic::Other, now) == Result::Queued);
    assert(full.Push(500, 501, 0, 500, Topic::Other, now) == Result::Busy);
    assert(full.Push(500, 501, 0, 500, Topic::Other, now + Lifetime) == Result::Queued);
    assert(full.Pop(now + Lifetime)->sender == 500);
    assert(!full.Pop(now + Lifetime));

    Queue<unsigned> cooldowns;
    for (unsigned i = 0; i < MaxCooldowns; ++i)
    {
        assert(cooldowns.Push(i, i + 1000, 0, i, Topic::Other, now) == Result::Queued);
        assert(cooldowns.Pop(now));
    }
    assert(cooldowns.Push(500, 501, 0, 500, Topic::Other, now) == Result::Busy);
    assert(cooldowns.Push(500, 501, 0, 500, Topic::Other, now + Cooldown) == Result::Queued);
}
