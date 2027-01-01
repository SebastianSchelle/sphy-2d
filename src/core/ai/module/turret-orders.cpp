#include "turret-orders.hpp"
#include <algorithm>
#include <comp-ai.hpp>
#include <comp-struct.hpp>
#include <mod-manager.hpp>
#include <sector.hpp>
#include <task-system.hpp>

namespace ai
{

using taskdata::Turret;

/** clb(const gobj::mdata::Turret&, entt::entity) for turrets of the ship */
template <typename F>
static void forTurrets(TaskFunArgs* args, const ecs::Hull& hull, F&& clb)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    for (const auto& module : hull.modules)
    {
        const auto* slot =
            args->ptrHandle->registryMapping->getEntity(module.entityId);
        if (module.slotType != gobj::ModuleType::Turret || !slot
            || slot->sectorId != args->sector->getId())
        {
            continue;
        }
        const auto* comp = reg->try_get<ecs::Module>(slot->entity);
        const auto* item =
            comp ? args->ptrHandle->modManager->getModuleLib().getItem(
                       gobj::ModuleHandle(comp->moduleHandle))
                 : nullptr;
        if (const auto* data =
                item ? std::get_if<gobj::mdata::Turret>(&item->data) : nullptr)
        {
            clb(*data, slot->entity);
        }
    }
}

static bool
giveOrder(TaskFunArgs* args, entt::entity turret, const Turret::Config& order)
{
    auto* ai =
        args->sector->getRegistry()->getRegistry()->try_get<ecs::Ai>(turret);
    auto* stack = ai ? args->sector->getTaskSystem().getTaskStack(
                           TaskStackHandle(ai->stackHandle))
                     : nullptr;
    if (!stack)
    {
        return false;
    }
    auto* task = stack->getCurrentTask();
    auto* current = task ? std::get_if<Turret>(task) : nullptr;
    if (current && current->isOrder())
    {
        const bool sameMode = current->config.mode == order.mode;
        current->config = order;
        if (sameMode)
        {
            return true;
        }
    }
    else
    {
        stack->addTaskFirst(Turret{.config = order});
    }
    ai->nextRunFrame = args->ptrHandle->frameCnt;
    return true;
}

std::optional<TurretRange> getTurretRange(TaskFunArgs* args,
                                          const ecs::Hull& hull)
{
    std::optional<TurretRange> range;
    forTurrets(args,
               hull,
               [&](const gobj::mdata::Turret& data, entt::entity)
               {
                   range = range ? TurretRange{std::min(range->min, data.range),
                                               std::max(range->max, data.range)}
                                 : TurretRange{data.range, data.range};
               });
    return range;
}

vector<TurretArc> getTurretArcs(TaskFunArgs* args, const ecs::Hull& hull)
{
    vector<TurretArc> arcs;
    const auto& reg = *args->sector->getRegistry()->getRegistry();
    const float rot = reg.get<ecs::Transform>(args->entity).rot;
    forTurrets(args,
               hull,
               [&](const gobj::mdata::Turret& data, entt::entity turret)
               {
                   const auto* transform = reg.try_get<ecs::Transform>(turret);
                   arcs.push_back(
                       {.mount = transform ? transform->rot - rot : 0.0f,
                        .min = data.minAngle,
                        .max = data.maxAngle});
               });
    return arcs;
}

float orderTurretsAttack(TaskFunArgs* args,
                         const ecs::Hull& hull,
                         const ecs::EntityId& target,
                         uint32_t frames)
{
    const Turret::Config order{
        .mode = Turret::Mode::Attack,
        .configData = Turret::ConfigAttack{
            .target = target, .endFrame = args->ptrHandle->frameCnt + frames}};
    float range = 0.0f;
    forTurrets(args,
               hull,
               [&](const gobj::mdata::Turret& data, entt::entity turret)
               {
                   if (giveOrder(args, turret, order))
                   {
                       range = std::max(range, data.range);
                   }
               });
    return range;
}

void orderTurretsMine(TaskFunArgs* args, const ecs::Hull& hull, uint32_t frames)
{
    const Turret::Config order{
        .mode = Turret::Mode::Mine,
        .configData =
            Turret::ConfigMine{.endFrame = args->ptrHandle->frameCnt + frames}};
    forTurrets(args,
               hull,
               [&](const gobj::mdata::Turret&, entt::entity turret)
               { giveOrder(args, turret, order); });
}

}  // namespace ai
