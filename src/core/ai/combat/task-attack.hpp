#ifndef TASK_ATTACK_HPP
#define TASK_ATTACK_HPP

#include <hit-and-run.hpp>
#include <target-tracker.hpp>
#include <task.hpp>

namespace ecs
{
struct Hull;
}

namespace ai
{
namespace taskdata
{

enum class AttackTactics : uint8_t
{
    HitAndRun,       // fast passes, turns outside of the weapon range
    StrafeAndShoot,  // todo: keeps the distance and circles around the target
    Broadside,       // todo: shows the side with most turrets
};

/**
 * Attacks a ship until it is destroyed: flies with the MoveCtrl and commands
 * all turrets of the ship.
 */
struct Attack
{
    TASK_HEADER("attack", 10);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        ecs::EntityId target;
        // todo: from the settings of the ship
        AttackTactics tactics = AttackTactics::HitAndRun;
    };
    struct State
    {
        TargetTracker tracker;
        HitAndRun hitAndRun;
    };
    Config config;
    State state;

  private:
    /** Returns the longest range, 0 without turrets */
    float commandTurrets(TaskFunArgs* args, const ecs::Hull& hull) const;
    void flyHitAndRun(TaskFunArgs* args, const TargetInfo& target, float range);
};

}  // namespace taskdata
}  // namespace ai

#endif
