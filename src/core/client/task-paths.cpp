#include "task-paths.hpp"
#include <unordered_set>

namespace sphyc
{

using taskpath::Kind;

// Do not draw outdated paths, e.g. of a ship which does not exist anymore
constexpr long kMaxAge = 3 * TIM_1S;

static uint32_t getColor(Kind kind)
{
    // ABGR
    static constexpr std::array<uint32_t, (size_t)Kind::Count> colors = {
        0xc0b8b8b8,  // Goto, grey
        0xc0d0a080,  // Patrol, grey-blue
        0xc060d060,  // Collect, green
        0xc030b0f0,  // Mine, orange
        0xc0e0c040,  // Follow, cyan
        0xc0f08050,  // Escort, blue
        0xe03838f0,  // Attack, red
        0xc040e0e0,  // Salvage, yellow
        0xc080f080,  // Repair, light green
        0xc0f0b0a0,  // Resupply, light blue
    };
    return colors[(size_t)kind];
}

/** Later tasks are less visible than the current one */
static uint32_t fade(uint32_t colorABGR)
{
    return (colorABGR & 0x00ffffff) | ((colorABGR >> 25) << 24);
}

void TaskPaths::receive(bitsery::Deserializer<InputAdapter>& cmddes,
                        size_t dataEndPos)
{
    long time = 0;
    cmddes.value8b(time);
    while (cmddes.adapter().currentReadPos() < dataEndPos)
    {
        taskpath::Path path;
        if (!taskpath::readPath(cmddes, path))
        {
            LG_W("Invalid task path received");
            return;
        }
        auto& entry = entries[path.ship];
        if (time >= entry.time)  // else the packets were swapped
        {
            entry = {
                .time = time, .received = tim::nowU(), .path = std::move(path)};
        }
    }
}

void TaskPaths::draw(gfx::RenderEngine& renderer,
                     const world::World& world,
                     const std::vector<ecs::EntityId>& ships,
                     const FindPos& findPos) const
{
    constexpr float lineWidth = 1.5f;   // [px]
    constexpr float markerSize = 9.0f;  // [px]
    const float px = 1.0f / renderer.getWorldZoom();
    const long now = tim::nowU();
    const auto toWorld = [&](const def::SectorCoords& coords)
    {
        return world.getWorldPosSectorOffset(world.sectorCoordsToId(coords.pos),
                                             renderer.getSectorOffsetX(),
                                             renderer.getSectorOffsetY())
               + coords.sectorPos;
    };
    for (const auto& ship : ships)
    {
        const auto it = entries.find(ship);
        if (it == entries.end() || now - it->second.received > kMaxAge)
        {
            continue;
        }
        const auto& entry = it->second;
        vec2 last = toWorld(findPos(ship, entry.time).value_or(entry.path.pos));
        bool first = true;
        for (const auto& node : entry.path.nodes)
        {
            const bool hasTarget = node.target != ecs::EntityId::Invalid();
            auto pos = node.pos;
            if (hasTarget)
            {
                pos = findPos(node.target, entry.time).value_or(pos);
            }
            const vec2 next = toWorld(pos);
            const uint32_t color =
                first ? getColor(node.kind) : fade(getColor(node.kind));
            if (glm::distance(last, next) > px)
            {
                renderer.drawLine(last, next, color, lineWidth * px);
            }
            if (!hasTarget)
            {
                renderer.drawEllipse(next,
                                     vec2(markerSize * px, markerSize * px),
                                     color,
                                     lineWidth * px);
            }
            last = next;
            first = false;
        }
    }
}

void TaskPaths::keepOnly(const std::vector<ecs::EntityId>& ships)
{
    const std::unordered_set<ecs::EntityId, ecs::EntityIdHash> keep(
        ships.begin(), ships.end());
    std::erase_if(entries,
                  [&keep](const auto& entry)
                  { return !keep.contains(entry.first); });
}

void TaskPaths::clear()
{
    entries.clear();
}

}  // namespace sphyc
