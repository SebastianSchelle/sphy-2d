#include "aabb-tree.hpp"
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
#include <lib-collider.hpp>
#include <mod-manager.hpp>
#include <subordinates.hpp>
#include <sys-specsys.hpp>
#include <target-tracker.hpp>
#include <world.hpp>
#include <wreck.hpp>

namespace ecs
{

/** Part of the damage which has an effect on ships */
static inline float getShipDamageFactor(def::DamageType type)
{
    switch (type)
    {
        case def::DamageType::Mining:
            return 0.1f;  // made for stone
        case def::DamageType::Repair:
        case def::DamageType::Collector:
            return 0.0f;
        default:
            return 1.0f;
    }
}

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

static inline void makeWreck(PtrHandle* ptrHandle, const EntityId& entityId)
{
    ai::subordinates::onDestroyed(ptrHandle, entityId);
    std::vector<ModuleRef> modules;
    stripEntity(
        ptrHandle,
        entityId,
        [&](world::Sector* sector, auto& reg, entt::entity entity)
        {
            float health = 0.0f;
            if (const auto* hull = reg.template try_get<Hull>(entity))
            {
                modules = hull->modules;
                const auto* hullData =
                    ptrHandle->modManager->getHullLib().getItem(
                        gobj::HullHandle(hull->hullHandle));
                health = hullData
                             ? hullData->hullpoints * ptrHandle->wreckHealth
                             : 0.0f;
            }
            // At least one hit, else it could not be destroyed
            reg.template emplace_or_replace<Wreck>(
                entity, Wreck{.hp = std::max(health, 1.0f)});
            LG_D("Ship {} destroyed", entityId);
            wreck::stripShip(reg, entity);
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

/** Nothing remains of a destroyed wreck, it explodes and is removed */
static inline void damageWreck(PtrHandle* ptrHandle,
                               world::Sector* sector,
                               entt::entity entity,
                               const EntityId& entityId,
                               float damage)
{
    auto* reg = sector->getRegistry()->getRegistry();
    auto* wreck = reg->try_get<Wreck>(entity);
    if (!wreck || !applyDamage(*wreck, damage))
    {
        return;
    }
    LG_D("Wreck {} destroyed", entityId);
    // It is still visible during the explosions. The clients are a bit behind.
    constexpr float kClientDelay = 0.2f;  // [s]
    const float duration = wreck::calcBreakUpTime(ai::TargetTracker::readSize(
                               sector, entity, ptrHandle))
                           + kClientDelay;
    reg->emplace_or_replace<Lifetime>(
        entity, Lifetime{.lifetime = duration, .duration = duration});
    ptrHandle->events->push(
        {.event = {.time = ptrHandle->simTime,
                   .sectorId = sector->getId(),
                   .data = event::ShipWrecked{.entity = entityId,
                                              .duration = duration}}});
}

static inline void damageShip(PtrHandle* ptrHandle,
                              world::Sector* sector,
                              const entt::entity ship,
                              float damage)
{
    auto reg = sector->getRegistry()->getRegistry();
    auto* hull = reg->try_get<Hull>(ship);
    const auto* entityId = reg->try_get<EntityId>(ship);
    // Several projectiles can hit in the same tick
    if (!hull || !entityId || damage <= 0.0f)
    {
        return;
    }
    if (hull->hp <= 0.0f)
    {
        damageWreck(ptrHandle, sector, ship, *entityId, damage);
        return;
    }
    if (!applyDamage(*hull, damage))
    {
        // Later, modules can still be in another sector
        sector->addSingleThreadedTask([id = *entityId](PtrHandle* ptrHandle)
                                      { makeWreck(ptrHandle, id); });
    }
    ptrHandle->events->push(
        {.event = {.time = ptrHandle->simTime,
                   .sectorId = sector->getId(),
                   .data = event::HullState{.entity = *entityId,
                                            .hp = hull->hp,
                                            .shield = hull->shield}}});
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
                       projData.dmg * getShipDamageFactor(projData.damageType));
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
                damageShip(ptrHandle,
                           sector,
                           other,
                           beamData.dps * dt * float(kShipDamageFrames)
                               * getShipDamageFactor(beamData.damageType));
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

void sysProjPhysicsImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    sector->projectilePool.foreach (
        [ptrHandle, dt, sector](opool::Projectile& projectile,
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

    sector->beamPool.foreach (
        [ptrHandle, dt, sector](opool::Beam& beam, opool::BeamHandle handle)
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
                        thread_local std::vector<vec2> w1;
                        sat2d::translateVertices(
                            collItem->vertices, w1, tr.pos, trc.c, trc.s);
                        const vec2 dir =
                            smath::rotateVec2(vec2(0.0f, 1.0f), s, c);
                        vec2 hitPoint;
                        float hitT;
                        // todo: maybe cheaper in local space of collider?
                        if (sat2d::rayVsConvex(beam.origin.pos,
                                               dir,
                                               beamData->range,
                                               w1,
                                               hitT,
                                               hitPoint))
                        {
                            if (hitT < hit.hitT)
                            {
                                hit.hitT = hitT;
                                hit.hitPoint = hitPoint;
                                hit.data = data;
                                hit.collLayer = coll.colliderType;
                            }
                        }
                    }
                });
            if (hit.hitT != INFINITY)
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
                item.vel -= glm::normalize(item.vel) * 5.0f * dt;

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
                                    if (storage && itemData)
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
