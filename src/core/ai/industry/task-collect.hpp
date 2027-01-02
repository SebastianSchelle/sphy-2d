#ifndef TASK_COLLECT_HPP
#define TASK_COLLECT_HPP

#include <comp-collect-filter.hpp>
#include <optional>
#include <task-basic.hpp>

namespace ai
{
namespace taskdata
{

/** Collects the items of the sector which fit into the storage, one by one */
struct SectorCollect
{
    TASK_HEADER("sector-collect", 60);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        WorkArea area;
        // Only the items, without it the filter of the ship is used
        std::optional<ecs::CollectFilter> filter;
    };
    Config config;
    struct State
    {
        std::optional<CollectItem> collect;
        GenericHandle32 skip = GenericHandle32::Invalid();  // not reachable
        TaskWatchdog watchdog;
    };
    State state;

  private:
    /** Empty if there is no item */
    std::optional<CollectItem> findItem(TaskFunArgs* args) const;
};

}  // namespace taskdata
}  // namespace ai

#endif
