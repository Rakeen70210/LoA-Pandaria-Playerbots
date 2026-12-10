#ifndef LEGENDS_BOTS_DUNGEON_CLEAR_ROUTE_H
#define LEGENDS_BOTS_DUNGEON_CLEAR_ROUTE_H

#include "Planner.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace LegendsBots::DungeonClear
{
enum class SegmentKind { Path, Boss };

// A Path segment is a navmesh polyline; the adapter fills in walkable points between
// anchors and pulls allowlisted units near it in route order. A Boss segment pulls one
// boss from a fixed tank spot once its patrol brings it within reach.
struct Segment
{
    char const* name;
    SegmentKind kind;
    std::vector<Point> anchors;
    std::vector<uint32_t> entries;
    std::vector<uint32_t> avoid;
    float corridor = 26.0f;
    uint32_t boss = 0;
    Point tankSpot;
    Point partySpot;
    float pullRange = 29.0f;
    uint32_t encounterData = 0;  // InstanceScript::GetData(id) reads DONE once the boss is killed
};

inline Segment PathSegment(char const* name, std::vector<Point> anchors, std::vector<uint32_t> entries,
    std::vector<uint32_t> avoid, float corridor)
{
    Segment segment{name, SegmentKind::Path, std::move(anchors), std::move(entries), std::move(avoid), corridor, 0, {}, {}, 0.0f, 0};
    return segment;
}

inline Segment BossSegment(char const* name, uint32_t boss, Point tankSpot, Point partySpot, float pullRange, uint32_t encounterData)
{
    Segment segment{name, SegmentKind::Boss, {}, {}, {}, 0.0f, boss, tankSpot, partySpot, pullRange, encounterData};
    return segment;
}

struct Route
{
    uint32_t map;
    uint32_t difficulty;
    char const* name;
    uint8_t minLevel;
    std::vector<Segment> segments;
};

// Supported map and difficulty combinations. Each entry was cleared by an ordinary
// five-player party on staging before it was added; see doc/WoW-Legends-Bot-Port-Plan.md.
inline std::vector<Route> const& Routes()
{
    static std::vector<Route> const routes = {
        {574, 1, "Utgarde Keep (Normal), entrance to Prince Keleseth", 68, {
            PathSegment("the entrance and first smithing room",
                {{157.878f, -84.7025f, 12.5537f}, {213.882f, -70.958f, 24.679f}, {268.509f, -54.450f, 24.679f}},
                {24137, 23961, 24078, 24079, 24080}, {}, 32.0f),
            PathSegment("the forge corridor",
                {{268.51f, -54.45f, 24.68f}, {290.02f, -47.01f, 24.68f}, {298.67f, -42.67f, 24.68f}, {320.0f, -21.33f, 22.75f},
                 {341.33f, 0.0f, 24.52f}, {346.17f, 1.05f, 24.68f}, {369.60f, 53.60f, 24.68f}, {370.13f, 54.93f, 24.68f},
                 {371.20f, 61.60f, 24.90f}, {374.67f, 89.60f, 30.74f}},
                {24078, 24079, 24080}, {}, 26.0f),
            PathSegment("the proto-drake hall",
                {{374.67f, 89.60f, 30.74f}, {372.80f, 96.27f, 30.74f}, {372.27f, 97.07f, 30.75f}, {340.51f, 101.35f, 30.76f},
                 {353.07f, 121.87f, 30.72f}, {353.87f, 126.13f, 30.74f}, {354.97f, 154.04f, 30.75f}, {340.00f, 161.60f, 30.78f},
                 {313.37f, 169.89f, 32.34f}, {306.13f, 183.20f, 30.78f}, {305.87f, 184.53f, 30.78f}, {308.53f, 192.00f, 30.81f},
                 {320.00f, 213.33f, 30.80f}, {322.93f, 214.93f, 30.80f}, {329.87f, 221.07f, 30.78f}, {329.87f, 223.73f, 30.78f},
                 {326.93f, 233.07f, 30.74f}, {320.00f, 234.67f, 30.75f}, {317.33f, 235.47f, 30.75f}, {312.00f, 236.80f, 30.75f},
                 {310.40f, 237.07f, 30.74f}, {274.93f, 230.13f, 42.66f}, {267.20f, 227.47f, 42.87f}, {240.00f, 211.26f, 41.83f}},
                {24083, 24082, 23956, 23960, 23961, 24085, 24084, 24849}, {23953}, 26.0f),
            BossSegment("Prince Keleseth", 23953, {222.0f, 200.5f, 41.14f}, {236.0f, 208.9f, 41.68f}, 29.0f, 2),
            PathSegment("Prince Keleseth's room",
                {{240.00f, 211.26f, 41.83f}, {213.81f, 195.63f, 40.82f}, {208.0f, 211.5f, 42.3f}},
                {23956, 23960, 23961}, {23953}, 30.0f),
        }},
    };
    return routes;
}

inline Route const* FindRoute(uint32_t map, uint32_t difficulty)
{
    for (Route const& route : Routes())
        if (route.map == map && route.difficulty == difficulty)
            return &route;
    return nullptr;
}
}

#endif
