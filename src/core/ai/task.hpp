#ifndef TASK_HPP
#define TASK_HPP

#include <comp-ident.hpp>
#include <entt/entt.hpp>
#include <ptr-handle.hpp>
#include <world-def.hpp>

namespace world
{
class Sector;
}

#define TASK_HEADER(name, defaultInterval)                                     \
    static constexpr string NAME = name;                                       \
    static constexpr uint32_t ID = hashConst(NAME.c_str());                    \
    static constexpr uint32_t DEFAULT_INTERVAL = defaultInterval;
#define SCHED_NEXT(interval) *args->nextRunFrame = args->ptrHandle->frameCnt + (interval);

namespace ai
{

enum class TaskFunResult
{
    Done,
    Failed,
    Continue,
    NoStack,
    NoTask,
    EcsCompMissing,
};

struct TaskFunArgs
{
    ecs::EntityId entityId;
    entt::entity entity;
    ecs::PtrHandle* ptrHandle;
    uint32_t* nextRunFrame;
    world::Sector* sector;
    // Set by the task stack, for nodes without a halt
    bool hasNext = false;  // another task follows
    std::optional<def::SectorCoords> nextPos = std::nullopt;  // of that task
    bool nextStop = true;
};

typedef TaskFunResult (*TaskFunction)(TaskFunArgs* args);

/**
 * 1..1.5, for the distance to a possible target. Different for each pair, so
 * not all ships of a group choose the same one.
 */
inline float calcSpreadFactor(const ecs::EntityId& self, uint32_t targetIdx)
{
    const uint32_t hash =
        (targetIdx * 2654435761u) ^ (self.index * 2246822519u);
    return 1.0f + 0.5f * float(hash >> 24) / 255.0f;
}

/**
 * Simple measure how far a task is, only has to increase while it makes
 * progress. Tasks with a function
 *     TaskProgress getProgress(TaskFunArgs* args) const;
 * are removed if there is no progress for some time. It is called after each
 * run of the task, so it has to be cheap.
 */
struct TaskProgress
{
    uint32_t step = 0;   // e.g. index of the waypoint, a change is progress
    float value = 0.0f;  // e.g. negative distance [m], higher is better
};

/** Checks if a task still makes progress */
class TaskWatchdog
{
  public:
    /** Smaller improvements are only noise, e.g. of a blocked ship */
    static constexpr float kMinImprovement = 1.0f;

    /**
     * @param now, timeout  [us]
     * @return  false if there was no progress for longer than timeout
     */
    bool update(const TaskProgress& progress, long now, long timeout)
    {
        if (!started || progress.step != best.step
            || progress.value >= best.value + kMinImprovement)
        {
            started = true;
            best = progress;
            lastImprovement = now;
            return true;
        }
        return now - lastImprovement <= timeout;
    }
    /** Has to be called when another task starts */
    void reset()
    {
        started = false;
    }

  private:
    bool started = false;
    TaskProgress best;
    long lastImprovement = 0;
};

}  // namespace ai

#endif
