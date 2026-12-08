// g++ -std=c++17 -Wall -Wextra -pedantic contrib/playerbots/test_legends_service_bot_account.cpp -o /tmp/test_legends_service_bot_account
#include "../../src/server/game/Accounts/ServiceBotAccount.h"

#include <cassert>

int main()
{
    for (std::string_view name : {"LOASVC0", "loasvc1", "LoAsVc00012", "LOASVC9876543210"})
        assert(ServiceBotAccount::IsReserved(name));

    for (std::string_view name : {"", "LOASVC", "LOASVC+1", "LOASVC-1", " LOASVC1", "LOASVC1 ",
        "LOASVC1A", "LOASVCAA", "XLOASVC1", "LOASVC\xD9\xA1", "R NDBOT1", "RNDBOT1"})
        assert(!ServiceBotAccount::IsReserved(name));
}
