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

/** Empty if the ship has no turrets */
std::optional<TurretRange> getTurretRange(TaskFunArgs* args,
                                          const ecs::Hull& hull);

vector<TurretArc> getTurretArcs(TaskFunArgs* args, const ecs::Hull& hull);

/**
 * All turrets of the ship attack the target. They stop on their own, so the
 * order has to be renewed within the given number of frames.
 * @return the longest range, 0 without turrets
 */
float orderTurretsAttack(TaskFunArgs* args,
                         const ecs::Hull& hull,
                         const ecs::EntityId& target,
                         uint32_t frames);

/** As orderTurretsAttack(), each turret chooses an asteroid in its range */
void orderTurretsMine(TaskFunArgs* args,
                      const ecs::Hull& hull,
                      uint32_t frames);

}  // namespace ai

#endif
