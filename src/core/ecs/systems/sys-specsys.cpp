#include "aabb-tree.hpp"
#include "comp-collect-filter.hpp"
#include "comp-phy.hpp"
#include "comp-storage.hpp"
#include "entt/entity/fwd.hpp"
#include "free-vector.hpp"
#include "lib-projectile.hpp"
#include "pool-objects.hpp"
#include "sector.hpp"
#include "std-inc.hpp"
#include "sys-phy.hpp"
#include "turret-def.hpp"
#include <cmath>
#include <comp-struct.hpp>
#include <event-dispatcher.hpp>
#include <hull-state.hpp>
#include <item-burst.hpp>
#include <lib-asteroid.hpp>
#include <lib-collider.hpp>
#include <mod-manager.hpp>
#include <subordinates.hpp>
#include <sys-drone.hpp>
#include <sys-specsys.hpp>
#include <target-tracker.hpp>
#include <world.hpp>
#include <wreck-cargo.hpp>
#include <wreck.hpp>

namespace ecs
{

/** Removes the components of one entity, which can be in any sector */
template <typename F>
static inline void
stripEntity(PtrHandle* ptrHandle, const EntityId& entityId, F&& strip)
{
    const auto* slot = ptrHandle->registryMapping->getEntity(entityId);
    auto* sector = slot ? ptrHandle->world->getSector(slot->sectorId) : nullptr;
    if (!sector)
    {
        return;
    }
    auto* reg = sector->getRegistry()->getRegistry();
    const auto entity = slot->entity;
    if (const auto* ai = reg->try_get<Ai>(entity))
    {
        const ai::TaskStackHandle stack(ai->stackHandle);
        if (stack.isValid())
        {
            sector->getTaskSystem().destroyTaskStack(stack);
        }
    }
    // Other beams are switched off by sysBeamPhysics
    if (const auto* collector = reg->try_get<Collector>(entity))
    {
        sector->beamPool.destroyObject(collector->beamHandle);
    }
    strip(sector, *reg, entity);
}

/** A stack flies away from a random position in a destroyed ship */
static inline void spill(PtrHandle* ptrHandle,
                         world::Sector* sector,
                         const entt::registry& reg,
                         entt::entity ship,
                         const gobj::Hull& hullData,
                         const gobj::ItemHandle& item,
                         uint32_t quantity)
{
    constexpr float kMaxShipSpeed = 20.0f;  // else it flies too far [m/s]
    constexpr float kHullPart = 0.4f;       // not directly at the edge
    const auto* transform = reg.try_get<Transform>(ship);
    const auto* entityId = reg.try_get<EntityId>(ship);
    if (!transform || !entityId || !item.isValid() || quantity == 0)
    {
        return;
    }
    const auto* body = reg.try_get<PhysicsBody>(ship);
    vec2 vel = body ? body->vel : vec2(0.0f);
    if (const float speed = glm::length(vel); speed > kMaxShipSpeed)
    {
        vel *= kMaxShipSpeed / speed;
    }
    const vec2 offset = hullData.size
                        * vec2(itemburst::randomFloat(-kHullPart, kHullPart),
                               itemburst::randomFloat(-kHullPart, kHullPart));
    const vec2 pos = transform->pos + smath::rotateVec2(offset, transform->rot);
    itemburst::spawn(ptrHandle,
                     sector,
                     itemburst::calcEscape(transform->pos, pos, vel),
                     item,
                     quantity,
                     *entityId);
}

/** Several small stacks which fly away from a destroyed ship */
static inline void spawnScrap(PtrHandle* ptrHandle,
                              world::Sector* sector,
                              const entt::registry& reg,
                              entt::entity ship,
                              const gobj::Hull& hullData)
{
    constexpr float kMinQuantity = 5.0f;  // of a stack
    constexpr float kMaxQuantity = 15.0f;
    if (ptrHandle->wreckScrap <= 0.0f)
    {
        return;
    }
    const auto scrap = ptrHandle->modManager->getItemLib().getHandle(
        ptrHandle->wreckScrapItem);
    const uint32_t num = wreck::calcScrapStacks(hullData.size);
    for (uint32_t i = 0; i < num; ++i)
    {
        const float quantity =
            ptrHandle->wreckScrap
            * itemburst::randomFloat(kMinQuantity, kMaxQuantity);
        spill(ptrHandle,
              sector,
              reg,
              ship,
              hullData,
              scrap,
              std::max(1u, (uint32_t)std::lround(quantity)));
    }
}

/**
 * A part of the cargo is lost and leaves scrap, a part flies away.
 * @param isNew  false: nothing of it happens, all of it stays in the wreck
 * @return the cargo which stays in the wreck, in random order
 */
static inline vector<StorageSlot> breakCargo(PtrHandle* ptrHandle,
                                             world::Sector* sector,
                                             const entt::registry& reg,
                                             entt::entity ship,
                                             const gobj::Hull& hullData,
                                             bool isNew)
{
    // Of the whole ship, large amounts have larger stacks
    constexpr uint32_t kMaxSpilled = 12;
    constexpr uint32_t kMaxKept = 40;
    constexpr uint32_t kMaxScrap = 6;  // of each material
    const auto random = []() { return itemburst::randomFloat(0.0f, 0.9999f); };
    vector<StorageSlot> kept;
    const auto* storage = reg.try_get<Storage>(ship);
    if (!storage || storage->slots.empty())
    {
        return kept;
    }
    auto& items = ptrHandle->modManager->getItemLib();
    const uint32_t numSlots = (uint32_t)storage->slots.size();
    vector<StorageSlot> spilled;
    float lostVolume = 0.0f;
    for (const auto& slot : storage->slots)
    {
        const auto split = isNew ? wreckcargo::split(slot.quantity,
                                                     ptrHandle->cargoLost,
                                                     ptrHandle->cargoSpilled,
                                                     random)
                                 : wreckcargo::Split{.kept = slot.quantity};
        const auto* item = items.getItem(gobj::ItemHandle(slot.itemHandle));
        // Fuel burns and leaves no scrap
        if (item && item->name != ptrHandle->fuelItem)
        {
            lostVolume += float(split.lost) * item->volume;
        }
        wreckcargo::addStacks(
            spilled, slot.itemHandle, split.spilled, kMaxSpilled / numSlots);
        wreckcargo::addStacks(
            kept, slot.itemHandle, split.kept, kMaxKept / numSlots);
    }

    float totalWeight = 0.0f;
    for (const auto& [name, weight] : ptrHandle->cargoScrapItems)
    {
        totalWeight += std::max(0.0f, weight);
    }
    for (const auto& [name, weight] : ptrHandle->cargoScrapItems)
    {
        const auto handle = items.getHandle(name);
        const auto* item = items.getItem(handle);
        if (!item || item->volume <= 0.0f || weight <= 0.0f)
        {
            continue;
        }
        wreckcargo::addStacks(
            spilled,
            handle.toGenericHandle(),
            wreckcargo::roundRandom(lostVolume * ptrHandle->cargoScrap * weight
                                        / (totalWeight * item->volume),
                                    random()),
            kMaxScrap);
    }
    for (const auto& stack : spilled)
    {
        spill(ptrHandle,
              sector,
              reg,
              ship,
              hullData,
              gobj::ItemHandle(stack.itemHandle),
              stack.quantity);
    }
    for (size_t i = kept.size(); i > 1; --i)
    {
        std::swap(kept[i - 1], kept[size_t(random() * float(i))]);
    }
    return kept;
}

/** @param isNew  false: it lies there for a long time already */
static inline void
makeWreck(PtrHandle* ptrHandle, const EntityId& entityId, bool isNew = true)
{
    ai::subordinates::onDestroyed(ptrHandle, entityId);
    std::vector<ModuleRef> modules;
    stripEntity(
        ptrHandle,
        entityId,
        [&](world::Sector* sector, auto& reg, entt::entity entity)
        {
            float health = 0.0f;
            float stacks = 0.0f;
            vector<StorageSlot> cargo;
            if (const auto* hull = reg.template try_get<Hull>(entity))
            {
                modules = hull->modules;
                const auto* hullData =
                    ptrHandle->modManager->getHullLib().getItem(
                        gobj::HullHandle(hull->hullHandle));
                health = hullData
                             ? hullData->hullpoints * ptrHandle->wreckHealth
                             : 0.0f;
                if (hullData)
                {
                    stacks = float(wreck::calcScrapStacks(hullData->size))
                             * ptrHandle->salvageScrap;
                    cargo = breakCargo(
                        ptrHandle, sector, reg, entity, *hullData, isNew);
                }
                if (hullData && isNew)
                {
                    spawnScrap(ptrHandle, sector, reg, entity, *hullData);
                }
            }
            // At least one hit, else it could not be destroyed
            health = std::max(health, 1.0f);
            reg.template emplace_or_replace<Wreck>(
                entity,
                Wreck{.hp = health,
                      .maxHp = health,
                      .stacks = stacks,
                      .cargo = std::move(cargo)});
            if (auto* hangar = reg.template try_get<Hangar>(entity))
            {
                destroyDrones(ptrHandle, *hangar);
            }
            wreck::stripShip(reg, entity);
            if (!isNew)
            {
                return;
            }
            LG_D("Ship {} destroyed", entityId);
            const float duration = ptrHandle->wreckLifetime;
            reg.template emplace_or_replace<Lifetime>(
                entity, Lifetime{.lifetime = duration, .duration = duration});
            ptrHandle->events->push(
                {.event = {.time = ptrHandle->simTime,
                           .sectorId = sector->getId(),
                           .data = event::ShipWrecked{.entity = entityId,
                                                      .duration = duration}}});
        });
    for (const auto& module : modules)
    {
        stripEntity(ptrHandle,
                    module.entityId,
                    [](world::Sector*, auto& reg, entt::entity entity)
                    { wreck::stripModule(reg, entity); });
    }
}

void makeOldWreck(PtrHandle* ptrHandle, const EntityId& entityId)
{
    makeWreck(ptrHandle, entityId, false);
}

/** What hits a ship or wreck */
struct ShipHit
{
    float damage;
    def::DamageType type;
    vec2 pos;
    GenericHandle faction;  // of the attacker
};

/** Nothing remains of a destroyed wreck, it falls apart and is removed */
static inline void damageWreck(PtrHandle* ptrHandle,
                               world::Sector* sector,
                               entt::entity entity,
                               const EntityId& entityId,
                               const ShipHit& hit)
{
    auto* reg = sector->getRegistry()->getRegistry();
    auto* wreck = reg->try_get<Wreck>(entity);
    if (!wreck || wreck->hp <= 0.0f)
    {
        return;
    }
    if (hit.type == def::DamageType::Salvage)
    {
        constexpr float kMinLifetime = 20.0f;  // does not disappear now [s]
        const uint32_t stacks =
            salvage(*wreck, hit.damage * ptrHandle->salvageRate);
        auto& items = ptrHandle->modManager->getItemLib();
        gobj::AsteroidComposition composition;
        for (const auto& [name, weight] : ptrHandle->salvageItems)
        {
            composition.emplace_back(items.getHandle(name), weight);
        }
        const auto* transform = reg->try_get<Transform>(entity);
        opool::ItemClaim claim;
        claim.reserve(
            hit.faction, ptrHandle->simTime, ptrHandle->itemReservation);
        const auto setFree =
            [&](const gobj::ItemHandle& item, uint32_t quantity)
        {
            if (transform && item.isValid())
            {
                itemburst::spawn(ptrHandle,
                                 sector,
                                 itemburst::calcEscape(transform->pos, hit.pos),
                                 item,
                                 quantity,
                                 entityId,
                                 claim);
            }
        };
        for (uint32_t i = 0; i < stacks; ++i)
        {
            setFree(pickCompositionItem(composition), wreck::kScrapStackSize);
        }
        for (const auto& stack : takeCargo(*wreck))
        {
            setFree(gobj::ItemHandle(stack.itemHandle), stack.quantity);
        }
        if (auto* lifetime = reg->try_get<Lifetime>(entity))
        {
            lifetime->lifetime = std::max(lifetime->lifetime, kMinLifetime);
        }
    }
    else
    {
        applyDamage(*wreck,
                    hit.damage * ptrHandle->damageFactors.at(hit.type).hull);
        takeCargo(*wreck);  // destroyed
    }

    constexpr float kMinStep = 0.01f;  // which is sent to the clients
    const float health = wreck->getHealth();
    if (health > 0.0f && wreck->sentHealth - health < kMinStep)
    {
        return;
    }
    wreck->sentHealth = health;
    ptrHandle->events->push(
        {.event = {
             .time = ptrHandle->simTime,
             .sectorId = sector->getId(),
             .data = event::WreckState{.entity = entityId, .health = health}}});
    if (health <= 0.0f)
    {
        LG_D("Wreck {} destroyed", entityId);
        // The clients are a bit behind, they still need its position
        constexpr float kClientDelay = 0.25f;  // [s]
        reg->emplace_or_replace<Lifetime>(
            entity,
            Lifetime{.lifetime = kClientDelay, .duration = kClientDelay});
    }
}

static inline void damageShip(PtrHandle* ptrHandle,
                              world::Sector* sector,
                              const entt::entity ship,
                              const ShipHit& hit)
{
    auto reg = sector->getRegistry()->getRegistry();
    auto* hull = reg->try_get<Hull>(ship);
    const auto* entityId = reg->try_get<EntityId>(ship);
    // Several projectiles can hit in the same tick
    if (!hull || !entityId || hit.damage <= 0.0f)
    {
        return;
    }
    if (hull->hp <= 0.0f)
    {
        damageWreck(ptrHandle, sector, ship, *entityId, hit);
        return;
    }
    const auto& factor = ptrHandle->damageFactors.at(hit.type);
    if (factor.shield <= 0.0f && factor.hull <= 0.0f)
    {
        return;
    }
    hull->lastHit = ptrHandle->simTime;
    if (!applyDamage(*hull, hit.damage, factor))
    {
        // Later, modules can still be in another sector
        sector->addSingleThreadedTask([id = *entityId](PtrHandle* ptrHandle)
                                      { makeWreck(ptrHandle, id); });
    }
    pushHullState(ptrHandle, sector, *entityId, *hull);
}

static inline void projColliderAction(PtrHandle* ptrHandle,
                                      world::Sector* sector,
                                      CollisionLayer collLayer,
                                      const entt::entity other,
                                      const gobj::Projectile& projData,
                                      const vec2& collPos,
                                      const GenericHandle& faction)
{
    auto reg = sector->getRegistry()->getRegistry();
    switch (collLayer)
    {
        case CollisionLayer::Asteroid:
        {
            auto* asteroid = reg->try_get<Asteroid>(other);
            if (!asteroid)
            {
                return;
            }
            float dmg = (projData.damageType == def::DamageType::Mining
                             ? projData.dmg
                             : projData.dmg * 0.001f)
                        * ptrHandle->miningRate;
            damageAndMine(
                *asteroid, ptrHandle, sector, dmg, other, collPos, faction);
        }
        break;
        case CollisionLayer::Ship:
            damageShip(ptrHandle,
                       sector,
                       other,
                       {.damage = projData.dmg,
                        .type = projData.damageType,
                        .pos = collPos,
                        .faction = faction});
            break;
        default:
            break;
    }
}

static inline void beamColliderAction(PtrHandle* ptrHandle,
                                      world::Sector* sector,
                                      CollisionLayer collLayer,
                                      const entt::entity other,
                                      const gobj::Beam& beamData,
                                      const vec2& collPos,
                                      uint32_t beamIdx,
                                      float dt,
                                      const GenericHandle& faction)
{
    // Ships are damaged in steps, each one is sent to the clients
    constexpr uint32_t kShipDamageFrames = 6;
    auto reg = sector->getRegistry()->getRegistry();
    switch (collLayer)
    {
        case CollisionLayer::Asteroid:
        {
            auto* asteroid = reg->try_get<Asteroid>(other);
            if (!asteroid)
            {
                return;
            }
            float dps = (beamData.damageType == def::DamageType::Mining
                             ? beamData.dps
                             : beamData.dps * 0.001f)
                        * ptrHandle->miningRate;
            damageAndMine(*asteroid,
                          ptrHandle,
                          sector,
                          dps * dt,
                          other,
                          collPos,
                          faction);
        }
        break;
        case CollisionLayer::Ship:
            if ((ptrHandle->frameCnt + beamIdx) % kShipDamageFrames == 0)
            {
                damageShip(
                    ptrHandle,
                    sector,
                    other,
                    {.damage = beamData.dps * dt * float(kShipDamageFrames),
                     .type = beamData.damageType,
                     .pos = collPos,
                     .faction = faction});
            }
            break;
        default:
            break;
    }
}

static inline EntityId getEntityId(world::Sector* sector, entt::entity entity)
{
    const auto* id =
        sector->getRegistry()->getRegistry()->try_get<EntityId>(entity);
    return id ? *id : EntityId::Invalid();
}

static inline void pushLocalEvent(PtrHandle* ptrHandle,
                                  world::Sector* sector,
                                  const vec2& pos,
                                  float radius,
                                  const event::Data& data)
{
    ptrHandle->events->pushLocal(ptrHandle, sector->getId(), pos, radius, data);
}

static inline void pushBeamStop(PtrHandle* ptrHandle,
                                world::Sector* sector,
                                const opool::Beam& beam,
                                opool::BeamHandle handle)
{
    if (!gobj::ModuleHandle(beam.turret).isValid())
    {
        return;
    }
    const float rot = beam.origin.rot;
    pushLocalEvent(
        ptrHandle,
        sector,
        beam.origin.pos,
        ptrHandle->events->config.turretFireRadius,
        event::BeamStop{
            .handle = handle.toGenericHandle(),
            .turret = beam.turret,
            .pos = beam.origin.pos,
            .dir = smath::rotateVec2(vec2(0.0f, 1.0f), sinf(rot), cosf(rot)),
            .startTime = beam.startTime});
}

/** Creates events if the hit entity changes. Invalid: nothing is hit */
static inline void setBeamHit(PtrHandle* ptrHandle,
                              world::Sector* sector,
                              opool::Beam& beam,
                              opool::BeamHandle handle,
                              const vec2& lastHitPos,
                              EntityId hitEntity,
                              const vec2& hitPos)
{
    if (beam.hitEntity == hitEntity)
    {
        return;
    }
    const float radius = ptrHandle->events->config.beamHitRadius;
    if (beam.hitEntity != EntityId::Invalid())
    {
        pushLocalEvent(
            ptrHandle,
            sector,
            lastHitPos,
            radius,
            event::BeamHitStop{.handle = handle.toGenericHandle(),
                               .beam = beam.beam.toGenericHandle(),
                               .pos = lastHitPos,
                               .hitEntity = beam.hitEntity});
    }
    beam.hitEntity = hitEntity;
    if (hitEntity != EntityId::Invalid())
    {
        pushLocalEvent(
            ptrHandle,
            sector,
            hitPos,
            radius,
            event::BeamHitStart{.handle = handle.toGenericHandle(),
                                .beam = beam.beam.toGenericHandle(),
                                .pos = hitPos,
                                .hitEntity = hitEntity});
    }
}

/** Destroyed drones are removed by sysDrone */
static inline void damageDrone(PtrHandle* ptrHandle,
                               opool::Drone& drone,
                               float damage,
                               def::DamageType type)
{
    drone.health -= damage * ptrHandle->damageFactors.at(type).hull;
}

/** Nearest drone in the line of a shot, nullptr if there is none */
static inline opool::Drone* findHitDrone(PtrHandle* ptrHandle,
                                         world::Sector* sector,
                                         const vec2& start,
                                         const vec2& way,
                                         const GenericHandle& faction,
                                         float& time)
{
    opool::Drone* result = nullptr;
    const vec2 end = start + way;
    sector->queryBroadphase(
        con::AABB{.lower = glm::min(start, end), .upper = glm::max(start, end)},
        [&](const world::BpUserData& data)
        {
            auto* drone =
                data.type == world::BpUserType::Drone
                    ? sector->dronePool.getObject(data.data.droneHandle)
                    : nullptr;
            const auto* lib =
                drone
                    ? ptrHandle->modManager->getDroneLib().getItem(drone->type)
                    : nullptr;
            float hitTime;
            if (lib && drone->isHit(start, way, lib->radius, faction, hitTime)
                && (!result || hitTime < time))
            {
                result = drone;
                time = hitTime;
            }
        });
    return result;
}

static inline bool hasDroneColliders(world::Sector* sector)
{
    bool result = false;
    sector->dronePool.foreach (
        [&result](opool::Drone& drone, opool::DroneHandle)
        {
            result |= drone.hasCollider();
            return con::FreeVecForeachRet::OK;
        });
    return result;
}

void sysProjPhysicsImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    const bool hasDrones = hasDroneColliders(sector);
    sector->projectilePool.foreach (
        [ptrHandle, dt, sector, hasDrones](opool::Projectile& projectile,
                                           opool::ProjectileHandle handle)
        {
            // MOVEMENT
            // Also in the last tick, as the final position is sent to clients
            auto& ws = ptrHandle->world->getWorldShape();
            auto& trans = projectile.transform;
            trans.pos += projectile.vel * dt;

            const float ws2 = ws.sectorSize / 2.0f;
            if (trans.pos.x < -ws2 || trans.pos.x > ws2 || trans.pos.y < -ws2
                || trans.pos.y > ws2)
            {
                return con::FreeVecForeachRet::DESTROY;
            }

            // LIFETIME
            projectile.lifetime += dt;
            if (projectile.lifetime > projectile.lifetimeMax)
            {
                return con::FreeVecForeachRet::DESTROY;
            }

            // COLLISION
            // Drones are small, fast shots would fly through them
            float hitTime;
            const vec2 way = projectile.vel * dt;
            if (auto* drone = hasDrones ? findHitDrone(ptrHandle,
                                                       sector,
                                                       trans.pos - way,
                                                       way,
                                                       projectile.faction,
                                                       hitTime)
                                        : nullptr)
            {
                trans.pos -= way * (1.0f - hitTime);
                pushLocalEvent(ptrHandle,
                               sector,
                               trans.pos,
                               ptrHandle->events->config.projectileHitRadius,
                               event::ProjectileHit{
                                   .handle = handle.toGenericHandle(),
                                   .proj = projectile.proj.toGenericHandle(),
                                   .pos = trans.pos,
                                   .vel = projectile.vel,
                                   .hitEntity = EntityId::Invalid()});
                if (const auto* projData =
                        ptrHandle->modManager->getProjectileLib().getItem(
                            projectile.proj))
                {
                    damageDrone(
                        ptrHandle, *drone, projData->dmg, projData->damageType);
                }
                return con::FreeVecForeachRet::DESTROY;
            }

            auto slot =
                ptrHandle->registryMapping->getEntity(projectile.collExcept);
            auto ret = con::FreeVecForeachRet::OK;
            sector->queryBroadphasePoint(
                trans.pos,
                [slot, sector, &ret, ptrHandle, &trans, &projectile, handle](
                    const world::BpUserData& data)
                {
                    if (ret == con::FreeVecForeachRet::DESTROY)
                    {
                        return;  // hits only one object
                    }
                    if (data.type == world::BpUserType::Ecs)
                    {
                        auto other = data.data.ent;
                        if (slot && other == slot->entity
                            && slot->sectorId == sector->getId())
                        {
                            return;
                        }
                        auto reg = sector->getRegistry()->getRegistry();
                        auto coll = reg->get<ecs::Collider>(other);
                        auto tr = reg->get<ecs::Transform>(other);
                        auto trc = reg->get<ecs::TransformCache>(other);
                        if (coll.isPointInsideWorld(
                                trans.pos,
                                tr,
                                trc,
                                &ptrHandle->modManager->getColliderLib()))
                        {
                            auto projData =
                                ptrHandle->modManager->getProjectileLib()
                                    .getItem(projectile.proj);
                            const float radius =
                                ptrHandle->events->config.projectileHitRadius;
                            pushLocalEvent(
                                ptrHandle,
                                sector,
                                trans.pos,
                                radius,
                                event::ProjectileHit{
                                    .handle = handle.toGenericHandle(),
                                    .proj = projectile.proj.toGenericHandle(),
                                    .pos = trans.pos,
                                    .vel = projectile.vel,
                                    .hitEntity = getEntityId(sector, other)});
                            if (projData)
                            {
                                projColliderAction(ptrHandle,
                                                   sector,
                                                   coll.colliderType,
                                                   other,
                                                   *projData,
                                                   projectile.transform.pos,
                                                   projectile.faction);
                            }
                            ret = con::FreeVecForeachRet::DESTROY;
                        }
                    }
                });

            return ret;
        });
}


struct BeamHit
{
    float hitT = INFINITY;
    vec2 hitPoint;
    world::BpUserData data;
    ecs::CollisionLayer collLayer;
};

void sysBeamPhysicsImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    // Beams which were switched off in this tick
    sector->beamPool.foreachDestroyed(
        [ptrHandle, sector](opool::Beam& beam, opool::BeamHandle handle)
        {
            setBeamHit(ptrHandle,
                       sector,
                       beam,
                       handle,
                       beam.point2,
                       EntityId::Invalid(),
                       {});
            pushBeamStop(ptrHandle, sector, beam, handle);
        });

    const bool hasDrones = hasDroneColliders(sector);
    sector->beamPool.foreach (
        [ptrHandle, dt, sector, hasDrones](opool::Beam& beam,
                                           opool::BeamHandle handle)
        {
            auto reg = sector->getRegistry()->getRegistry();
            auto beamData =
                ptrHandle->modManager->getBeamLib().getItem(beam.beam);
            if (!beamData)
            {
                return con::FreeVecForeachRet::DESTROY;
            }
            if (beamData->damageType == def::DamageType::Collector)
            {
                return con::FreeVecForeachRet::OK;
            }
            const vec2 pos = beam.origin.pos;
            const float rot = beam.origin.rot;
            const float s = sinf(rot);
            const float c = cosf(rot);
            const vec2 pos2 =
                pos
                + smath::rotateVec2(beamData->range * vec2(0.0f, 1.0f), s, c);
            const vec2 aa =
                vec2(std::min(pos.x, pos2.x), std::min(pos.y, pos2.y));
            const vec2 bb =
                vec2(std::max(pos.x, pos2.x), std::max(pos.y, pos2.y));
            const con::AABB aabb = {.lower = aa, .upper = bb};
            const auto slot =
                ptrHandle->registryMapping->getEntity(beam.collExcept);
            const vec2 lastHitPos = beam.point2;
            if (!slot || slot->sectorId != sector->getId()
                || wreck::isWreck(*reg, slot->entity))
            {
                // The ship was destroyed or left the sector, so the turret can
                // not switch off this beam anymore
                setBeamHit(ptrHandle,
                           sector,
                           beam,
                           handle,
                           lastHitPos,
                           EntityId::Invalid(),
                           {});
                pushBeamStop(ptrHandle, sector, beam, handle);
                return con::FreeVecForeachRet::DESTROY;
            }

            BeamHit hit;
            sector->queryBroadphase(
                aabb,
                [&beam, &beamData, slot, reg, ptrHandle, s, c, &hit](
                    const world::BpUserData& data)
                {
                    if (data.type == world::BpUserType::Ecs)
                    {
                        auto other = data.data.ent;
                        if (slot && other == slot->entity)
                        {
                            return;
                        }
                        auto coll = reg->get<ecs::Collider>(other);
                        auto collItem =
                            ptrHandle->modManager->getColliderLib().getItem(
                                coll.colliderHandle);
                        if (!collItem)
                        {
                            return;
                        }
                        auto tr = reg->get<ecs::Transform>(other);
                        auto trc = reg->get<ecs::TransformCache>(other);
                        // In the space of the collider
                        const vec2 origin = smath::rotateVec2(
                            beam.origin.pos - tr.pos, -trc.s, trc.c);
                        const vec2 dir =
                            smath::rotateVec2(vec2(0.0f, 1.0f), s, c);
                        vec2 hitPoint;
                        float hitT;
                        if (sat2d::rayVsParts(
                                origin,
                                smath::rotateVec2(dir, -trc.s, trc.c),
                                beamData->range,
                                collItem->vertices,
                                collItem->parts,
                                hitT,
                                hitPoint))
                        {
                            if (hitT < hit.hitT)
                            {
                                hit.hitT = hitT;
                                hit.hitPoint = beam.origin.pos + dir * hitT;
                                hit.data = data;
                                hit.collLayer = coll.colliderType;
                            }
                        }
                    }
                });
            float droneTime = 0.0f;  // part of the range
            auto* drone = hasDrones ? findHitDrone(ptrHandle,
                                                   sector,
                                                   pos,
                                                   pos2 - pos,
                                                   beam.faction,
                                                   droneTime)
                                    : nullptr;
            if (drone && droneTime * beamData->range < hit.hitT)
            {
                // Without events, these are only for entities
                setBeamHit(ptrHandle,
                           sector,
                           beam,
                           handle,
                           lastHitPos,
                           EntityId::Invalid(),
                           {});
                beam.point2 = pos + droneTime * (pos2 - pos);
                damageDrone(ptrHandle,
                            *drone,
                            beamData->dps * dt,
                            beamData->damageType);
            }
            else if (hit.hitT != INFINITY)
            {
                beam.point2 = hit.hitPoint;
                const auto& data = hit.data;
                if (data.type == world::BpUserType::Ecs)
                {
                    setBeamHit(ptrHandle,
                               sector,
                               beam,
                               handle,
                               lastHitPos,
                               getEntityId(sector, data.data.ent),
                               hit.hitPoint);
                    beamColliderAction(ptrHandle,
                                       sector,
                                       hit.collLayer,
                                       data.data.ent,
                                       *beamData,
                                       hit.hitPoint,
                                       handle.toGenericHandle().idx,
                                       dt,
                                       beam.faction);
                }
            }
            else
            {
                setBeamHit(ptrHandle,
                           sector,
                           beam,
                           handle,
                           lastHitPos,
                           EntityId::Invalid(),
                           {});
                beam.point2 = beam.origin.pos
                              + beamData->range
                                    * smath::rotateVec2(vec2(0.0f, 1.0f), s, c);
            }
            return con::FreeVecForeachRet::OK;
        });
}

void sysItemPhysicsImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    sector->itemPool.foreach (
        [ptrHandle, dt, sector](opool::Item& item, opool::ItemHandle handle)
        {
            con::FreeVecForeachRet ret = con::FreeVecForeachRet::OK;

            // LIFETIME
            item.lifetime += dt;
            if (item.lifetime > item.lifetimeMax)
            {
                return con::FreeVecForeachRet::DESTROY;
            }

            // MOVEMENT
            if (fabs(item.vel.x) > 0.01f || fabs(item.vel.y) > 0.01f)
            {
                auto& ws = ptrHandle->world->getWorldShape();
                auto& trans = item.transform;
                const vec2 posOld = trans.pos;
                trans.pos += item.vel * dt;
                const float spd = glm::length(item.vel);
                const float drag = spd > item.driftSpd
                                       ? opool::Item::kDrag
                                       : opool::Item::kDriftDrag;
                item.vel *= std::max(0.0f, spd - drag * dt) / spd;

                // Stop pseudo physics if sector border
                const float ws2 = ws.sectorSize / 2.0f;
                if (trans.pos.x < -ws2 || trans.pos.x > ws2
                    || trans.pos.y < -ws2 || trans.pos.y > ws2)
                {
                    trans.pos = posOld;
                    item.vel = vec2(0.0f, 0.0f);
                }
                else
                {
                    sector->itemUpdateBroadphase(ptrHandle, handle, item);
                }

                auto slot =
                    ptrHandle->registryMapping->getEntity(item.collExcept);
                sector->queryBroadphasePoint(
                    trans.pos,
                    [slot, sector, ptrHandle, &trans, &item, &ret](
                        const world::BpUserData& data)
                    {
                        if (data.type == world::BpUserType::Ecs)
                        {
                            // todo: For now don't care about ecs collision
                            // when moving
                            auto other = data.data.ent;
                            if (slot && other == slot->entity
                                && slot->sectorId == sector->getId())
                            {
                                return;
                            }

                            auto reg = sector->getRegistry()->getRegistry();
                            auto coll = reg->get<ecs::Collider>(other);
                            auto tr = reg->get<ecs::Transform>(other);
                            auto trc = reg->get<ecs::TransformCache>(other);
                            if (coll.isPointInsideWorld(
                                    trans.pos,
                                    tr,
                                    trc,
                                    &ptrHandle->modManager->getColliderLib()))
                            {
                                if (coll.colliderType
                                    == ecs::CollisionLayer::Ship)
                                {
                                    auto* storage =
                                        reg->try_get<ecs::Storage>(other);
                                    auto* itemData =
                                        ptrHandle->modManager->getItemLib()
                                            .getItem(item.item);
                                    const auto* filter =
                                        reg->try_get<ecs::CollectFilter>(other);
                                    const auto& id =
                                        reg->get<ecs::EntityId>(other);
                                    const bool isDelivery =
                                        item.claim.isDeliveredTo(
                                            id, ptrHandle->simTime);
                                    if (storage && itemData
                                        && (!filter || isDelivery
                                            || filter->accepts(
                                                item.item.toGenericHandle()))
                                        && item.claim.canCollect(
                                            id,
                                            getFaction(*reg, other),
                                            ptrHandle->simTime))
                                    {
                                        uint32_t amountAdded =
                                            storage->tryAddItem(item.item,
                                                                *itemData,
                                                                item.quantity);
                                        item.quantity -= amountAdded;
                                        if (item.quantity <= 0)
                                        {
                                            ret =
                                                con::FreeVecForeachRet::DESTROY;
                                        }
                                        else if (isDelivery)
                                        {
                                            // No space for the rest
                                            item.claim.endDelivery();
                                        }
                                    }
                                }
                            }
                        }
                        else if (data.type == world::BpUserType::Item)
                        {
                            // when near other item stop
                            // item.vel = vec2(0.0f, 0.0f);
                        }
                    });
            }
            return ret;
        });
}

}  // namespace ecs
