#include "../../modules/mod_legends_bots/src/Sage/Lookup.h"

#include <cassert>

using namespace LegendsBots::Sage;

int main()
{
    assert(Parse(Kind::Item, " 159 \t").id == 159);
    assert(Parse(Kind::Npc, "4294967295").id == UINT32_MAX);
    assert(!Parse(Kind::Item, "4294967296"));
    assert(!Parse(Kind::Item, "0"));
    assert(!Parse(Kind::Item, " "));
    assert(!Parse(Kind::Item, std::string(241, 'x')));
    assert(!Parse(Kind::Item, "a\nb"));
    assert(Parse(Kind::Quest, "  A\t  New   Threat ").name == "a new threat");
    assert(Parse(Kind::Item, "|cffffffff|Hitem:159:0:0:0:0:0:0:0:1|h[Different label]|h|r").id == 159);
    assert(Parse(Kind::Quest, "|Hquest:783:1|h[A Threat Within]|h").id == 783);
    assert(!Parse(Kind::Item, "|Hquest:783:1|h[A Threat Within]|h"));
    assert(!Parse(Kind::Npc, "|Hitem:159|h[Water]|h"));
    assert(!Parse(Kind::Item, "|Hitem:159:0|h[Water]|h extra"));
    assert(!Parse(Kind::Item, "|Hitem:159:0|h[Water]|h|Hitem:160|h[Other]|h"));
    assert(!Parse(Kind::Item, "|Hitem:159"));
    assert(!Parse(Kind::Item, "|czfffffff|Hitem:159|h[Water]|h|r"));

    NameIndex names;
    names.Add("Sage Example", 22);
    names.Add("SAGE Example", 4);
    names.Add("sage  example", 22);
    names.Add("Sage Examples", 99);
    assert((*names.Find("sage example") == std::vector<uint32_t>{4, 22}));
    assert((*names.Find("sage examples") == std::vector<uint32_t>{99}));
    assert(!names.Find("sage"));
}
