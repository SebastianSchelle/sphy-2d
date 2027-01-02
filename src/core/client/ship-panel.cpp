#include "ship-panel.hpp"
#include "object-info.hpp"
#include <comp-storage.hpp>
#include <comp-struct.hpp>
#include <comp-subordinate.hpp>
#include <comp-tag.hpp>
#include <hangar-tool.hpp>
#include <lib-asteroid.hpp>
#include <protocol.hpp>
#include <unordered_set>
#include <wreck.hpp>

namespace sphyc
{

using shipdetails::TaskKind;

void ShipPanel::setShip(const ecs::EntityId& id)
{
    if (id == ship)
    {
        return;
    }
    ship = id;
    details.reset();
    updated = true;
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::SUB_SHIP_DETAILS, 0);
    mcomp.ser->object(ship);
    mcomp.execute(sendQueue);
}

bool ShipPanel::isShip(const ecs::EntityId& id)
{
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(id, false);
    return reg.valid(entity) && reg.all_of<ecs::Hull>(entity)
           && !ecs::wreck::isWreck(reg, entity);
}

void ShipPanel::receive(bitsery::Deserializer<InputAdapter>& cmddes)
{
    shipdetails::Details received;
    if (!shipdetails::read(cmddes, received))
    {
        LG_W("Invalid ship details received");
        return;
    }
    if (received.ship == ship)  // else the selection has changed
    {
        details = std::move(received);
        updated = true;
    }
}

void ShipPanel::clear()
{
    ship = ecs::EntityId::Invalid();
    details.reset();
}

void ShipPanel::eject(const GenericHandle& item)
{
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(ship, false);
    const auto* storage =
        reg.valid(entity) ? reg.try_get<ecs::Storage>(entity) : nullptr;
    if (!storage)
    {
        return;
    }
    const auto it =
        std::ranges::find(storage->slots, item, &ecs::StorageSlot::itemHandle);
    if (it == storage->slots.end())
    {
        return;
    }
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::SEL_CMD_EJECT, 0);
    mcomp.ser->object(ship);
    mcomp.ser->object(item);
    mcomp.ser->value4b(it->quantity);
    mcomp.execute(sendQueue);
}

void ShipPanel::setDefaultTask(const shipdetails::TaskSettings& settings)
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::SEL_CMD_DEFAULT_TASK, 0);
    mcomp.ser->object(ship);
    mcomp.ser->object(settings);
    mcomp.execute(sendQueue);
}

void ShipPanel::assignTurret(size_t module, size_t group)
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::SEL_CMD_TURRET_ASSIGN, 0);
    mcomp.ser->object(ship);
    mcomp.ser->value1b((uint8_t)module);
    mcomp.ser->value1b((uint8_t)group);
    mcomp.execute(sendQueue);
}

void ShipPanel::configureTurretGroup(size_t group,
                                     const ecs::TurretGroup& settings)
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::SEL_CMD_TURRET_GROUP, 0);
    mcomp.ser->object(ship);
    mcomp.ser->value1b((uint8_t)group);
    mcomp.ser->object(settings);
    mcomp.execute(sendQueue);
}

void ShipPanel::setCollectFilter(const ecs::CollectFilter& filter)
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::SEL_CMD_COLLECT_FILTER, 0);
    mcomp.ser->object(ship);
    mcomp.ser->object(filter);
    mcomp.execute(sendQueue);
}

void ShipPanel::setCombat(const ecs::Combat& combat)
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::SEL_CMD_COMBAT, 0);
    mcomp.ser->object(ship);
    mcomp.ser->object(combat);
    mcomp.execute(sendQueue);
}

void ShipPanel::setDroneBehaviour(def::DroneType type,
                                  def::DroneBehaviour behaviour)
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::SEL_CMD_DRONES, 0);
    mcomp.ser->object(ship);
    mcomp.ser->value1b((uint8_t)type);
    mcomp.ser->value1b((uint8_t)behaviour);
    mcomp.execute(sendQueue);
}

vector<ui::ShipDroneValues>
ShipPanel::describeDrones(mod::ModManager& modManager,
                          const ecs::Hangar& hangar)
{
    vector<ui::ShipDroneValues> result;
    auto& drones = modManager.getDroneLib();
    for (const auto& handle : drones.getHandles())
    {
        const auto* data = drones.getItem(handle);
        const int docked = (int)hangar.countDocked(handle.toGenericHandle());
        const int active = (int)hangar.countActive(handle.toGenericHandle());
        if (data && docked + active > 0)
        {
            result.push_back({.name = data->name,
                              .type = data->type,
                              .active = active,
                              .docked = docked,
                              .charging = (int)hangar.countCharging(
                                  handle.toGenericHandle()),
                              .volume = data->volume});
        }
    }
    std::ranges::sort(result,
                      {},
                      [](const ui::ShipDroneValues& entry)
                      { return std::tie(entry.type, entry.name); });
    return result;
}

vector<ui::ShipCollectItem>
ShipPanel::getCollectItems(mod::ModManager& modManager)
{
    vector<ui::ShipCollectItem> result;
    auto& items = modManager.getItemLib();
    for (const auto& handle : items.getHandles())
    {
        if (const auto* item = items.getItem(handle))
        {
            result.push_back({.item = handle.toGenericHandle(),
                              .type = (int)item->type,
                              .typeLabel = objectinfo::getTypeLabel(item->type),
                              .name = item->name,
                              .icon = icons.get(modManager, *item)});
        }
    }
    std::ranges::sort(result,
                      {},
                      [](const ui::ShipCollectItem& item)
                      { return std::tie(item.type, item.name); });
    return result;
}

std::optional<ui::DmShipTask::Values>
ShipPanel::getTaskValues(mod::ModManager& modManager)
{
    if (!details)
    {
        return std::nullopt;
    }
    ui::DmShipTask::Values values{.shipName = getEntityName(modManager, ship),
                                  .settings = details->defaultSettings};
    values.canMine =
        objectinfo::hasTurret(
            clientRegistry, modManager, ship, def::DamageType::Mining)
        || objectinfo::hasDrones(
            clientRegistry, modManager, ship, def::DroneType::Mining);
    values.canSalvage =
        objectinfo::hasTurret(
            clientRegistry, modManager, ship, def::DamageType::Salvage)
        || objectinfo::hasDrones(
            clientRegistry, modManager, ship, def::DroneType::Salvage);
    values.canResupply = objectinfo::canResupply(clientRegistry, ship);
    std::unordered_set<string> ores;  // values of the options
    auto& asteroids = modManager.getAsteroidLib();
    for (const auto& handle : asteroids.getHandles())
    {
        const auto* asteroid = asteroids.getItem(handle);
        const auto* fragment =
            asteroid
                ? std::get_if<gobj::AsteroidFragmentdata>(&asteroid->content)
                : nullptr;
        if (!fragment)
        {
            continue;
        }
        for (const auto& [item, amount] : fragment->composition)
        {
            if (amount > 0.0f)
            {
                ores.insert(ui::DmShipTask::toValue(item.toGenericHandle()));
            }
        }
    }
    values.items = getCollectItems(modManager);
    values.shipFilter = details->collectFilter;
    for (const auto& item : values.items)
    {
        if (auto value = ui::DmShipTask::toValue(item.item);
            ores.contains(value))
        {
            values.ores.push_back(
                {.value = std::move(value), .label = item.name});
        }
    }
    std::ranges::sort(values.ores, {}, &ui::widget::SelectOption::label);
    return values;
}

string ShipPanel::getEntityName(mod::ModManager& modManager,
                                const ecs::EntityId& id)
{
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(id, false);
    if (!reg.valid(entity))
    {
        return "[shipinfo.unknown]";
    }
    if (auto name = objectinfo::getShipName(reg, modManager, entity);
        !name.empty())
    {
        return name;
    }
    if (const auto* asteroid = reg.try_get<ecs::Asteroid>(entity))
    {
        const auto* data = modManager.getAsteroidLib().getItem(
            gobj::AsteroidHandle(asteroid->asteroidHandle));
        return data ? data->name : "[shipinfo.unknown]";
    }
    return "[shipinfo.unknown]";
}

ui::ShipTask ShipPanel::describeTask(mod::ModManager& modManager,
                                     const shipdetails::Task& task)
{
    ui::ShipTask result{.title = ui::DmShipTask::getTaskTitle(task.kind)};
    if (task.target != ecs::EntityId::Invalid())
    {
        result.info =
            "[shipinfo.target]: " + getEntityName(modManager, task.target);
    }
    else if (task.pos)
    {
        result.info = fmt::format("[shipinfo.sector] {} / {}: {:.0f} / {:.0f}",
                                  task.pos->pos.x,
                                  task.pos->pos.y,
                                  task.pos->sectorPos.x,
                                  task.pos->sectorPos.y);
    }
    return result;
}

ui::DmCollectFilter::Values
ShipPanel::describeFilter(mod::ModManager& modManager,
                          const GenericHandle& playerFaction)
{
    ui::DmCollectFilter::Values values{.shipId = getShipKey()};
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(ship, false);
    if (!details || !reg.valid(entity))
    {
        return values;
    }
    const auto* faction = reg.try_get<ecs::FactionId>(entity);
    values.shipName = getEntityName(modManager, ship);
    values.filter = details->collectFilter;
    values.canChange = faction && faction->faction != GenericHandle::Invalid()
                       && faction->faction == playerFaction;
    values.items = getCollectItems(modManager);
    return values;
}

uint64_t ShipPanel::getShipKey() const
{
    return (uint64_t(ship.index) << 16) | ship.generation;
}

ui::ShipInfoValues ShipPanel::describe(mod::ModManager& modManager,
                                       const GenericHandle& playerFaction)
{
    ui::ShipInfoValues values{.shipId = getShipKey()};
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(ship, false);
    const auto* hull =
        reg.valid(entity) ? reg.try_get<ecs::Hull>(entity) : nullptr;
    if (!hull)
    {
        return values;
    }
    values.name = getEntityName(modManager, ship);
    if (const auto* data =
            modManager.getHullLib().getItem(gobj::HullHandle(hull->hullHandle)))
    {
        values.shipClass = magic_enum::enum_name(data->shipClass);
    }
    const auto* faction = reg.try_get<ecs::FactionId>(entity);
    const bool isOwn = faction && faction->faction != GenericHandle::Invalid()
                       && faction->faction == playerFaction;

    if (details)
    {
        values.faction = details->faction.empty() ? "[shipinfo.nofaction]"
                                                  : details->faction;
        values.defaultTask = describeTask(modManager, details->defaultTask);
        const auto& tasks = details->tasks;
        // The default task starts as soon as there is no other one
        size_t numShown = 0;
        if (!details->autopilot)
        {
            values.currentTask.title = "[shipinfo.task.manual]";
        }
        else if (tasks.empty())
        {
            values.currentTask = values.defaultTask;
        }
        else
        {
            values.currentTask = describeTask(modManager, tasks[0]);
            numShown = 1;
        }
        for (; numShown < tasks.size(); ++numShown)
        {
            values.taskStack.push_back(
                describeTask(modManager, tasks[numShown]));
        }
        if (details->numTasks > tasks.size())
        {
            values.taskStack.push_back(
                {.title = "[shipinfo.task.more]",
                 .info = std::to_string(details->numTasks - tasks.size())});
        }
        values.canConfigure = isOwn && !reg.all_of<ecs::Superior>(entity);
    }

    if (const auto* storage = reg.try_get<ecs::Storage>(entity))
    {
        static constexpr std::
            array<const char*, (size_t)gobj::ItemStorageType::NumStorageTypes>
                labels = {"[shipinfo.cargo.containers]",
                          "[shipinfo.cargo.containerl]",
                          "[shipinfo.cargo.tank]",
                          "[shipinfo.cargo.bulk]"};
        for (size_t i = 0; i < labels.size(); ++i)
        {
            values.volumes.push_back(
                {.label = labels[i],
                 .used = fmt::format("{:.0f}", storage->cargo[i].used),
                 .capacity =
                     fmt::format("{:.0f}", storage->cargo[i].capacity)});
        }
        if (const auto* data = modManager.getHullLib().getItem(
                gobj::HullHandle(hull->hullHandle));
            data && data->internalVolume > 0.0f)
        {
            // There are no internal modules yet
            values.volumes.push_back(
                {.label = "[shipinfo.cargo.internal]",
                 .used = "0",
                 .capacity = fmt::format("{:.0f}", data->internalVolume)});
        }
        for (const auto& slot : storage->slots)
        {
            const auto* item = modManager.getItemLib().getItem(
                gobj::ItemHandle(slot.itemHandle));
            if (!item)
            {
                continue;
            }
            values.items.push_back(
                {.icon = icons.get(modManager, *item),
                 .name = item->name,
                 .quantity = std::to_string(slot.quantity),
                 .tooltip =
                     objectinfo::describeAmount(item->name, slot.quantity),
                 .eject = {.id = ui::DmShipInfo::kEjectId,
                           .args = fmt::format("{},{}",
                                               slot.itemHandle.idx,
                                               slot.itemHandle.gen),
                           .icon = "eject.png",
                           .disabled = !isOwn}});
        }
    }

    if (const auto* hangar = reg.try_get<ecs::Hangar>(entity))
    {
        values.drones = describeDrones(modManager, *hangar);
        values.droneBehaviour = hangar->behaviour;
        values.canDrone = isOwn;
        values.hangarCapacity = hangar->capacity;
    }

    if (details)
    {
        values.turretGroups = details->groups;
        values.canArm = isOwn;
        values.canFilter = isOwn;
        values.combat = details->combat;
        values.canFight = isOwn;
    }
    for (size_t i = 0; i < hull->modules.size(); ++i)
    {
        const auto& ref = hull->modules[i];
        if (ref.slotType != gobj::ModuleType::Turret)
        {
            continue;
        }
        const auto moduleEntity = clientRegistry.getEntity(ref.entityId, false);
        const auto* module = reg.valid(moduleEntity)
                                 ? reg.try_get<ecs::Module>(moduleEntity)
                                 : nullptr;
        const auto* data = module
                               ? modManager.getModuleLib().getItem(
                                     gobj::ModuleHandle(module->moduleHandle))
                               : nullptr;
        const bool hasGroup = details && i < details->turretGroups.size();
        values.turrets.push_back(
            {.name = data ? data->name : "[shipinfo.unknown]",
             .module = i,
             .group = hasGroup ? details->turretGroups[i] : size_t(0)});
    }
    return values;
}

}  // namespace sphyc
