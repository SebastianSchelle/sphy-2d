#include "turret-groups.hpp"
#include <comp-ai.hpp>
#include <comp-struct.hpp>
#include <comp-turret.hpp>
#include <sector.hpp>
#include <task-system.hpp>
#include <turret-tool.hpp>

namespace ai::turretgroups
{

using taskdata::Turret;

namespace
{

struct TurretRef
{
    entt::entity entity = entt::null;
    ecs::Ai* ai = nullptr;
    TaskStack* stack = nullptr;
};

TurretRef findTurret(ecs::PtrHandle* ptrHandle,
                     world::Sector* sector,
                     const ecs::ModuleRef& module)
{
    const auto* slot = ptrHandle->registryMapping->getEntity(module.entityId);
    if (module.slotType != gobj::ModuleType::Turret || !slot
        || slot->sectorId != sector->getId())
    {
        return {};
    }
    auto* reg = sector->getRegistry()->getRegistry();
    auto* ai = reg->try_get<ecs::Ai>(slot->entity);
    auto* stack = ai ? sector->getTaskSystem().getTaskStack(
                           TaskStackHandle(ai->stackHandle))
                     : nullptr;
    return {.entity = slot->entity, .ai = ai, .stack = stack};
}

taskdata::TaskData makeAutoTask(Turret::Mode mode)
{
    switch (mode)
    {
        case Turret::Mode::Player:
            return Turret{
                .config = {.mode = mode, .configData = Turret::ConfigPlayer{}}};
        case Turret::Mode::Mine:
        case Turret::Mode::Salvage:
        case Turret::Mode::Repair:
            return Turret{
                .config = {.mode = mode, .configData = Turret::ConfigMine{}}};
        default:
            return taskdata::Idle{};
    }
}

taskdata::TaskData makeTask(const ecs::TurretGroup& group, Turret::Mode mode)
{
    const float range = 0.01f * float(group.range);
    switch (group.behaviour)
    {
        case ecs::TurretBehaviour::Attack:
            return Turret{
                .config = {.mode = Turret::Mode::AttackAll,
                           .configData = Turret::ConfigAttackAll{
                               .priority = group.priority, .range = range}}};
        case ecs::TurretBehaviour::Mine:
            return Turret{
                .config = {.mode = Turret::Mode::Mine,
                           .configData = Turret::ConfigMine{.range = range}}};
        case ecs::TurretBehaviour::Salvage:
            return Turret{
                .config = {.mode = Turret::Mode::Salvage,
                           .configData = Turret::ConfigMine{.range = range}}};
        case ecs::TurretBehaviour::Repair:
            return Turret{
                .config = {.mode = Turret::Mode::Repair,
                           .configData = Turret::ConfigMine{.range = range}}};
        case ecs::TurretBehaviour::Hold:
            return taskdata::Idle{};
        default:
            return makeAutoTask(mode);
    }
}

void setTask(ecs::PtrHandle* ptrHandle,
             world::Sector* sector,
             const TurretRef& turret,
             const taskdata::TaskData& task)
{
    if (!turret.stack)
    {
        return;
    }
    auto* reg = sector->getRegistry()->getRegistry();
    if (auto* comp = reg->try_get<ecs::Turret>(turret.entity))
    {
        comp->switchOff();
    }
    turret.stack->setDefaultTask(task);
    turret.stack->addTaskReplaceAll(task);
    turret.ai->nextRunFrame = ptrHandle->frameCnt + 1;
}

/** Created when it is needed the first time */
ecs::TurretGroups& getGroups(ecs::PtrHandle* ptrHandle,
                             world::Sector* sector,
                             entt::entity ship,
                             const ecs::Hull& hull)
{
    auto* reg = sector->getRegistry()->getRegistry();
    auto& groups = reg->get_or_emplace<ecs::TurretGroups>(ship);
    for (size_t i = groups.slots.size(); i < hull.modules.size(); ++i)
    {
        auto& slot = groups.slots.emplace_back();
        const auto turret = findTurret(ptrHandle, sector, hull.modules[i]);
        const auto* task =
            turret.stack ? std::get_if<Turret>(&turret.stack->getDefaultTask())
                         : nullptr;
        slot.autoMode = uint8_t(task ? task->config.mode : Turret::Mode::None);
    }
    return groups;
}

void apply(ecs::PtrHandle* ptrHandle,
           world::Sector* sector,
           const ecs::Hull& hull,
           const ecs::TurretGroups& groups,
           size_t module)
{
    setTask(ptrHandle,
            sector,
            findTurret(ptrHandle, sector, hull.modules[module]),
            makeTask(groups.getGroup(module),
                     Turret::Mode(groups.slots[module].autoMode)));
}

}  // namespace

bool assign(ecs::PtrHandle* ptrHandle,
            world::Sector* sector,
            entt::entity ship,
            size_t module,
            size_t group)
{
    const auto* hull =
        sector->getRegistry()->getRegistry()->try_get<ecs::Hull>(ship);
    if (!hull || group >= ecs::TurretGroups::kMaxGroups
        || module >= hull->modules.size()
        || hull->modules[module].slotType != gobj::ModuleType::Turret)
    {
        return false;
    }
    auto& groups = getGroups(ptrHandle, sector, ship, *hull);
    auto& slot = groups.slots[module];
    const auto last = groups.getGroup(module);
    slot.group = uint8_t(group);
    if (groups.getGroup(module) != last)
    {
        apply(ptrHandle, sector, *hull, groups, module);
    }
    return true;
}

bool configure(ecs::PtrHandle* ptrHandle,
               world::Sector* sector,
               entt::entity ship,
               size_t group,
               const ecs::TurretGroup& settings)
{
    const auto* hull =
        sector->getRegistry()->getRegistry()->try_get<ecs::Hull>(ship);
    if (!hull || group >= ecs::TurretGroups::kMaxGroups || !settings.isValid())
    {
        return false;
    }
    auto& groups = getGroups(ptrHandle, sector, ship, *hull);
    if (groups.groups[group] == settings)
    {
        return true;
    }
    groups.groups[group] = settings;
    for (size_t i = 0; i < hull->modules.size(); ++i)
    {
        if (groups.slots[i].group == group)
        {
            apply(ptrHandle, sector, *hull, groups, i);
        }
    }
    return true;
}

Turret::Mode getDefaultMode(mod::ModManager& modManager,
                            const gobj::mdata::Turret& turret)
{
    return mod::isSalvageTurret(modManager, turret)  ? Turret::Mode::Salvage
           : mod::isRepairTurret(modManager, turret) ? Turret::Mode::Repair
                                                     : Turret::Mode::Mine;
}

void setAutoMode(ecs::PtrHandle* ptrHandle,
                 world::Sector* sector,
                 entt::entity ship,
                 Turret::Mode mode)
{
    auto* reg = sector->getRegistry()->getRegistry();
    const auto* hull = reg->try_get<ecs::Hull>(ship);
    if (!hull)
    {
        return;
    }
    auto* groups = reg->try_get<ecs::TurretGroups>(ship);
    for (size_t i = 0; i < hull->modules.size(); ++i)
    {
        if (groups && i < groups->slots.size())
        {
            groups->slots[i].autoMode = uint8_t(mode);
        }
        if (!groups
            || groups->getGroup(i).behaviour == ecs::TurretBehaviour::Auto)
        {
            setTask(ptrHandle,
                    sector,
                    findTurret(ptrHandle, sector, hull->modules[i]),
                    makeAutoTask(mode));
        }
    }
}

}  // namespace ai::turretgroups
