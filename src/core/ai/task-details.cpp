#include <task-details.hpp>

namespace ai
{

using shipdetails::Task;
using shipdetails::TaskKind;

namespace
{

struct TaskDescriber
{
    const def::SectorPos& coords;

    Task operator()(const taskdata::Idle&)
    {
        return {.kind = TaskKind::Idle};
    }
    Task operator()(const taskdata::UniversePatrol& task)
    {
        Task result{.kind = TaskKind::UniversePatrol};
        if (task.state.initialized)
        {
            result.pos = task.state.randomPos;
        }
        return result;
    }
    Task operator()(const taskdata::SectorPatrol& task)
    {
        Task result{.kind = TaskKind::SectorPatrol};
        if (task.state.initialized)
        {
            result.pos = task.state.randomPos;
        }
        return result;
    }
    Task operator()(const taskdata::Patrol& task)
    {
        Task result{.kind = TaskKind::Patrol};
        const size_t current = task.state.currentWayPointIndex;
        if (current < task.config.wayPoints.size())
        {
            result.pos = task.config.wayPoints[current].pos;
        }
        return result;
    }
    Task operator()(const taskdata::Goto& task)
    {
        return {.kind = TaskKind::Goto, .pos = task.config.target.pos};
    }
    Task operator()(const taskdata::CollectItem& task)
    {
        return {.kind = TaskKind::Collect, .pos = task.config.pos};
    }
    Task operator()(const taskdata::Follow& task)
    {
        return {.kind = TaskKind::Follow, .target = task.config.target};
    }
    Task operator()(const taskdata::Attack& task)
    {
        return {.kind = TaskKind::Attack, .target = task.config.target};
    }
    Task operator()(const taskdata::Defend& task)
    {
        return {.kind = TaskKind::Defend, .target = task.config.target};
    }
    Task operator()(const taskdata::Flee& task)
    {
        return {.kind = TaskKind::Flee, .target = task.state.enemy};
    }
    Task operator()(const taskdata::Hunt& task)
    {
        Task result{.kind = TaskKind::Hunt};
        if (task.state.attack)
        {
            result.target = task.state.attack->config.target;
        }
        return result;
    }
    Task operator()(const taskdata::Escort& task)
    {
        if (task.state.hunt)
        {
            return (*this)(*task.state.hunt);  // the superior is destroyed
        }
        return {.kind = TaskKind::Escort, .target = task.config.superior};
    }
    Task operator()(const taskdata::SectorMine& task)
    {
        return {.kind = TaskKind::SectorMine, .target = task.state.asteroid};
    }
    Task operator()(const taskdata::Mine& task)
    {
        return {.kind = TaskKind::Mine,
                .target = task.state.initialized ? task.state.current
                                                 : task.config.asteroid};
    }
    Task operator()(const taskdata::SectorSalvage& task)
    {
        return {.kind = TaskKind::SectorSalvage, .target = task.state.wreck};
    }
    Task operator()(const taskdata::Salvage& task)
    {
        return {.kind = TaskKind::Salvage, .target = task.config.wreck};
    }
    Task operator()(const taskdata::SectorRepair& task)
    {
        return {.kind = TaskKind::SectorRepair, .target = task.state.target};
    }
    Task operator()(const taskdata::Repair& task)
    {
        return {.kind = TaskKind::Repair, .target = task.config.target};
    }
    Task operator()(const taskdata::SectorResupply& task)
    {
        return {.kind = TaskKind::SectorResupply, .target = task.state.target};
    }
    Task operator()(const taskdata::Resupply& task)
    {
        return {.kind = TaskKind::Resupply, .target = task.config.target};
    }
    Task operator()(const taskdata::SectorCollect& task)
    {
        Task result{.kind = TaskKind::SectorCollect};
        if (task.state.collect)
        {
            result.pos = task.state.collect->config.pos;
        }
        return result;
    }
    Task operator()(const taskdata::DebugLog&)
    {
        return {.kind = TaskKind::Other};
    }
    Task operator()(const taskdata::Turret&)
    {
        return {.kind = TaskKind::Other};
    }
};

}  // namespace

Task describeTask(const taskdata::TaskData& task, const def::SectorPos& coords)
{
    return std::visit(TaskDescriber{.coords = coords}, task);
}

/** nullptr if the task has none */
static const taskdata::WorkArea* getArea(const taskdata::TaskData& task)
{
    return std::visit(
        [](const auto& data) -> const taskdata::WorkArea*
        {
            if constexpr (requires { data.config.area; })
            {
                return &data.config.area;
            }
            else
            {
                return nullptr;
            }
        },
        task);
}

shipdetails::TaskSettings describeSettings(const taskdata::TaskData& task)
{
    shipdetails::TaskSettings settings{.kind = describeTask(task, {}).kind};
    if (const auto* area = getArea(task))
    {
        settings.radius = area->radius;
    }
    std::visit(
        [&settings](const auto& data)
        {
            if constexpr (requires { data.config.allowedPosError; })
            {
                settings.posError = data.config.allowedPosError;
            }
            if constexpr (requires {
                              data.config.area;
                              data.config.item;
                          })
            {
                settings.item = data.config.item.toGenericHandle();
            }
            if constexpr (requires { data.config.supplies; })
            {
                settings.fuel = data.config.supplies.fuel;
            }
            if constexpr (requires { data.config.filter; })
            {
                settings.ownFilter = data.config.filter.has_value();
                settings.filter =
                    data.config.filter.value_or(ecs::CollectFilter{});
            }
        },
        task);
    return settings;
}

std::optional<taskdata::TaskData>
makeDefaultTask(const shipdetails::TaskSettings& settings,
                const def::SectorCoords& pos,
                const taskdata::TaskData& last)
{
    taskdata::WorkArea area{.radius = settings.radius, .center = pos};
    if (const auto* lastArea = getArea(last);
        lastArea && lastArea->isLimited() && !settings.recenter)
    {
        area.center = lastArea->center;
    }
    const gobj::ItemHandle item(settings.item);
    switch (settings.kind)
    {
        case TaskKind::Idle:
            return taskdata::Idle{};
        case TaskKind::SectorPatrol:
            return taskdata::SectorPatrol{
                .config = {.allowedPosError = settings.posError, .area = area}};
        case TaskKind::UniversePatrol:
            return taskdata::UniversePatrol{
                .config = {.allowedPosError = settings.posError}};
        case TaskKind::SectorMine:
            return taskdata::SectorMine{.config = {.area = area, .item = item}};
        case TaskKind::SectorSalvage:
            return taskdata::SectorSalvage{.config = {.area = area}};
        case TaskKind::SectorRepair:
            return taskdata::SectorRepair{.config = {.area = area}};
        case TaskKind::SectorResupply:
            return taskdata::SectorResupply{
                .config = {.area = area, .supplies = {.fuel = settings.fuel}}};
        case TaskKind::SectorCollect:
        {
            taskdata::SectorCollect task{.config = {.area = area}};
            if (settings.ownFilter)
            {
                task.config.filter = settings.filter;
            }
            return task;
        }
        case TaskKind::Hunt:
            return taskdata::Hunt{.config = {.area = area}};
        default:
            return std::nullopt;
    }
}

}  // namespace ai
