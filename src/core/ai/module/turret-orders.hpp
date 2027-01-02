#ifndef TURRET_ORDERS_HPP
#define TURRET_ORDERS_HPP

#include <combat-stance.hpp>
#include <optional>
#include <task.hpp>

namespace ecs
{
struct Hull;
}

namespace ai
{

struct TurretRange
{
    float min;  // [m]
    float max;
};

/** Turrets of some groups can not be used, see ecs::TurretBehaviour */
enum class TurretUse : uint8_t
{
    Attack,   // without repair turrets
    Weapon,   // as Attack, but without turrets which are tools
    Mine,     // without turrets for wrecks
    Salvage,  // only turrets which are made for it
    Repair,   // only turrets which are made for it
};

/** Empty if the ship has no turrets for it */
std::optional<TurretRange>
getTurretRange(TaskFunArgs* args, const ecs::Hull& hull, TurretUse use);

vector<TurretArc> getTurretArcs(TaskFunArgs* args, const ecs::Hull& hull);

/**
 * All turrets of the ship attack the target. They stop on their own, so the
 * order has to be renewed within the given number of frames.
 * @param use  Attack or Weapon
 * @return the longest range, 0 without turrets
 */
float orderTurretsAttack(TaskFunArgs* args,
                         const ecs::Hull& hull,
                         const ecs::EntityId& target,
                         uint32_t frames,
                         TurretUse use = TurretUse::Attack);

/** As orderTurretsAttack(), other asteroids only if target is not in range */
void orderTurretsMine(TaskFunArgs* args,
                      const ecs::Hull& hull,
                      const ecs::EntityId& target,
                      uint32_t frames);

/** As orderTurretsMine(), for wrecks */
void orderTurretsSalvage(TaskFunArgs* args,
                         const ecs::Hull& hull,
                         const ecs::EntityId& target,
                         uint32_t frames);

/** As orderTurretsMine(), for friendly ships */
void orderTurretsRepair(TaskFunArgs* args,
                        const ecs::Hull& hull,
                        const ecs::EntityId& target,
                        uint32_t frames);

}  // namespace ai

#endif
