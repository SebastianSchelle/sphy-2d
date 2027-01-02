#include "support.hpp"
#include <algorithm>
#include <cmath>
#include <comp-phy.hpp>
#include <comp-storage.hpp>
#include <comp-struct.hpp>
#include <comp-subordinate.hpp>
#include <comp-turret.hpp>
#include <limits>
#include <mod-manager.hpp>
#include <sector.hpp>
#include <target-tracker.hpp>
#include <turret-orders.hpp>

namespace ai::support
{

namespace
{

constexpr float kRepairBelow = 0.98f;  // part of the hull points
constexpr float kMargin = 15.0f;       // to the other ship [m]
// Targets can move, so do not use the whole range
constexpr float kRangePart = 0.8f;

struct Fuel
{
    GenericHandle handle = GenericHandle::Invalid();
    const gobj::Item* item = nullptr;
    const ecs::Storage* storage = nullptr;
    float units = 0.0f;
    float tank = 0.0f;  // of the hull, without modules [units]
};

const gobj::Hull* getHullData(ecs::PtrHandle* ptrHandle, const ecs::Hull& hull)
{
    return ptrHandle->modManager->getHullLib().getItem(
        gobj::HullHandle(hull.hullHandle));
}

/** Empty if the ship does not use any */
std::optional<Fuel> readFuel(TaskFunArgs* args, entt::entity ship)
{
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* hull = reg->try_get<ecs::Hull>(ship);
    const auto* data = hull ? getHullData(args->ptrHandle, *hull) : nullptr;
    auto& items = args->ptrHandle->modManager->getItemLib();
    const auto handle = items.getHandle(args->ptrHandle->fuelItem);
    Fuel fuel{.handle = handle.toGenericHandle(),
              .item = items.getItem(handle),
              .storage = reg->try_get<ecs::Storage>(ship)};
    if (!data || !fuel.item || !fuel.storage || fuel.item->volume <= 0.0f)
    {
        return std::nullopt;
    }
    fuel.tank = data->volume[(size_t)gobj::ItemStorageType::Tank]
                * args->ptrHandle->volumeMultiplier / fuel.item->volume;
    for (const auto& slot : fuel.storage->slots)
    {
        if (slot.itemHandle == fuel.handle)
        {
            fuel.units += float(slot.quantity);
        }
    }
    return fuel.tank > 0.0f ? std::optional(fuel) : std::nullopt;
}

/** Fuel which can be given to others [units] */
float calcSurplus(TaskFunArgs* args)
{
    const auto fuel = readFuel(args, args->entity);
    return fuel ? fuel->units - args->ptrHandle->supplyReserve * fuel->tank
                : 0.0f;
}

/** Already on the way to the ship, by all beams [units] */
uint32_t countIncoming(const entt::registry& reg,
                       const ecs::EntityId& ship,
                       const GenericHandle& item)
{
    uint32_t sum = 0;
    for (const auto [entity, collector] : reg.view<ecs::Collector>().each())
    {
        if (collector.push.target == ship && collector.push.item == item)
        {
            sum += collector.push.quantity;
        }
    }
    return sum;
}

/** clb(ecs::Collector&, float range) */
template <typename F>
void forCollectors(TaskFunArgs* args, const ecs::Hull& hull, F&& clb)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto& mods = *args->ptrHandle->modManager;
    for (const auto& ref : hull.modules)
    {
        const auto* slot =
            ref.slotType == gobj::ModuleType::Collector
                ? args->ptrHandle->registryMapping->getEntity(ref.entityId)
                : nullptr;
        if (!slot || slot->sectorId != args->sector->getId())
        {
            continue;
        }
        auto* collector = reg->try_get<ecs::Collector>(slot->entity);
        const auto* module = reg->try_get<ecs::Module>(slot->entity);
        const auto* item = module
                               ? mods.getModuleLib().getItem(
                                     gobj::ModuleHandle(module->moduleHandle))
                               : nullptr;
        const auto* data =
            item ? std::get_if<gobj::mdata::Collector>(&item->data) : nullptr;
        const auto* beam =
            data ? mods.getBeamLib().getItem(data->beam) : nullptr;
        if (collector && beam)
        {
            clb(*collector, beam->range);
        }
    }
}

/** Missing part, 0: nothing */
float calcNeed(TaskFunArgs* args,
               const Job& job,
               entt::entity other,
               bool started)
{
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* hull = reg->try_get<ecs::Hull>(other);
    const auto* data = hull ? getHullData(args->ptrHandle, *hull) : nullptr;
    if (!data || hull->hp <= 0.0f || other == args->entity
        || !ecs::isFriendly(ecs::getFaction(*reg, args->entity),
                            ecs::getFaction(*reg, other)))
    {
        return 0.0f;
    }
    if (job.kind == Kind::Repair)
    {
        const float part = hull->hp / std::max(data->hullpoints, 1e-3f);
        return part < (started ? 1.0f : kRepairBelow) ? 1.0f - part : 0.0f;
    }
    const auto fuel = job.supplies.fuel ? readFuel(args, other) : std::nullopt;
    if (!fuel || fuel->storage->calcFittingQuantity(*fuel->item) == 0)
    {
        return 0.0f;
    }
    const float part = fuel->units / fuel->tank;
    const auto* ptrHandle = args->ptrHandle;
    // Only whole units can be delivered
    const bool isFull =
        std::floor(ptrHandle->refuelTo * fuel->tank) <= fuel->units;
    return !isFull && (started || part < ptrHandle->refuelBelow)
               ? std::max(1.0f - part, 0.01f)
               : 0.0f;
}

}  // namespace

std::optional<float>
getRange(TaskFunArgs* args, const ecs::Hull& hull, const Job& job)
{
    if (job.kind == Kind::Repair)
    {
        // Depends on the turret groups
        const auto range = getTurretRange(args, hull, TurretUse::Repair);
        return range && range->min > 0.0f ? std::optional(range->min)
                                          : std::nullopt;
    }
    if (!job.supplies.fuel || calcSurplus(args) < 1.0f)
    {
        return std::nullopt;
    }
    std::optional<float> range;
    forCollectors(args,
                  hull,
                  [&range](const ecs::Collector&, float beamRange)
                  { range = std::min(range.value_or(beamRange), beamRange); });
    return range;
}

bool isSupplyShip(TaskFunArgs* args, const ecs::Hull& hull)
{
    const auto* storage =
        args->sector->getRegistry()->getRegistry()->try_get<ecs::Storage>(
            args->entity);
    const auto* data = getHullData(args->ptrHandle, hull);
    constexpr auto kTank = (size_t)gobj::ItemStorageType::Tank;
    return storage && data
           && storage->cargo[kTank].capacity
                  > 1.01f * data->volume[kTank]
                        * args->ptrHandle->volumeMultiplier;
}

bool needsHelp(TaskFunArgs* args,
               const Job& job,
               entt::entity other,
               bool started)
{
    return calcNeed(args, job, other, started) > 0.0f;
}

bool isComrade(const entt::registry& reg, entt::entity self, entt::entity other)
{
    const auto* own = reg.try_get<ecs::Superior>(self);
    const auto* others = reg.try_get<ecs::Superior>(other);
    return (own && others && own->id == others->id)
           || (own && own->id == reg.get<ecs::EntityId>(other))
           || (others && others->id == reg.get<ecs::EntityId>(self));
}

ecs::EntityId find(TaskFunArgs* args, const Job& job, const Filter& filter)
{
    const auto& reg = *args->sector->getRegistry()->getRegistry();
    const vec2 pos = reg.get<ecs::Transform>(args->entity).pos;
    auto best = ecs::EntityId::Invalid();
    float bestScore = std::numeric_limits<float>::max();
    for (const auto [entity, id, hull, tr] :
         reg.view<ecs::EntityId, ecs::Hull, ecs::Transform>().each())
    {
        const float need = calcNeed(args, job, entity, false);
        if (need <= 0.0f)
        {
            continue;
        }
        const bool comrade = isComrade(reg, args->entity, entity);
        if (!filter(id, tr.pos, comrade))
        {
            continue;
        }
        // Several ships should not all help the same one
        const float score = (comrade ? 1.0f : 1e6f)
                            * calcSpreadFactor(args->entityId, id.index)
                            * (1.1f - std::min(need, 1.0f))
                            * (200.0f + glm::distance(tr.pos, pos));
        if (score < bestScore)
        {
            bestScore = score;
            best = id;
        }
    }
    return best;
}

float calcDist(TaskFunArgs* args, entt::entity other, float range)
{
    const float sizes =
        TargetTracker::readSize(args->sector, args->entity, args->ptrHandle)
        + TargetTracker::readSize(args->sector, other, args->ptrHandle);
    return sizes + std::min(kMargin, kRangePart * range);
}

float calcGap(TaskFunArgs* args, entt::entity other)
{
    const auto& reg = *args->sector->getRegistry()->getRegistry();
    return std::max(
        0.0f,
        glm::distance(reg.get<ecs::Transform>(args->entity).pos,
                      reg.get<ecs::Transform>(other).pos)
            - TargetTracker::readSize(args->sector, other, args->ptrHandle));
}

void help(TaskFunArgs* args,
          const ecs::Hull& hull,
          const Job& job,
          const ecs::EntityId& other,
          uint32_t frames)
{
    if (job.kind == Kind::Repair)
    {
        orderTurretsRepair(args, hull, other, frames);
        return;
    }
    const auto& reg = *args->sector->getRegistry()->getRegistry();
    const auto* slot = args->ptrHandle->registryMapping->getEntity(other);
    const auto fuel = slot ? readFuel(args, slot->entity) : std::nullopt;
    if (!fuel)
    {
        return;
    }
    // What is on the way is already taken from the own storage
    float surplus = calcSurplus(args);
    float missing =
        std::min(std::floor(args->ptrHandle->refuelTo * fuel->tank)
                     - fuel->units,
                 float(fuel->storage->calcFittingQuantity(*fuel->item)))
        - float(countIncoming(reg, other, fuel->handle));
    forCollectors(
        args,
        hull,
        [&](ecs::Collector& collector, float)
        {
            const auto quantity = (uint32_t)std::max(
                0.0f,
                std::min(
                    {surplus, missing, float(args->ptrHandle->supplyStack)}));
            if (!collector.en || collector.push.quantity > 0 || quantity == 0)
            {
                return;
            }
            collector.push = {
                .target = other, .item = fuel->handle, .quantity = quantity};
            surplus -= float(quantity);
            missing -= float(quantity);
        });
}

float readLevel(TaskFunArgs* args, const Job& job, entt::entity other)
{
    const auto* hull =
        args->sector->getRegistry()->getRegistry()->try_get<ecs::Hull>(other);
    if (job.kind == Kind::Repair)
    {
        return hull ? hull->hp : 0.0f;
    }
    const auto fuel = readFuel(args, other);
    return fuel ? fuel->units : 0.0f;
}

}  // namespace ai::support
