#ifndef TASK_HUNT_HPP
#define TASK_HUNT_HPP

#include <optional>
#include <task-attack.hpp>

namespace ai
{
namespace taskdata
{

/** Attacks the ships of all other factions in the sector, one by one */
struct Hunt
{
    TASK_HEADER("hunt", 60);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        AttackTactics tactics = AttackTactics::HitAndRun;
    };
    struct State
    {
        std::optional<Attack> attack;
    };
    Config config;
    State state;

  private:
    /** A close enemy, Invalid if there is none */
    static ecs::EntityId findTarget(TaskFunArgs* args);
};

}  // namespace taskdata
}  // namespace ai

#endif
