#ifndef TASK_ESCORT_HPP
#define TASK_ESCORT_HPP

#include <comp-subordinate.hpp>
#include <memory>
#include <optional>
#include <task-attack.hpp>
#include <task-hunt.hpp>
#include <task-support.hpp>

namespace ai
{
namespace taskdata
{

/**
 * Takes the own slot in the formation of the superior, see ecs::Subordinates.
 * The flying is done by sysMoveCtrl (MoveMode::Follow). Enemies are attacked
 * according to the EscortBehaviour, afterwards the ship returns to its slot. It
 * also does if it gets too far away from the superior (Subordinates::maxDist).
 * Ships with repair turrets, or with fuel as cargo and tractor beams, help
 * others: first the formation, then ships close to it. This comes before
 * fighting. They stay in their slot if they can help from there.
 *
 * If the superior is destroyed, the escorts attack the enemies in the sector.
 */
struct Escort
{
    TASK_HEADER("escort", 30);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        ecs::EntityId superior;
    };
    struct SuperiorInfo
    {
        bool alive = false;
        def::SectorCoords pos;
        std::optional<vec2> slot;  // empty if the ship is no escort anymore
        ecs::EscortBehaviour behaviour = ecs::EscortBehaviour::Defend;
        float maxDist = 0.0f;  // the escorts can go away from it [m]
    };
    struct Support
    {
        support::Job job;
        SupportState state;
        bool leave = false;  // does not work from the slot
    };
    struct State
    {
        // Answer to the last request, only for superiors in other sectors
        std::shared_ptr<std::optional<SuperiorInfo>> request;
        std::optional<SuperiorInfo> superior;
        std::optional<float> range;  // of the own turrets, 0 without [m]
        std::optional<Attack> attack;
        bool returning = false;  // went too far away, back to the formation
        std::optional<Hunt> hunt;  // the superior is destroyed
        std::optional<Support> support;
    };
    Config config;
    State state;

  private:
    static SuperiorInfo read(world::Sector* sector,
                             entt::entity superior,
                             const ecs::EntityId& self);
    /** Empty if the first answer is not there yet */
    std::optional<SuperiorInfo> readSuperior(TaskFunArgs* args);
    TaskFunResult avenge(TaskFunArgs* args);
    /** True while the ship fights outside of the formation */
    bool engage(TaskFunArgs* args, const SuperiorInfo& superior);
    enum class Helps
    {
        No,
        FromSlot,
        Outside,  // flies to the other ship
    };
    /** @param superior  nullptr if it is destroyed */
    Helps help(TaskFunArgs* args, const SuperiorInfo* superior);
    /** At enemies in range, without leaving the formation */
    void shoot(TaskFunArgs* args) const;
};

}  // namespace taskdata
}  // namespace ai

#endif
