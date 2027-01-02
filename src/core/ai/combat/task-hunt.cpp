#include "task-hunt.hpp"
#include <comp-phy.hpp>
#include <enemy-search.hpp>
#include <reaction.hpp>
#include <sector.hpp>

namespace ai
{
namespace taskdata
{

TaskFunResult Hunt::function(TaskFunArgs* args)
{
    auto* moveCtrl =
        args->sector->getRegistry()->getRegistry()->try_get<ecs::MoveCtrl>(
            args->entity);
    SCHED_NEXT(DEFAULT_INTERVAL);
    if (!moveCtrl)
    {
        return TaskFunResult::EcsCompMissing;
    }
    if (mustRetreat(args))
    {
        state.attack.reset();
        config.area.wait(args);
        return TaskFunResult::Continue;
    }
    if (!state.attack)
    {
        std::optional<SearchArea> area;
        if (config.area.isLimited())
        {
            area = SearchArea{.center = config.area.getCenter(args),
                              .radius = config.area.radius};
        }
        const auto target = findEnemy(args, area);
        if (target == ecs::EntityId::Invalid())
        {
            config.area.wait(args);
            return TaskFunResult::Continue;
        }
        state.attack = Attack{.config = {.target = target}};
    }
    const auto result = state.attack->function(args);
    if (result != TaskFunResult::Continue)
    {
        state.attack.reset();
        // The next target at once, but not if the ship can not attack at all
        SCHED_NEXT(result == TaskFunResult::Done ? 1 : 600);
    }
    return TaskFunResult::Continue;
}

}  // namespace taskdata
}  // namespace ai
