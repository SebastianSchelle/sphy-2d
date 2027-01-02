#ifndef TASK_PATH_HPP
#define TASK_PATH_HPP

#include <algorithm>
#include <comp-ident.hpp>
#include <net-shared.hpp>
#include <std-inc.hpp>
#include <world-def.hpp>

/**
 * What a ship is going to do, for the lines on the map. Shared between server
 * and client.
 *
 * Clients subscribe to the ships they have selected (SUB_TASK_PATHS). While
 * the map is open, the server periodically sends their paths (UPD_TASK_PATHS):
 *
 *   i64 server time | n * path
 *
 * Every path replaces the previous one of the ship, so a lost packet does no
 * harm. Clients know the exact positions of most ships. Thus the rate can be
 * low, the lines follow the ships anyway.
 */
namespace taskpath
{

enum class Kind : uint8_t
{
    Goto,
    Patrol,
    Collect,
    Mine,
    Follow,
    Escort,
    Attack,
    Salvage,
    Repair,
    Resupply,
    Count,
};

constexpr size_t kMaxNodes = 16;   // of a ship
constexpr size_t kMaxShips = 512;  // of a client

struct Node
{
    Kind kind = Kind::Goto;
    // Invalid: only a position
    ecs::EntityId target = ecs::EntityId::Invalid();
    // Of the target if the client does not know it
    def::SectorCoords pos;
};

struct Path
{
    ecs::EntityId ship;
    def::SectorCoords pos;    // of the ship
    std::vector<Node> nodes;  // in the order of execution
};

constexpr uint8_t kHasTarget = 0x80;
constexpr size_t kNodeSize = 1 + 6 + 16;
constexpr size_t kMaxPathSize = 6 + 16 + 1 + kMaxNodes * kNodeSize;

template <typename S> void writePath(S& ser, const Path& path)
{
    const size_t num = std::min(path.nodes.size(), kMaxNodes);
    ser.object(path.ship);
    ser.object(path.pos);
    ser.value1b((uint8_t)num);
    for (size_t i = 0; i < num; ++i)
    {
        const Node& node = path.nodes[i];
        const bool hasTarget = node.target != ecs::EntityId::Invalid();
        ser.value1b(
            (uint8_t)((uint8_t)node.kind | (hasTarget ? kHasTarget : 0)));
        if (hasTarget)
        {
            ser.object(node.target);
        }
        ser.object(node.pos);
    }
}

/** False if the data is not valid */
template <typename D> bool readPath(D& des, Path& path)
{
    uint8_t num = 0;
    des.object(path.ship);
    des.object(path.pos);
    des.value1b(num);
    if (num > kMaxNodes)
    {
        return false;
    }
    path.nodes.assign(num, {});
    for (auto& node : path.nodes)
    {
        uint8_t kind = 0;
        des.value1b(kind);
        if (kind & kHasTarget)
        {
            des.object(node.target);
        }
        des.object(node.pos);
        kind &= ~kHasTarget;
        if (kind >= (uint8_t)Kind::Count)
        {
            return false;
        }
        node.kind = (Kind)kind;
    }
    return des.adapter().error() == bitsery::ReaderError::NoError;
}

}  // namespace taskpath

#endif
