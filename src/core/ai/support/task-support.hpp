#ifndef TASK_SUPPORT_HPP
#define TASK_SUPPORT_HPP

#include <support.hpp>
#include <target-tracker.hpp>
#include <task-basic.hpp>

namespace ai
{

/** Of a task which helps others, also see Escort */
struct SupportState
{
    ecs::EntityId target = ecs::EntityId::Invalid();
    ecs::EntityId skip = ecs::EntityId::Invalid();  // not reachable
    TaskProgress progress;
    float level = 0.0f;  // see support::readLevel()
    TaskWatchdog watchdog;
    TargetTracker tracker;  // while it is in another sector

    void start(const ecs::EntityId& newTarget);
    /** Each time the target got something is a new step */
    void updateProgress(float newLevel, float way);
};

namespace taskdata
{

/**
 * Pushes supplies to other ships of the own faction which have too little of
 * them, one by one. Members of the own formation first, then others in the
 * area. Waits if nobody needs it.
 */
struct SectorResupply
{
    TASK_HEADER("sector-resupply", 30);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        WorkArea area;
        support::Supplies supplies;
    };
    Config config;
    SupportState state;
};

/** Supplies a single ship, ends when it has enough */
struct Resupply
{
    TASK_HEADER("resupply", 30);
    TaskFunResult function(TaskFunArgs* args);
    TaskProgress getProgress(TaskFunArgs* args) const;

    struct Config
    {
        ecs::EntityId target = ecs::EntityId::Invalid();
        support::Supplies supplies;
    };
    Config config;
    SupportState state;
};

}  // namespace taskdata
}  // namespace ai

#endif
