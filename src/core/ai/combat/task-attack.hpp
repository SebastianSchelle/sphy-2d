#ifndef TASK_ATTACK_HPP
#define TASK_ATTACK_HPP

#include <combat-stance.hpp>
#include <hit-and-run.hpp>
#include <target-tracker.hpp>
#include <task.hpp>

namespace ai
{
namespace taskdata
{

/**
 * Attacks a ship until it is destroyed: flies with the MoveCtrl and commands
 * all turrets of the ship. The tactics are a setting of it, see ecs::Combat.
 */
struct Attack
{
    TASK_HEADER("attack", 10);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        ecs::EntityId target;
    };
    struct State
    {
        TargetTracker tracker;
        HitAndRun hitAndRun;
        CombatStance stance;
    };
    Config config;
    State state;

  private:
    void flyHitAndRun(TaskFunArgs* args, const TargetInfo& target, float range);
    void flyStance(TaskFunArgs* args,
                   const TargetInfo& target,
                   ecs::AttackTactics tactics);
    /** From the ship */
    static vec2 calcToTarget(TaskFunArgs* args, const TargetInfo& target);
};

}  // namespace taskdata
}  // namespace ai

#endif
