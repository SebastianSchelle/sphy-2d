#ifndef TASK_DEFEND_HPP
#define TASK_DEFEND_HPP

#include <task-attack.hpp>

namespace ai
{
namespace taskdata
{

/**
 * Attacks an enemy which got close while the ship was doing something else, see
 * ai::react(). Does not pursue it far away.
 */
struct Defend
{
    TASK_HEADER("defend", 10);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        ecs::EntityId target;
        def::SectorCoords start;  // of the ship
    };
    struct State
    {
        std::optional<Attack> attack;
    };
    Config config;
    State state;
};

/** Flies away from close enemies until there are none anymore */
struct Flee
{
    TASK_HEADER("flee", 30);
    TaskFunResult function(TaskFunArgs* args);

    struct State
    {
        ecs::EntityId enemy = ecs::EntityId::Invalid();
    };
    State state;
};

}  // namespace taskdata
}  // namespace ai

#endif
