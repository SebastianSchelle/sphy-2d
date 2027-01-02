#ifndef TASK_SALVAGE_HPP
#define TASK_SALVAGE_HPP

#include <target-tracker.hpp>
#include <task-basic.hpp>

namespace ai
{
namespace taskdata
{

/**
 * Salvages the wrecks of the sector, one by one. Waits if there are none or if
 * the storage for the scrap is full. Only uses turrets which are made for it.
 */
struct SectorSalvage
{
    TASK_HEADER("sector-salvage", 30);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        WorkArea area;
    };
    Config config;
    struct State
    {
        ecs::EntityId wreck = ecs::EntityId::Invalid();
        ecs::EntityId skip = ecs::EntityId::Invalid();  // not reachable
        float startHp = 0.0f;
        TaskWatchdog watchdog;
    };
    State state;

  private:
    ecs::EntityId findWreck(TaskFunArgs* args) const;
};

/**
 * Salvages a single wreck. Ends when nothing is left of it or when the storage
 * for the scrap is full.
 */
struct Salvage
{
    TASK_HEADER("salvage", 30);
    TaskFunResult function(TaskFunArgs* args);
    TaskProgress getProgress(TaskFunArgs* args) const;

    struct Config
    {
        ecs::EntityId wreck = ecs::EntityId::Invalid();
    };
    Config config;
    struct State
    {
        TargetTracker tracker;  // while it is in another sector
        TaskProgress progress;
    };
    State state;
};

}  // namespace taskdata
}  // namespace ai

#endif
