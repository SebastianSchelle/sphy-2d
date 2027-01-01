#ifndef TASK_MINE_HPP
#define TASK_MINE_HPP

#include <optional>
#include <task.hpp>

namespace ai
{
namespace taskdata
{

/**
 * Mines the asteroids of the sector, one by one. Waits if there are none or if
 * the storage for the ore is full.
 */
struct SectorMine
{
    TASK_HEADER("sector-mine", 30);
    TaskFunResult function(TaskFunArgs* args);

    struct State
    {
        ecs::EntityId asteroid = ecs::EntityId::Invalid();
        ecs::EntityId skip = ecs::EntityId::Invalid();  // could not be mined
        float startVolume = 0.0f;
        TaskWatchdog watchdog;
        std::optional<float> minRange;  // of the turrets, 0 without [m]
    };
    State state;

  private:
    ecs::EntityId findAsteroid(TaskFunArgs* args) const;
};

}  // namespace taskdata
}  // namespace ai

#endif
