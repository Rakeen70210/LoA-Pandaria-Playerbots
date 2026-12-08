#include "ChatOrderPolicy.h"

using LegendsBots::Orders::Intent;
using LegendsBots::Orders::Parse;

static_assert(Parse("follow me", "", "\\") == Intent::Follow);
static_assert(Parse("stay here", "", "\\") == Intent::Stay);
static_assert(Parse("attack my target", "", "\\") == Intent::Attack);
static_assert(Parse("cancel", "", "\\") == Intent::Cancel);
static_assert(Parse("!follow me", "!", "\\") == Intent::Follow);
static_assert(Parse("!cancel", "!", "") == Intent::Cancel);
static_assert(Parse("follow me", "!", "\\") == Intent::None);
static_assert(Parse("", "!", "\\") == Intent::None);
static_assert(Parse("follow", "", "\\") == Intent::None);
static_assert(Parse("stay", "", "\\") == Intent::None);
static_assert(Parse("attack", "", "\\") == Intent::None);
static_assert(Parse("cancel cast", "", "\\") == Intent::None);
static_assert(Parse("Follow me", "", "\\") == Intent::None);
static_assert(Parse("please follow me", "", "\\") == Intent::None);
static_assert(Parse("follow me ", "", "\\") == Intent::None);
static_assert(Parse("!follow me\\!stay here", "!", "\\") == Intent::None);
static_assert(Parse("#p follow me", "", "\\") == Intent::None);
static_assert(Parse("do attack my target", "", "\\") == Intent::None);
static_assert(Parse("$lfg", "", "\\") == Intent::None);

int main() {}
