#ifndef OBJB_SHIP_HPP
#define OBJB_SHIP_HPP

#include "comp-phy.hpp"
#include "comp-storage.hpp"
#include "entt/entity/fwd.hpp"
#include "faction.hpp"
#include "task-basic.hpp"
#include <cmath>
#include <comp-struct.hpp>
#include <hangar-tool.hpp>
#include <lib-hull.hpp>
#include <limits>
#include <mod-manager.hpp>
#include <objb-general.hpp>

namespace objb
{

struct Hull
{
    static bool build(ecs::PtrHandle* ptrHandle,
                      ecs::SpawnCallbackParams& params,
                      const gobj::HullHandle& hullHandle)
    {
        gobj::Hull* hull =
            ptrHandle->modManager->getHullLib().getItem(hullHandle);
        OBJB_GUARD(hull,
                   "Hull: Could not find hull entry for {}",
                   hullHandle.toGenericHandle())
        params.reg.emplace_or_replace<ecs::Hull>(
            params.entity,
            ecs::Hull(hull->slots.size(),
                      hull->hullpoints,
                      hull->shieldpoints,
                      hullHandle.toGenericHandle()));
        return true;
    }

    static bool build(ecs::PtrHandle* ptrHandle,
                      ecs::SpawnCallbackParams& params,
                      const gobj::HullHandle& hullHandle,
                      const gobj::Hull& hull)
    {
        params.reg.emplace_or_replace<ecs::Hull>(
            params.entity,
            ecs::Hull(hull.slots.size(),
                      hull.hullpoints,
                      hull.shieldpoints,
                      hullHandle.toGenericHandle()));
        return true;
    }
};

struct ShipHull
{
    static bool build(ecs::PtrHandle* ptrHandle,
                      ecs::SpawnCallbackParams& params,
                      const gobj::HullHandle& hullHandle)
    {
        OBJB_GUARD(Selectable::build(ptrHandle, params), "")
        gobj::Hull* hull =
            ptrHandle->modManager->getHullLib().getItem(hullHandle);
        OBJB_GUARD(hull,
                   "ShipHull: Could not find hull entry for {}",
                   hullHandle.toGenericHandle())
        OBJB_GUARD(
            Physics::build(
                ptrHandle,
                params,
                ecs::PhysicsBody{.mass = hull->mass > 0.0f ? hull->mass : 1.0f,
                                 .vel = vec2(0.0f, 0.0f),
                                 .acc = vec2(0.0f, 0.0f),
                                 .inertia = hull->inertia > 0.0f ? hull->inertia
                                                                 : 1.0f,
                                 .rotVel = 0.0f,
                                 .rotAcc = 0.0f}),
            "")
        OBJB_GUARD(Hull::build(ptrHandle, params, hullHandle, *hull),
                   "ShipHull: Failed to build ship hull")
        OBJB_GUARD(
            Collider::build(
                ptrHandle, params, hull->collider, ecs::CollisionLayer::Ship),
            "ShipHull: Failed to build collider")
        OBJB_GUARD(Textures::build(ptrHandle, params, hull->textures),
                   "ShipHull: Failed to build textures")
        OBJB_GUARD(Storage::build(ptrHandle, params, ecs::Storage{.cargo = {}}),
                   "")
        OBJB_GUARD(
            ThrusterMoveCtrl::build(
                ptrHandle,
                params,
                ecs::PhyThrust{
                    .maxTorque = 1000.0f,
                    .maxRotVel = 5.0f,
                    .thrustMainMax = 10000.0f,
                    .thrustManeuverMax = 1000.0f,
                    .maxSpd = 1000.0f},  // todo: implement max speed and max
                                         // rotVel from hull or thrusters
                ecs::MoveCtrl{.moveMode = ecs::MoveCtrl::MoveMode::None,
                              .spPos = {},
                              .allowedPosError = 100.0f,
                              .turnMode = ecs::MoveCtrl::TurnMode::None,
                              .allowedRotError = M_PIf}),
            "")
        OBJB_GUARD(CollAvoid::build(ptrHandle, params), "");
        OBJB_GUARD(MapIcon::build(ptrHandle,
                                  params,
                                  IconShipHull{.sClass = hull->shipClass}),
                   "ShipHull: Failed to build map icon")
        OBJB_GUARD(Ai::build(ptrHandle, params, ai::taskdata::UniversePatrol()),
                   "ShipHull: Failed to build Ai")
        OBJB_GUARD(
            Faction::build(ptrHandle, params, dipl::FactionHandle::Invalid()),
            "");
        return true;
    }

    static void updateStats(ecs::PtrHandle* ptrHandle,
                            entt::registry* reg,
                            entt::entity entity)
    {
        auto* phyThrust = reg->try_get<ecs::PhyThrust>(entity);
        if (phyThrust)
        {
            phyThrust->updateStatsFromEntity(entity, reg, ptrHandle);
        }
        auto* storage = reg->try_get<ecs::Storage>(entity);
        if (storage)
        {
            storage->updateStatsFromEntity(entity, reg, ptrHandle);
        }
        mod::updateHangar(
            *ptrHandle->modManager, *ptrHandle->registryMapping, *reg, entity);
    }

    /** @param part  of the tank in the hull, replaces the fuel of the ship */
    static void setFuel(ecs::PtrHandle* ptrHandle,
                        entt::registry* reg,
                        entt::entity entity,
                        float part)
    {
        auto* storage = reg->try_get<ecs::Storage>(entity);
        const auto* hull = reg->try_get<ecs::Hull>(entity);
        const auto* hullData =
            hull ? ptrHandle->modManager->getHullLib().getItem(
                       gobj::HullHandle(hull->hullHandle))
                 : nullptr;
        auto& items = ptrHandle->modManager->getItemLib();
        const auto handle = items.getHandle(ptrHandle->fuelItem);
        const auto* item = items.getItem(handle);
        if (!storage || !hullData || !item || item->volume <= 0.0f)
        {
            return;
        }
        storage->removeItem(
            handle, *item, std::numeric_limits<uint32_t>::max());
        const float tank = hullData->volume[(size_t)gobj::ItemStorageType::Tank]
                           * ptrHandle->volumeMultiplier;
        const float units = std::clamp(part, 0.0f, 1.0f) * tank / item->volume;
        storage->tryAddItem(handle, *item, (uint32_t)units);
        if (auto* phyThrust = reg->try_get<ecs::PhyThrust>(entity))
        {
            phyThrust->fuelReserve = units - std::floor(units);
        }
    }
};

}  // namespace objb

#endif
