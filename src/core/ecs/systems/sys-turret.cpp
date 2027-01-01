#include "sys-turret.hpp"
#include "comp-ident.hpp"
#include "comp-phy.hpp"
#include "comp-turret.hpp"
#include "entt/entity/fwd.hpp"
#include "glm/geometric.hpp"
#include "lib-modules.hpp"
#include "lib-projectile.hpp"
#include "logging.hpp"
#include "pool-objects.hpp"
#include "ptr-handle.hpp"
#include "std-inc.hpp"
#include "turret-def.hpp"
#include <cmath>
#include <engine.hpp>
#include <event-dispatcher.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/norm.hpp>

namespace ecs
{

constexpr float kAngleErrorThreshold = 2.0f * M_PIf / 180.0f;
constexpr float kLineMargin = 4.0f;  // line of fire to other ships [m]

static inline float aimToTarget(const Transform& trSelf, const vec2& tgtPos)
{
    const vec2 turretPos = trSelf.pos;
    const vec2 dir = tgtPos - turretPos;
    const float tgtAngle = atan2f(-dir.x, dir.y) - trSelf.rot;
    return tgtAngle;
}

static inline float gotoAngle(gobj::mdata::Turret& libTurretData,
                              float& currentAngle,
                              float tgtAngle,
                              float dt)
{
    const float maxStep = libTurretData.rotSpeed * dt;
    const float min = libTurretData.minAngle;
    const float max = libTurretData.maxAngle;
    if (smath::isFullCircle(min, max))
    {
        const float delta = smath::angleError(tgtAngle, currentAngle);
        return currentAngle + std::clamp(delta, -maxStep, maxStep);
    }
    // The shortest path could lead through the blocked sector, so move
    // linearly inside of the limits
    const float current = smath::angleLimit(currentAngle, min, max);
    const float delta = smath::angleLimit(tgtAngle, min, max) - current;
    return current + std::clamp(delta, -maxStep, maxStep);
}

inline static void calcExit(const ecs::Transform& parentTr,
                            const ecs::Turret& turr,
                            const vec2& barrelExit,
                            vec2& exit,
                            float& rot)
{
    rot = parentTr.rot + turr.currentAngle;
    const float s = sinf(rot);
    const float c = cosf(rot);
    exit = parentTr.pos + smath::rotateVec2(barrelExit, s, c);
}


inline static void calcExitNDir(const ecs::Transform& parentTr,
                                const ecs::Turret& turr,
                                float exitSpeed,
                                const vec2& barrelExit,
                                vec2& exit,
                                float& rot,
                                vec2& vel)
{
    rot = parentTr.rot + turr.currentAngle;
    const float s = sinf(rot);
    const float c = cosf(rot);
    exit = parentTr.pos + smath::rotateVec2(barrelExit, s, c);
    const vec2 fireDir = smath::rotateVec2(vec2(0.0f, 1.0f), s, c);
    vel = fireDir * exitSpeed;
}

inline static vec2 fireDirection(float rot)
{
    return smath::rotateVec2(vec2(0.0f, 1.0f), sinf(rot), cosf(rot));
}

inline vec2 getEntityVel(ecs::PtrHandle* ptrHandle,
                         entt::registry* reg,
                         ecs::EntityId parent)
{
    vec2 parVel = vec2(0.0f, 0.0f);
    auto slot = ptrHandle->registryMapping->getEntity(parent);
    if (slot)
    {
        auto* physBody = reg->try_get<PhysicsBody>(slot->entity);
        if (physBody)
        {
            parVel = physBody->vel;
        }
    }
    return parVel;
}

/** Invalid if the ship is currently in another sector */
inline GenericHandle getParentFaction(ecs::PtrHandle* ptrHandle,
                                      world::Sector* sector,
                                      const ecs::EntityId& parent)
{
    const auto slot = ptrHandle->registryMapping->getEntity(parent);
    return slot && slot->sectorId == sector->getId()
               ? getFaction(*sector->getRegistry()->getRegistry(), slot->entity)
               : GenericHandle::Invalid();
}

std::optional<float> calcTurretAimAngle(PtrHandle* ptrHandle,
                                        entt::registry* reg,
                                        const gobj::mdata::Turret& turretData,
                                        const Transform& trSelf,
                                        EntityId parent,
                                        entt::entity target)
{
    const auto* trTgt = reg->try_get<Transform>(target);
    if (!trTgt)
    {
        return std::nullopt;
    }
    if (turretData.type != def::TurretType::Projectile)
    {
        return aimToTarget(trSelf, trTgt->pos);
    }
    const auto& projectileData =
        std::get<gobj::mdata::Turret::ProjectileData>(turretData.data);
    const auto* phyTgt = reg->try_get<PhysicsBody>(target);
    const vec2 tgtVel = phyTgt ? phyTgt->vel : vec2(0.0f, 0.0f);
    const vec2 dir =
        smath::calculateInterceptDirection(trSelf.pos,
                                           trTgt->pos,
                                           getEntityVel(ptrHandle, reg, parent),
                                           projectileData.exitSpeed,
                                           tgtVel);
    return atan2f(-dir.x, dir.y) - trSelf.rot;
}

/** Time until a shot hits the collider, both keep their velocity */
static std::optional<float> calcShotHitTime(const entt::registry& reg,
                                            PtrHandle* ptrHandle,
                                            const vec2& origin,
                                            const vec2& shotVel,
                                            entt::entity entity,
                                            float maxTime)
{
    const auto* collider = reg.try_get<Collider>(entity);
    const auto* tr = reg.try_get<Transform>(entity);
    const auto* trCache = reg.try_get<TransformCache>(entity);
    if (!collider || !tr || !trCache)
    {
        return std::nullopt;
    }
    const auto* vertices =
        collider->getVertices(&ptrHandle->modManager->getColliderLib());
    if (!vertices)
    {
        return std::nullopt;
    }
    // In the space of the collider
    const vec2 localOrigin =
        smath::rotateVec2(origin - tr->pos, -trCache->s, trCache->c);
    const vec2 localVel = smath::rotateVec2(shotVel, -trCache->s, trCache->c);
    float time;
    vec2 point;
    if (!sat2d::rayVsConvex(
            localOrigin, localVel, maxTime, *vertices, time, point))
    {
        return std::nullopt;
    }
    return time;
}

bool isLineOfFireFree(PtrHandle* ptrHandle,
                      world::Sector* sector,
                      const gobj::mdata::Turret& turretData,
                      const Transform& trSelf,
                      float angle,
                      EntityId parent,
                      entt::entity target)
{
    const auto& reg = *sector->getRegistry()->getRegistry();
    const auto* trTarget = reg.try_get<Transform>(target);
    if (!trTarget)
    {
        return false;
    }
    const float rot = trSelf.rot + angle;
    const float s = sinf(rot);
    const float c = cosf(rot);
    vec2 origin = trSelf.pos;
    if (!turretData.barrelExits.empty())
    {
        origin += smath::rotateVec2(turretData.barrelExits[0], s, c);
    }
    // Beams arrive at once: 1 m/s, so the time is the distance
    vec2 shotVel = smath::rotateVec2(vec2(0.0f, 1.0f), s, c);
    const auto* projectile =
        std::get_if<gobj::mdata::Turret::ProjectileData>(&turretData.data);
    if (projectile)
    {
        shotVel = shotVel * projectile->exitSpeed
                  + getEntityVel(
                      ptrHandle, sector->getRegistry()->getRegistry(), parent);
    }
    const auto relativeVel = [&](entt::entity entity)
    {
        const auto* phy = reg.try_get<PhysicsBody>(entity);
        return projectile && phy ? shotVel - phy->vel : shotVel;
    };

    // Until the target is hit, or up to its center if it is missed
    const vec2 targetVel = relativeVel(target);
    const float centerTime = glm::distance(origin, trTarget->pos)
                             / std::max(glm::length(targetVel), 1e-3f);
    const float maxTime =
        calcShotHitTime(
            reg, ptrHandle, origin, targetVel, target, centerTime * 1.5f)
            .value_or(centerTime);

    const auto parentSlot = ptrHandle->registryMapping->getEntity(parent);
    con::AABB area{.lower = origin, .upper = origin};
    area = area.sweep(shotVel, maxTime);
    area.fatten(kLineMargin);
    if (projectile)
    {
        // Others may fly into the line until the projectile is there
        constexpr float maxOtherSpd = 50.0f;
        area.fatten(std::min(maxOtherSpd * maxTime, turretData.range));
    }
    bool isFree = true;
    sector->queryBroadphase(
        area,
        [&](const world::BpUserData& data)
        {
            if (!isFree || data.type != world::BpUserType::Ecs)
            {
                return;
            }
            const auto other = data.data.ent;
            if (other == target
                || (parentSlot && parentSlot->sectorId == sector->getId()
                    && parentSlot->entity == other))
            {
                return;
            }
            // Ships may change their velocity, so keep a distance to them
            const auto* collider = reg.try_get<Collider>(other);
            const bool isAsteroid =
                collider && collider->colliderType == CollisionLayer::Asteroid;
            const vec2 vel = relativeVel(other);
            for (const float offset : {0.0f, -kLineMargin, kLineMargin})
            {
                isFree = isFree
                         && !calcShotHitTime(reg,
                                             ptrHandle,
                                             origin + offset * vec2(c, s),
                                             vel,
                                             other,
                                             maxTime);
                if (isAsteroid)
                {
                    break;
                }
            }
        });
    return isFree;
}

/** Projectile turrets only shoot if they are reloaded */
static bool isReadyToFire(const Turret& turret)
{
    const auto* projectile = std::get_if<Turret::ProjectileData>(&turret.data);
    return !projectile || projectile->reloadTimer <= 0.0f;
}

void sysTurretImpl(world::Sector* sector, const float dt, PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    reg->view<Turret, Module, Transform, SectorId>().each(
        [ptrHandle, dt, reg, sector](auto entity,
                                     auto& turret,
                                     auto& module,
                                     auto& transform,
                                     auto& sectorId)
        {
            gobj::ModuleHandle moduleHandle = module.moduleHandle;
            gobj::Module* moduleItem =
                ptrHandle->modManager->getModuleLib().getItem(moduleHandle);
            if (moduleItem && moduleItem->type == gobj::ModuleType::Turret)
            {
                gobj::mdata::Turret libTurretData =
                    std::get<gobj::mdata::Turret>(moduleItem->data);
                // Turret rotation
                switch (turret.aimMode)
                {
                    case Turret::AimMode::Angle:
                    {
                        Turret::AngleData& angleData =
                            std::get<Turret::AngleData>(turret.aimData);
                        turret.currentAngle =
                            smath::angleLimit(angleData.angle,
                                              libTurretData.minAngle,
                                              libTurretData.maxAngle);
                    }
                    break;
                    case Turret::AimMode::Player:
                    case Turret::AimMode::Point:
                    {
                        Turret::PointData& pointData =
                            std::get<Turret::PointData>(turret.aimData);
                        const vec2 tgtPos = pointData.pos;
                        const float tgtAngle = aimToTarget(transform, tgtPos);
                        turret.currentAngle = gotoAngle(
                            libTurretData, turret.currentAngle, tgtAngle, dt);
                    }
                    break;
                    case Turret::AimMode::Entity:
                    {
                        Turret::EntityData& entityData =
                            std::get<Turret::EntityData>(turret.aimData);
                        auto slot = ptrHandle->registryMapping->getEntity(
                            entityData.entityId);
                        if (!slot || slot->sectorId != sector->getId())
                        {
                            turret.aimMode = Turret::AimMode::None;
                            turret.fireMode = Turret::FireMode::None;
                            return;
                        }
                        const auto aimAngle = calcTurretAimAngle(ptrHandle,
                                                                 reg,
                                                                 libTurretData,
                                                                 transform,
                                                                 module.parent,
                                                                 slot->entity);
                        if (aimAngle)
                        {
                            const float tgtAngle = *aimAngle;
                            turret.currentAngle = gotoAngle(libTurretData,
                                                            turret.currentAngle,
                                                            tgtAngle,
                                                            dt);
                            switch (turret.fireMode)
                            {
                                case Turret::FireMode::AutoAngle:
                                    // Compares the unrestricted angle: no
                                    // firing if the limits prevent aiming
                                    turret.isFiring =
                                        fabsf(smath::angleError(
                                            tgtAngle, turret.currentAngle))
                                        < kAngleErrorThreshold;
                                    // Others could be in the way by now
                                    if (turret.isFiring
                                        && isReadyToFire(turret))
                                    {
                                        turret.isFiring = isLineOfFireFree(
                                            ptrHandle,
                                            sector,
                                            libTurretData,
                                            transform,
                                            turret.currentAngle,
                                            module.parent,
                                            slot->entity);
                                    }
                                    break;
                                default:
                                    break;
                            }
                        }
                    }
                    break;
                    default:
                        break;
                }

                // Turret firing
                switch (libTurretData.type)
                {
                    case def::TurretType::Projectile:
                    {
                        gobj::mdata::Turret::ProjectileData& projectileData =
                            std::get<gobj::mdata::Turret::ProjectileData>(
                                libTurretData.data);
                        Turret::ProjectileData& ballisticData =
                            std::get<Turret::ProjectileData>(turret.data);
                        if (ballisticData.reloadTimer > 0.0f)
                        {
                            ballisticData.reloadTimer -= dt;
                        }
                        else if (turret.fireMode != Turret::FireMode::None
                                 && turret.isFiring)
                        {
                            const gobj::Projectile* proj =
                                ptrHandle->modManager->getProjectileLib()
                                    .getItem(projectileData.projectile);
                            if (!proj)
                            {
                                break;
                            }
                            ballisticData.reloadTimer =
                                projectileData.reloadTime;

                            vec2 exit;
                            float rot;
                            vec2 vel;
                            calcExitNDir(transform,
                                         turret,
                                         projectileData.exitSpeed,
                                         libTurretData.barrelExits[0],
                                         exit,
                                         rot,
                                         vel);
                            vec2 parVel =
                                getEntityVel(ptrHandle, reg, module.parent);
                            sector->spawnOpool<opool::Projectile>(
                                ptrHandle,
                                opool::Projectile{
                                    .transform = ecs::Transform{exit, rot},
                                    .collExcept = module.parent,
                                    .proj = projectileData.projectile,
                                    .vel = parVel + vel,
                                    .lifetimeMax = proj->lifetime,
                                    .faction = getParentFaction(
                                        ptrHandle, sector, module.parent)});
                            ptrHandle->events->pushLocal(
                                ptrHandle,
                                sector->getId(),
                                exit,
                                ptrHandle->events->config.turretFireRadius,
                                event::TurretFire{
                                    .turret = moduleHandle.toGenericHandle(),
                                    .pos = exit,
                                    .dir = fireDirection(rot),
                                    .vel = parVel});
                        }
                    }
                    break;
                    case def::TurretType::Railgun:
                    case def::TurretType::Missile:
                        break;
                    case def::TurretType::Laser:
                    {
                        gobj::mdata::Turret::LaserData& laserData =
                            std::get<gobj::mdata::Turret::LaserData>(
                                libTurretData.data);
                        Turret::LaserData& laserState =
                            std::get<Turret::LaserData>(turret.data);

                        const bool fire =
                            turret.fireMode != Turret::FireMode::None
                            && turret.isFiring;
                        const bool wasFiring = laserState.charge.firing;
                        if (laserState.charge.update(
                                fire, laserData.onTime, laserData.offTime, dt))
                        {
                            if (!wasFiring)
                            {
                                vec2 exit;
                                float rot;
                                calcExit(transform,
                                         turret,
                                         libTurretData.barrelExits[0],
                                         exit,
                                         rot);
                                laserState
                                    .beam = sector->spawnOpool<opool::Beam>(
                                    ptrHandle,
                                    opool::Beam{
                                        .origin{.pos = exit, .rot = rot},
                                        .collExcept = module.parent,
                                        .beam = laserData.beam,
                                        .turret =
                                            moduleHandle.toGenericHandle(),
                                        .startTime = ptrHandle->simTime,
                                        .faction = getParentFaction(
                                            ptrHandle, sector, module.parent)});
                                // The stop event is created by sysBeamPhysics
                                ptrHandle->events->pushLocal(
                                    ptrHandle,
                                    sector->getId(),
                                    exit,
                                    ptrHandle->events->config.turretFireRadius,
                                    event::BeamStart{
                                        .handle =
                                            laserState.beam.toGenericHandle(),
                                        .turret =
                                            moduleHandle.toGenericHandle(),
                                        .pos = exit,
                                        .dir = fireDirection(rot)});
                            }
                            else
                            {
                                auto* beam =
                                    sector->beamPool.getObject(laserState.beam);
                                if (beam)
                                {
                                    vec2 exit;
                                    float rot;
                                    calcExit(transform,
                                             turret,
                                             libTurretData.barrelExits[0],
                                             exit,
                                             rot);
                                    beam->origin.pos = exit;
                                    beam->origin.rot = rot;
                                }
                            }
                        }
                        else if (wasFiring)
                        {
                            sector->beamPool.destroyObject(laserState.beam);
                        }
                    }
                    break;
                    default:
                        break;
                }
            }
        });
}


void sysCollectorImpl(world::Sector* sector,
                      const float dt,
                      PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    reg->view<Collector, Module, Transform, SectorId>().each(
        [ptrHandle, dt, reg, sector](auto entity,
                                     auto& collector,
                                     auto& module,
                                     auto& transform,
                                     auto& sectorId)
        {
            if (!collector.en)
            {
                return;
            }
            if (collector.currTarget != GenericHandle32::Invalid())
            {
                auto* item = sector->itemPool.getObject(collector.currTarget);
                // Else it is the item of another ship: after a change of the
                // sector the handle belongs to the wrong pool
                if (item && item->claim.grabbedBy == module.parent)
                {
                    gobj::ModuleHandle moduleHandle = module.moduleHandle;
                    gobj::Module* moduleItem =
                        ptrHandle->modManager->getModuleLib().getItem(
                            moduleHandle);
                    if (moduleItem
                        && moduleItem->type == gobj::ModuleType::Collector)
                    {
                        gobj::mdata::Collector collectorData =
                            std::get<gobj::mdata::Collector>(moduleItem->data);
                        gobj::Beam* collBeam =
                            ptrHandle->modManager->getBeamLib().getItem(
                                collectorData.beam);

                        const float range = collBeam->range;
                        float dist2loc =
                            glm::length2(item->transform.pos - transform.pos);
                        if (dist2loc > range * range)
                        {
                            sector->beamPool.destroyObject(
                                collector.beamHandle);
                            collector.currTarget = GenericHandle32::Invalid();
                            return;
                        }

                        auto beam =
                            sector->beamPool.getObject(collector.beamHandle);
                        if (beam)
                        {
                            item->claim.grab(module.parent, ptrHandle->simTime);
                            beam->origin.pos = transform.pos;
                            beam->point2 = item->transform.pos;
                            item->vel = glm::normalize(transform.pos
                                                       - item->transform.pos)
                                        * collectorData.spd;
                        }
                    }
                }
                else
                {
                    sector->beamPool.destroyObject(collector.beamHandle);
                    collector.currTarget = GenericHandle32::Invalid();
                }
            }
            else
            {
                if (collector.counter--)
                {
                    return;
                }
                collector.counter = 50;
                gobj::ModuleHandle moduleHandle = module.moduleHandle;
                gobj::Module* moduleItem =
                    ptrHandle->modManager->getModuleLib().getItem(moduleHandle);
                if (moduleItem
                    && moduleItem->type == gobj::ModuleType::Collector)
                {
                    gobj::mdata::Collector collectorData =
                        std::get<gobj::mdata::Collector>(moduleItem->data);
                    gobj::Beam* beam =
                        ptrHandle->modManager->getBeamLib().getItem(
                            collectorData.beam);
                    if (!beam)
                    {
                        return;
                    }
                    const float range = beam->range;
                    const vec2 pos1 =
                        transform.pos - vec2(range / 2.0f, range / 2.0f);
                    const vec2 pos2 =
                        transform.pos + vec2(range / 2.0f, range / 2.0f);

                    const vec2 aa = vec2(std::min(pos1.x, pos2.x),
                                         std::min(pos1.y, pos2.y));
                    const vec2 bb = vec2(std::max(pos1.x, pos2.x),
                                         std::max(pos1.y, pos2.y));
                    const con::AABB aabb = {.lower = aa, .upper = bb};

                    opool::ItemHandle selectedItemHandle =
                        opool::ItemHandle::Invalid();
                    float dist2 = INFINITY;
                    opool::Item* selectedItem;
                    const long now = ptrHandle->simTime;
                    const auto faction =
                        getParentFaction(ptrHandle, sector, module.parent);
                    sector->queryBroadphase(
                        aabb,
                        [reg,
                         ptrHandle,
                         sector,
                         &transform,
                         range,
                         &beam,
                         &module,
                         &faction,
                         now,
                         &dist2,
                         &selectedItemHandle,
                         &selectedItem](const world::BpUserData& data)
                        {
                            if (data.type == world::BpUserType::Item)
                            {
                                opool::ItemHandle ih = data.data.itemHandle;
                                auto item = sector->itemPool.getObject(ih);
                                // Also not by two beams of the same ship
                                if (item && !item->claim.isGrabbed(now)
                                    && item->claim.canCollect(
                                        module.parent, faction, now))
                                {
                                    float dist2loc = glm::length2(
                                        item->transform.pos - transform.pos);
                                    if (dist2loc < range * range
                                        && dist2loc < dist2)
                                    {
                                        dist2 = dist2loc;
                                        selectedItemHandle = ih;
                                        selectedItem = item;
                                    }
                                }
                            }
                        });
                    if (dist2 != INFINITY)
                    {
                        selectedItem->claim.grab(module.parent, now);
                        collector.currTarget =
                            selectedItemHandle.toGenericHandle();
                        collector.beamHandle =
                            sector
                                ->spawnOpool<opool::Beam>(
                                    ptrHandle,
                                    opool::Beam{.origin = transform.pos,
                                                .point2 =
                                                    selectedItem->transform.pos,
                                                .beam = collectorData.beam})
                                .toGenericHandle();
                    }
                }
            }
        });
}

}  // namespace ecs
