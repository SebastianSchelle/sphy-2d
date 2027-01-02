#include "turret-orders.hpp"
#include "drone-orders.hpp"
#include <algorithm>
#include <comp-ai.hpp>
#include <comp-struct.hpp>
#include <comp-turret-groups.hpp>
#include <comp-turret.hpp>
#include <mod-manager.hpp>
#include <sector.hpp>
#include <task-system.hpp>
#include <turret-tool.hpp>

namespace ai
{

using taskdata::Turret;

static ecs::TurretBehaviour getBehaviour(TurretUse use)
{
    switch (use)
    {
        case TurretUse::Mine:
            return ecs::TurretBehaviour::Mine;
        case TurretUse::Salvage:
            return ecs::TurretBehaviour::Salvage;
        default:
            return ecs::TurretBehaviour::Attack;
    }
}

static bool isSuitable(mod::ModManager& modManager,
                       const gobj::mdata::Turret& turret,
                       TurretUse use)
{
    switch (use)
    {
        case TurretUse::Weapon:
            return !mod::isMiningTurret(modManager, turret)
                   && !mod::isSalvageTurret(modManager, turret);
        case TurretUse::Mine:
            return !mod::isSalvageTurret(modManager, turret);
        case TurretUse::Salvage:
            return mod::isSalvageTurret(modManager, turret);
        default:
            return true;
    }
}

/**
 * clb(const gobj::mdata::Turret&, entt::entity, const ecs::TurretGroup&) for
 * the turrets of the ship which can be used, this depends on their group.
 */
template <typename F>
static void
forTurrets(TaskFunArgs* args, const ecs::Hull& hull, TurretUse use, F&& clb)
{
    using Behaviour = ecs::TurretBehaviour;
    auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* groups = reg->try_get<ecs::TurretGroups>(args->entity);
    const auto other = getBehaviour(use);
    for (size_t i = 0; i < hull.modules.size(); ++i)
    {
        const auto& module = hull.modules[i];
        const auto group = groups ? groups->getGroup(i) : ecs::TurretGroup{};
        if (group.behaviour != Behaviour::Auto && group.behaviour != other)
        {
            continue;
        }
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
                item ? std::get_if<gobj::mdata::Turret>(&item->data) : nullptr;
            data && isSuitable(*args->ptrHandle->modManager, *data, use))
        {
            clb(*data, slot->entity, group);
        }
    }
}

/** Carriers can fight without turrets */
static bool hasWeaponDrones(TaskFunArgs* args, TurretUse use)
{
    return (use == TurretUse::Attack || use == TurretUse::Weapon)
           && canUseDrones(args, def::DroneType::Combat);
}

/** Distance from which the drones are sure to reach the target [m] */
static float calcDroneAttackRange(TaskFunArgs* args)
{
    return 0.8f * args->ptrHandle->droneRange;
}

/** Range which is used by the group [m] */
static float calcRange(const gobj::mdata::Turret& data,
                       const ecs::TurretGroup& group)
{
    return group.behaviour == ecs::TurretBehaviour::Auto
               ? data.range
               : 0.01f * float(group.range) * data.range;
}

/** The turret chooses its targets on its own, but this one first */
static bool setPreferred(TaskFunArgs* args,
                         entt::entity turret,
                         const ecs::EntityId& target,
                         uint32_t endFrame)
{
    const auto* ai =
        args->sector->getRegistry()->getRegistry()->try_get<ecs::Ai>(turret);
    auto* stack = ai ? args->sector->getTaskSystem().getTaskStack(
                           TaskStackHandle(ai->stackHandle))
                     : nullptr;
    auto* task = stack ? stack->getCurrentTask() : nullptr;
    auto* current = task ? std::get_if<Turret>(task) : nullptr;
    auto* config =
        current
            ? std::get_if<Turret::ConfigAttackAll>(&current->config.configData)
            : nullptr;
    if (!config)
    {
        return false;
    }
    config->preferred = target;
    config->preferredUntil = endFrame;
    return true;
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
        // Working ships can shoot at enemies, see ai::react()
        const auto* attack =
            std::get_if<Turret::ConfigAttack>(&current->config.configData);
        if (attack && order.mode != Turret::Mode::Attack
            && args->ptrHandle->frameCnt <= attack->endFrame)
        {
            return true;
        }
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

std::optional<TurretRange>
getTurretRange(TaskFunArgs* args, const ecs::Hull& hull, TurretUse use)
{
    std::optional<TurretRange> range;
    forTurrets(args,
               hull,
               use,
               [&](const gobj::mdata::Turret& data,
                   entt::entity,
                   const ecs::TurretGroup& group)
               {
                   const float value = calcRange(data, group);
                   range = range ? TurretRange{std::min(range->min, value),
                                               std::max(range->max, value)}
                                 : TurretRange{value, value};
               });
    if (!range && hasWeaponDrones(args, use))
    {
        const float value = calcDroneAttackRange(args);
        return TurretRange{value, value};
    }
    return range;
}

vector<TurretArc> getTurretArcs(TaskFunArgs* args, const ecs::Hull& hull)
{
    vector<TurretArc> arcs;
    const auto& reg = *args->sector->getRegistry()->getRegistry();
    const float rot = reg.get<ecs::Transform>(args->entity).rot;
    forTurrets(args,
               hull,
               TurretUse::Attack,
               [&](const gobj::mdata::Turret&,
                   entt::entity turret,
                   const ecs::TurretGroup&)
               {
                   const auto* transform = reg.try_get<ecs::Transform>(turret);
                   const auto* comp = reg.try_get<ecs::Turret>(turret);
                   if (transform && comp)
                   {
                       arcs.push_back({.mount = transform->rot - rot,
                                       .min = comp->minAngle,
                                       .max = comp->maxAngle});
                   }
               });
    return arcs;
}

float orderTurretsAttack(TaskFunArgs* args,
                         const ecs::Hull& hull,
                         const ecs::EntityId& target,
                         uint32_t frames,
                         TurretUse use)
{
    const Turret::Config order{
        .mode = Turret::Mode::Attack,
        .configData = Turret::ConfigAttack{
            .target = target, .endFrame = args->ptrHandle->frameCnt + frames}};
    float range = 0.0f;
    forTurrets(
        args,
        hull,
        use,
        [&](const gobj::mdata::Turret& data,
            entt::entity turret,
            const ecs::TurretGroup& group)
        {
            const bool isAuto = group.behaviour == ecs::TurretBehaviour::Auto;
            if (isAuto ? giveOrder(args, turret, order)
                       : setPreferred(args,
                                      turret,
                                      target,
                                      args->ptrHandle->frameCnt + frames))
            {
                range = std::max(range, calcRange(data, group));
            }
        });
    orderDrones(args, target, frames);
    return range <= 0.0f && hasWeaponDrones(args, use)
               ? calcDroneAttackRange(args)
               : range;
}

static void orderTurretsWork(TaskFunArgs* args,
                             const ecs::Hull& hull,
                             const ecs::EntityId& target,
                             uint32_t frames,
                             TurretUse use)
{
    const Turret::Config order{
        .mode = use == TurretUse::Salvage ? Turret::Mode::Salvage
                                          : Turret::Mode::Mine,
        .configData =
            Turret::ConfigMine{.endFrame = args->ptrHandle->frameCnt + frames,
                               .preferred = target}};
    forTurrets(args,
               hull,
               use,
               [&](const gobj::mdata::Turret&,
                   entt::entity turret,
                   const ecs::TurretGroup& group)
               {
                   if (group.behaviour == ecs::TurretBehaviour::Auto)
                   {
                       giveOrder(args, turret, order);
                   }
               });
}

void orderTurretsMine(TaskFunArgs* args,
                      const ecs::Hull& hull,
                      const ecs::EntityId& target,
                      uint32_t frames)
{
    orderTurretsWork(args, hull, target, frames, TurretUse::Mine);
}

void orderTurretsSalvage(TaskFunArgs* args,
                         const ecs::Hull& hull,
                         const ecs::EntityId& target,
                         uint32_t frames)
{
    orderTurretsWork(args, hull, target, frames, TurretUse::Salvage);
}

}  // namespace ai
