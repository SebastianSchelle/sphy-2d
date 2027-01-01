#include "enemy-search.hpp"
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <sector.hpp>

namespace ai
{

ecs::EntityId findEnemy(TaskFunArgs* args,
                        const std::optional<SearchArea>& area)
{
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* own = reg->try_get<ecs::FactionId>(args->entity);
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    if (!own || !transform || own->faction == GenericHandle::Invalid())
    {
        return ecs::EntityId::Invalid();
    }
    auto& targets = args->sector->getTaskSystem().getTargets();
    if (!targets.isCurrent(args->ptrHandle->frameCnt))
    {
        targets.rebuild(
            args->ptrHandle->frameCnt,
            [reg](vector<TargetList::Target>& list)
            {
                // Wrecks have no faction
                for (const auto [entity, id, faction, hull, tr] :
                     reg->view<ecs::EntityId,
                               ecs::FactionId,
                               ecs::Hull,
                               ecs::Transform>()
                         .each())
                {
                    if (hull.hp > 0.0f
                        && faction.faction != GenericHandle::Invalid())
                    {
                        list.push_back({.pos = tr.pos,
                                        .id = id,
                                        .faction = faction.faction});
                    }
                }
            });
    }
    const auto* target = targets.findClosest(
        transform->pos,
        own->faction,
        area,
        [args](const ecs::EntityId& id)
        { return calcSpreadFactor(args->entityId, id.index); });
    return target ? target->id : ecs::EntityId::Invalid();
}

}  // namespace ai
