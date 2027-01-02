#ifndef TASK_MINE_HPP
#define TASK_MINE_HPP

#include <lib-asteroid.hpp>
#include <optional>
#include <target-tracker.hpp>
#include <task-basic.hpp>

namespace ai
{
namespace taskdata
{

/**
 * Mines the asteroids of the sector, one by one. Prefers fragments to big ones
 * which have to be broken up first. Waits if there are none or if
 * the storage for the ore is full.
 */
struct SectorMine
{
    TASK_HEADER("sector-mine", 30);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        WorkArea area;
        // Only asteroids with this ore, Invalid: all
        gobj::ItemHandle item = gobj::ItemHandle::Invalid();
    };
    Config config;
    struct State
    {
        ecs::EntityId asteroid = ecs::EntityId::Invalid();
        ecs::EntityId skip = ecs::EntityId::Invalid();  // could not be mined
        float startVolume = 0.0f;
        TaskWatchdog watchdog;
    };
    State state;

  private:
    ecs::EntityId findAsteroid(TaskFunArgs* args) const;
};

/**
 * Mines a single asteroid, and its parts if it breaks up. Ends when nothing is
 * left or when the storage for the ore is full.
 */
struct Mine
{
    TASK_HEADER("mine", 30);
    TaskFunResult function(TaskFunArgs* args);
    TaskProgress getProgress(TaskFunArgs* args) const;

    struct Config
    {
        ecs::EntityId asteroid = ecs::EntityId::Invalid();
    };
    Config config;
    struct State
    {
        bool initialized = false;
        ecs::EntityId current = ecs::EntityId::Invalid();
        std::vector<ecs::EntityId> parts;  // still to do
        // Of the current asteroid, to find its parts
        gobj::AsteroidHandle type = gobj::AsteroidHandle::Invalid();
        vec2 pos = vec2(0.0f);
        float size = 0.0f;
        bool searchParts = false;
        TargetTracker tracker;  // while it is in another sector
        TaskProgress progress;
    };
    State state;

  private:
    void addParts(TaskFunArgs* args);
    bool startNextPart(TaskFunArgs* args);
};

}  // namespace taskdata
}  // namespace ai

#endif
