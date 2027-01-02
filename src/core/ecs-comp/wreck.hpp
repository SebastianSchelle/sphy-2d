#ifndef WRECK_HPP
#define WRECK_HPP

#include <algorithm>
#include <cmath>
#include <comp-ai.hpp>
#include <comp-collavoid.hpp>
#include <comp-hangar.hpp>
#include <comp-ident.hpp>
#include <comp-lifetime.hpp>
#include <comp-phy.hpp>
#include <comp-storage.hpp>
#include <comp-struct.hpp>
#include <comp-subordinate.hpp>
#include <comp-turret.hpp>
#include <span>

/**
 * A destroyed ship stays as a wreck: an entity with an ecs::Hull without hp and
 * mostly an ecs::Lifetime. It keeps its look, collider and movement, everything
 * else is removed. Used by server and client, so both have the same components.
 */
namespace ecs
{

/** What is left of a destroyed ship, it can be shot until nothing remains */
struct Wreck
{
    static const uint16_t VERSION = 3;
    static constexpr size_t kMaxCargo = 1024;  // stacks
    static constexpr string NAME = "wreck";

    float hp = 0.0f;
    float maxHp = 0.0f;
    // Stacks of scrap in the whole wreck, salvaging sets them free bit by bit
    float stacks = 0.0f;
    float salvaged = 0.0f;    // part of the next stack
    float sentHealth = 1.0f;  // the clients know this one, see getHealth()
    // Cargo of the ship in random order. It is set free in the same way as the
    // scrap.
    vector<StorageSlot> cargo;
    uint32_t cargoIdx = 0;  // the ones before are not in the wreck anymore

    /** 1: nothing was removed yet, 0: nothing is left */
    float getHealth() const
    {
        return maxHp > 0.0f ? std::clamp(hp / maxHp, 0.0f, 1.0f) : 0.0f;
    }
};

#define SER_WRECK                                                              \
    S4b(o.hp);                                                                 \
    S4b(o.maxHp);                                                              \
    S4b(o.stacks);                                                             \
    S4b(o.salvaged);                                                           \
    s.container(o.cargo, Wreck::kMaxCargo);                                    \
    S4b(o.cargoIdx);
EXT_SER(Wreck, SER_WRECK)
EXT_DES(Wreck, SER_WRECK)

/** @return true if this damage destroys the wreck, only once */
inline bool applyDamage(Wreck& wreck, float damage)
{
    const bool existed = wreck.hp > 0.0f;
    wreck.hp = std::max(0.0f, wreck.hp - damage);
    return existed && wreck.hp <= 0.0f;
}

/**
 * As applyDamage(), but the scrap of the removed part is not lost
 * @return number of stacks which are set free
 */
inline uint32_t salvage(Wreck& wreck, float damage)
{
    constexpr float kTolerance = 1e-3f;  // so the last one is not lost
    const float last = wreck.getHealth();
    applyDamage(wreck, damage);
    wreck.salvaged += (last - wreck.getHealth()) * wreck.stacks;
    const float num = std::floor(wreck.salvaged + kTolerance);
    wreck.salvaged = std::max(0.0f, wreck.salvaged - num);
    return (uint32_t)num;
}

/** @return cargo which was in the removed part of the wreck, each only once */
inline std::span<const StorageSlot> takeCargo(Wreck& wreck)
{
    constexpr float kTolerance = 1e-3f;
    const float num = float(wreck.cargo.size());
    const size_t begin = wreck.cargoIdx;
    const size_t end =
        wreck.hp <= 0.0f
            ? wreck.cargo.size()
            : std::min(wreck.cargo.size(),
                       size_t((1.0f - wreck.getHealth()) * num + kTolerance));
    wreck.cargoIdx = (uint32_t)std::max(begin, end);
    return std::span<const StorageSlot>(wreck.cargo)
        .subspan(begin, wreck.cargoIdx - begin);
}

/** Cargo which is still in the wreck, one entry for each item */
inline vector<StorageSlot> getRemainingCargo(const Wreck& wreck)
{
    vector<StorageSlot> result;
    for (size_t i = wreck.cargoIdx; i < wreck.cargo.size(); ++i)
    {
        const auto& stack = wreck.cargo[i];
        const auto it = std::ranges::find(
            result, stack.itemHandle, &StorageSlot::itemHandle);
        if (it != result.end())
        {
            it->quantity += stack.quantity;
        }
        else
        {
            result.push_back(stack);
        }
    }
    return result;
}

/** Number of stacks of scrap which can still be salvaged */
inline uint32_t getRemainingScrap(const Wreck& wreck)
{
    constexpr float kTolerance = 1e-3f;
    return (uint32_t)std::max(0.0f,
                              std::floor(wreck.salvaged
                                         + wreck.getHealth() * wreck.stacks
                                         + kTolerance));
}

}  // namespace ecs

namespace ecs::wreck
{

/** How long a ship explodes until it has broken apart, larger ones longer [s]
 */
inline float calcBreakUpTime(float radius)
{
    return std::clamp(0.5f + 0.05f * radius, 0.8f, 4.0f);
}

constexpr uint32_t kScrapStackSize = 10;  // as for asteroids

/** Number of stacks of scrap, @param size  width and length of the hull [m] */
inline uint32_t calcScrapStacks(const vec2& size)
{
    constexpr float kAreaPerStack = 60.0f;  // [m^2]
    return (uint32_t)std::clamp(size.x * size.y / kAreaPerStack, 3.0f, 24.0f);
}

template <typename Reg, typename Ent> bool isWreck(Reg& reg, Ent entity)
{
    const auto* hull = reg.template try_get<Hull>(entity);
    return hull && hull->hp <= 0.0f;
}

/** The server has to destroy the task stack of the Ai before */
template <typename Reg, typename Ent> void stripShip(Reg& reg, Ent entity)
{
    reg.template remove<Ai,
                        CollAvoid,
                        MoveCtrl,
                        PhyThrust,
                        Storage,
                        FactionId,
                        Hangar,
                        Subordinates,
                        Superior>(entity);
}

/** As stripShip(), for each module of the ship */
template <typename Reg, typename Ent> void stripModule(Reg& reg, Ent entity)
{
    // The barrel keeps its direction
    const auto* turret = reg.template try_get<Turret>(entity);
    auto* anchor = reg.template try_get<AnchorFixed>(entity);
    if (turret && anchor)
    {
        anchor->rot += turret->currentAngle;
    }
    reg.template remove<Ai, Turret, Collector>(entity);
}

}  // namespace ecs::wreck

#endif
