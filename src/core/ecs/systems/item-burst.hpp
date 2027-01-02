#ifndef ITEM_BURST_HPP
#define ITEM_BURST_HPP

#include <comp-ident.hpp>
#include <comp-phy.hpp>
#include <pool-objects.hpp>
#include <ptr-handle.hpp>
#include <sector.hpp>
#include <std-inc.hpp>

/** Items which break out of an object, e.g. mined ore or the scrap of a ship */
namespace ecs::itemburst
{

struct Escape
{
    Transform transform;
    vec2 vel;
};

inline float randomFloat(float min, float max)
{
    return min + (max - min) * float(rand()) / float(RAND_MAX);
}

/**
 * Away from the center of the object, with a random spread and rotation
 * @param pos     where the item breaks out
 * @param objVel  of the object
 */
inline Escape
calcEscape(const vec2& center, const vec2& pos, const vec2& objVel = vec2(0.0f))
{
    constexpr float kSpeed = 20.0f;  // [m/s]
    constexpr float kSpread = 5.0f;  // for each axis [m/s]
    const vec2 diff = pos - center;
    const float dist = glm::length(diff);
    const float angle = randomFloat(0.0f, 2.0f * M_PIf);
    const vec2 dir =
        dist > 1e-3f ? diff / dist : vec2(std::cos(angle), std::sin(angle));
    return {.transform = {pos, randomFloat(0.0f, 2.0f * M_PIf)},
            .vel = objVel + dir * kSpeed
                   + vec2(randomFloat(-kSpread, kSpread),
                          randomFloat(-kSpread, kSpread))};
}

/** @param source  the object, does not collect the item while it flies */
inline void spawn(PtrHandle* ptrHandle,
                  world::Sector* sector,
                  const Escape& escape,
                  const gobj::ItemHandle& item,
                  uint32_t quantity,
                  const EntityId& source,
                  const opool::ItemClaim& claim = {})
{
    sector->spawnOpool<opool::Item>(
        ptrHandle,
        opool::Item{.transform = escape.transform,
                    .item = item,
                    .quantity = quantity,
                    .vel = escape.vel,
                    .collExcept = source,
                    .lifetimeMax = ptrHandle->itemLifetime,
                    .claim = claim});
}

}  // namespace ecs::itemburst

#endif
