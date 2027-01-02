#include "sys-turret.hpp"
#include "comp-collect-filter.hpp"
#include "comp-ident.hpp"
#include "comp-phy.hpp"
#include "comp-storage.hpp"
#include "comp-struct.hpp"
#include "comp-turret-groups.hpp"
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
#include <turret-tool.hpp>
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

static inline float
gotoAngle(float rotSpeed, const Turret& turret, float tgtAngle, float dt)
{
    const float maxStep = rotSpeed * dt;
    const float currentAngle = turret.currentAngle;
    const float min = turret.minAngle;
    const float max = turret.maxAngle;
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

/** nullptr if the ship collects everything */
inline const CollectFilter* getParentFilter(ecs::PtrHandle* ptrHandle,
                                            world::Sector* sector,
                                            const ecs::EntityId& parent)
{
    const auto slot = ptrHandle->registryMapping->getEntity(parent);
    return slot && slot->sectorId == sector->getId()
               ? sector->getRegistry()->getRegistry()->try_get<CollectFilter>(
                     slot->entity)
               : nullptr;
}

/** False if the storage of the ship for this kind of items is full */
static bool hasStorageFor(ecs::PtrHandle* ptrHandle,
                          world::Sector* sector,
                          const ecs::EntityId& ship,
                          const gobj::ItemHandle& item)
{
    const auto slot = ptrHandle->registryMapping->getEntity(ship);
    const auto* storage =
        slot && slot->sectorId == sector->getId()
            ? sector->getRegistry()->getRegistry()->try_get<Storage>(
                  slot->entity)
            : nullptr;
    const auto* data = ptrHandle->modManager->getItemLib().getItem(item);
    return storage && data && storage->calcFittingQuantity(*data) > 0;
}

/** As calcTurretAimAngle(), for a position with a velocity */
static float calcAimAngle(PtrHandle* ptrHandle,
                          entt::registry* reg,
                          const gobj::mdata::Turret& turretData,
                          const Transform& trSelf,
                          const EntityId& parent,
                          const vec2& targetPos,
                          const vec2& targetVel)
{
    const auto* projectile =
        std::get_if<gobj::mdata::Turret::ProjectileData>(&turretData.data);
    if (turretData.type != def::TurretType::Projectile || !projectile)
    {
        return aimToTarget(trSelf, targetPos);
    }
    const vec2 dir =
        smath::calculateInterceptDirection(trSelf.pos,
                                           targetPos,
                                           getEntityVel(ptrHandle, reg, parent),
                                           projectile->exitSpeed,
                                           targetVel);
    return atan2f(-dir.x, dir.y) - trSelf.rot;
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
    const auto* phyTgt = reg->try_get<PhysicsBody>(target);
    return calcAimAngle(ptrHandle,
                        reg,
                        turretData,
                        trSelf,
                        parent,
                        trTgt->pos,
                        phyTgt ? phyTgt->vel : vec2(0.0f, 0.0f));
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
    const auto* def =
        collider->getColliderDef(&ptrHandle->modManager->getColliderLib());
    if (!def)
    {
        return std::nullopt;
    }
    // In the space of the collider
    const vec2 localOrigin =
        smath::rotateVec2(origin - tr->pos, -trCache->s, trCache->c);
    const vec2 localVel = smath::rotateVec2(shotVel, -trCache->s, trCache->c);
    float time;
    vec2 point;
    if (!sat2d::rayVsParts(localOrigin,
                           localVel,
                           maxTime,
                           def->vertices,
                           def->parts,
                           time,
                           point))
    {
        return std::nullopt;
    }
    return time;
}

/** Way of a shot. Beams arrive at once: 1 m/s, so the time is the distance */
struct Shot
{
    vec2 origin;
    vec2 vel;
    vec2 side;  // unit vector
    bool isProjectile;
};

static Shot calcShot(PtrHandle* ptrHandle,
                     world::Sector* sector,
                     const gobj::mdata::Turret& turretData,
                     const Transform& trSelf,
                     float angle,
                     const EntityId& parent)
{
    const float rot = trSelf.rot + angle;
    const float s = sinf(rot);
    const float c = cosf(rot);
    Shot shot{.origin = trSelf.pos,
              .vel = smath::rotateVec2(vec2(0.0f, 1.0f), s, c),
              .side = vec2(c, s),
              .isProjectile = false};
    if (!turretData.barrelExits.empty())
    {
        shot.origin += smath::rotateVec2(turretData.barrelExits[0], s, c);
    }
    if (const auto* projectile =
            std::get_if<gobj::mdata::Turret::ProjectileData>(&turretData.data))
    {
        shot.isProjectile = true;
        shot.vel = shot.vel * projectile->exitSpeed
                   + getEntityVel(
                       ptrHandle, sector->getRegistry()->getRegistry(), parent);
    }
    return shot;
}

static vec2
calcRelativeVel(const entt::registry& reg, const Shot& shot, entt::entity other)
{
    const auto* phy = reg.try_get<PhysicsBody>(other);
    return shot.isProjectile && phy ? shot.vel - phy->vel : shot.vel;
}

/** @param target  ignored, null if it is not an entity */
static bool isShotFree(PtrHandle* ptrHandle,
                       world::Sector* sector,
                       const gobj::mdata::Turret& turretData,
                       const Shot& shot,
                       float maxTime,
                       const EntityId& parent,
                       entt::entity target)
{
    const auto& reg = *sector->getRegistry()->getRegistry();
    const auto parentSlot = ptrHandle->registryMapping->getEntity(parent);
    con::AABB area{.lower = shot.origin, .upper = shot.origin};
    area = area.sweep(shot.vel, maxTime);
    area.fatten(kLineMargin);
    if (shot.isProjectile)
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
            const vec2 vel = calcRelativeVel(reg, shot, other);
            for (const float offset : {0.0f, -kLineMargin, kLineMargin})
            {
                isFree = isFree
                         && !calcShotHitTime(reg,
                                             ptrHandle,
                                             shot.origin + offset * shot.side,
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
    const Shot shot =
        calcShot(ptrHandle, sector, turretData, trSelf, angle, parent);
    // Until the target is hit, or up to its center if it is missed
    const vec2 targetVel = calcRelativeVel(reg, shot, target);
    const float centerTime = glm::distance(shot.origin, trTarget->pos)
                             / std::max(glm::length(targetVel), 1e-3f);
    const float maxTime =
        calcShotHitTime(
            reg, ptrHandle, shot.origin, targetVel, target, centerTime * 1.5f)
            .value_or(centerTime);
    return isShotFree(
        ptrHandle, sector, turretData, shot, maxTime, parent, target);
}

/** As isLineOfFireFree() */
static bool isLineToDroneFree(PtrHandle* ptrHandle,
                              world::Sector* sector,
                              const gobj::mdata::Turret& turretData,
                              const Transform& trSelf,
                              float angle,
                              const EntityId& parent,
                              const opool::Drone& drone)
{
    const Shot shot =
        calcShot(ptrHandle, sector, turretData, trSelf, angle, parent);
    const vec2 vel = shot.isProjectile ? shot.vel - drone.vel : shot.vel;
    return isShotFree(ptrHandle,
                      sector,
                      turretData,
                      shot,
                      glm::distance(shot.origin, drone.transform.pos)
                          / std::max(glm::length(vel), 1e-3f),
                      parent,
                      entt::null);
}

/**
 * Point defense shoots at drones first, all other weapons only if they do not
 * fight against a ship. Not if the player aims, or if the group has other
 * orders.
 */
static bool mayShootDrones(PtrHandle* ptrHandle,
                           world::Sector* sector,
                           const Turret& turret,
                           const gobj::mdata::Turret& turretData,
                           const EntityId& self,
                           entt::entity parent)
{
    constexpr float kMinFactor = 0.25f;  // others are tools
    const auto& reg = *sector->getRegistry()->getRegistry();
    const auto* hull = reg.try_get<Hull>(parent);
    const auto type = mod::getDamageType(*ptrHandle->modManager, turretData);
    if (!hull || hull->hp <= 0.0f || turret.aimMode == Turret::AimMode::Player
        || !type || ptrHandle->damageFactors.at(*type).hull < kMinFactor)
    {
        return false;
    }
    if (const auto* groups = reg.try_get<TurretGroups>(parent))
    {
        const auto it =
            std::ranges::find(hull->modules, self, &ModuleRef::entityId);
        const auto behaviour =
            groups->getGroup(size_t(it - hull->modules.begin())).behaviour;
        if (behaviour != TurretBehaviour::Auto
            && behaviour != TurretBehaviour::Attack)
        {
            return false;
        }
    }
    if (turretData.pointDefense || turret.aimMode != Turret::AimMode::Entity)
    {
        return true;
    }
    const auto* slot = ptrHandle->registryMapping->getEntity(
        std::get<Turret::EntityData>(turret.aimData).entityId);
    const auto* target = slot && slot->sectorId == sector->getId()
                             ? reg.try_get<Hull>(slot->entity)
                             : nullptr;
    return !target || target->hp <= 0.0f;
}

/** Nearest enemy drone which can be hit, Invalid: none */
static opool::DroneHandle findDrone(PtrHandle* ptrHandle,
                                    world::Sector* sector,
                                    const Turret& turret,
                                    const gobj::mdata::Turret& turretData,
                                    const Transform& trSelf,
                                    const EntityId& parent)
{
    auto best = opool::DroneHandle::Invalid();
    float bestDist = turretData.range;
    const auto faction = getParentFaction(ptrHandle, sector, parent);
    if (faction == GenericHandle::Invalid())
    {
        return best;
    }
    sector->queryBroadphase(
        con::AABB{.lower = trSelf.pos - vec2(turretData.range),
                  .upper = trSelf.pos + vec2(turretData.range)},
        [&](const world::BpUserData& data)
        {
            const auto* drone =
                data.type == world::BpUserType::Drone
                    ? sector->dronePool.getObject(data.data.droneHandle)
                    : nullptr;
            if (!drone || drone->faction == faction
                || drone->faction == GenericHandle::Invalid())
            {
                return;
            }
            const float dist = glm::distance(drone->transform.pos, trSelf.pos);
            if (dist >= bestDist)
            {
                return;
            }
            const float angle =
                calcAimAngle(ptrHandle,
                             sector->getRegistry()->getRegistry(),
                             turretData,
                             trSelf,
                             parent,
                             drone->transform.pos,
                             drone->vel);
            if (smath::angleInLimits(angle, turret.minAngle, turret.maxAngle)
                && isLineToDroneFree(ptrHandle,
                                     sector,
                                     turretData,
                                     trSelf,
                                     angle,
                                     parent,
                                     *drone))
            {
                bestDist = dist;
                best = data.data.droneHandle;
            }
        });
    return best;
}

/** False if it still has to turn, or if the limits prevent aiming */
static bool isAimed(const Turret& turret, float tgtAngle)
{
    return fabsf(smath::angleError(tgtAngle, turret.currentAngle))
           < kAngleErrorThreshold;
}

/** Projectile turrets only shoot if they are reloaded */
static bool isReadyToFire(const Turret& turret)
{
    const auto* projectile = std::get_if<Turret::ProjectileData>(&turret.data);
    return !projectile || projectile->reloadTimer <= 0.0f;
}

/** @return true if the turret shoots at a drone instead of its target */
static bool aimAtDrone(PtrHandle* ptrHandle,
                       world::Sector* sector,
                       Turret& turret,
                       const gobj::mdata::Turret& turretData,
                       const Transform& transform,
                       const EntityId& self,
                       const EntityId& parent,
                       bool hasDrones,
                       float dt)
{
    constexpr uint32_t kInterval = 15;  // [frames]
    const bool hadDrone = turret.drone.isValid();
    if ((ptrHandle->frameCnt + self.index) % kInterval == 0)
    {
        const auto* slot = ptrHandle->registryMapping->getEntity(parent);
        turret.drone =
            hasDrones && slot && slot->sectorId == sector->getId()
                    && mayShootDrones(ptrHandle,
                                      sector,
                                      turret,
                                      turretData,
                                      self,
                                      slot->entity)
                ? findDrone(
                      ptrHandle, sector, turret, turretData, transform, parent)
                : opool::DroneHandle::Invalid();
    }
    const auto* drone = sector->dronePool.getObject(turret.drone);
    if (!drone || !drone->hasCollider())
    {
        turret.drone = opool::DroneHandle::Invalid();
        turret.isFiring = turret.isFiring && !hadDrone;
        return false;
    }
    const float angle = calcAimAngle(ptrHandle,
                                     sector->getRegistry()->getRegistry(),
                                     turretData,
                                     transform,
                                     parent,
                                     drone->transform.pos,
                                     drone->vel);
    turret.currentAngle = gotoAngle(turretData.rotSpeed, turret, angle, dt);
    turret.isFiring = isAimed(turret, angle)
                      && (!isReadyToFire(turret)
                          || isLineToDroneFree(ptrHandle,
                                               sector,
                                               turretData,
                                               transform,
                                               turret.currentAngle,
                                               parent,
                                               *drone));
    return true;
}

void sysTurretImpl(world::Sector* sector, const float dt, PtrHandle* ptrHandle)
{
    bool hasDrones = false;
    sector->dronePool.foreach (
        [&hasDrones](opool::Drone& drone, opool::DroneHandle)
        {
            hasDrones |= drone.hasCollider();
            return con::FreeVecForeachRet::OK;
        });
    auto* reg = sector->getRegistry()->getRegistry();
    reg->view<Turret, Module, Transform, SectorId>().each(
        [ptrHandle, dt, reg, sector, hasDrones](auto entity,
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
                // The player holds the trigger, but it may still have to turn
                bool waitsForAim = false;
                const auto* self = reg->template try_get<EntityId>(entity);
                const bool atDrone = self
                                     && aimAtDrone(ptrHandle,
                                                   sector,
                                                   turret,
                                                   libTurretData,
                                                   transform,
                                                   *self,
                                                   module.parent,
                                                   hasDrones,
                                                   dt);
                // Turret rotation
                switch (atDrone ? Turret::AimMode::None : turret.aimMode)
                {
                    case Turret::AimMode::Angle:
                    {
                        Turret::AngleData& angleData =
                            std::get<Turret::AngleData>(turret.aimData);
                        turret.currentAngle = smath::angleLimit(
                            angleData.angle, turret.minAngle, turret.maxAngle);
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
                            libTurretData.rotSpeed, turret, tgtAngle, dt);
                        waitsForAim = !isAimed(turret, tgtAngle);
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
                            turret.currentAngle = gotoAngle(
                                libTurretData.rotSpeed, turret, tgtAngle, dt);
                            switch (turret.fireMode)
                            {
                                case Turret::FireMode::AutoAngle:
                                    turret.isFiring = isAimed(turret, tgtAngle);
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
                        else if ((atDrone
                                  || turret.fireMode != Turret::FireMode::None)
                                 && turret.isFiring && !waitsForAim)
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

                            // One barrel after the other
                            const auto& barrels = libTurretData.barrelExits;
                            const vec2 barrel =
                                barrels[ballisticData.barrel % barrels.size()];
                            ballisticData.barrel = static_cast<uint8_t>(
                                (ballisticData.barrel + 1) % barrels.size());

                            vec2 exit;
                            float rot;
                            vec2 vel;
                            calcExitNDir(transform,
                                         turret,
                                         projectileData.exitSpeed,
                                         barrel,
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
                            (atDrone
                             || turret.fireMode != Turret::FireMode::None)
                            && turret.isFiring && !waitsForAim;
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


/** @return true if the beam is used for it */
static bool pushItem(PtrHandle* ptrHandle,
                     world::Sector* sector,
                     Collector& collector,
                     const Module& module,
                     const Transform& transform)
{
    auto& push = collector.push;
    if (push.quantity == 0)
    {
        return false;
    }
    auto* reg = sector->getRegistry()->getRegistry();
    const long now = ptrHandle->simTime;
    const auto release = [&]()
    {
        sector->beamPool.destroyObject(collector.beamHandle);
        collector.beamHandle = GenericHandle32::Invalid();
        collector.currTarget = GenericHandle32::Invalid();
    };
    const auto findLocal = [&](const EntityId& id) -> entt::entity
    {
        const auto slot = ptrHandle->registryMapping->getEntity(id);
        return slot && slot->sectorId == sector->getId()
                   ? slot->entity
                   : entt::entity(entt::null);
    };
    const auto parent = findLocal(module.parent);
    const auto target = findLocal(push.target);
    const auto* targetTr =
        target != entt::null ? reg->try_get<Transform>(target) : nullptr;
    const auto* targetHull =
        target != entt::null ? reg->try_get<Hull>(target) : nullptr;
    const auto* moduleItem = ptrHandle->modManager->getModuleLib().getItem(
        gobj::ModuleHandle(module.moduleHandle));
    const auto* data =
        moduleItem ? std::get_if<gobj::mdata::Collector>(&moduleItem->data)
                   : nullptr;
    const auto* beamData =
        data ? ptrHandle->modManager->getBeamLib().getItem(data->beam)
             : nullptr;
    auto* item = push.started ? sector->itemPool.getObject(collector.currTarget)
                              : nullptr;
    // Else it is the item of another ship, see sysCollector
    const bool isOwn = item && item->claim.grabbedBy == module.parent
                       && item->claim.isDeliveredTo(push.target, now);
    const bool possible = parent != entt::null && targetTr && targetHull
                          && targetHull->hp > 0.0f && beamData;
    const auto inRange = [&](const vec2& pos)
    { return glm::distance(pos, transform.pos) <= beamData->range; };
    if (!possible
        || (push.started && (!isOwn || !inRange(item->transform.pos))))
    {
        if (isOwn)
        {
            item->claim.endDelivery();
        }
        if (push.started)
        {
            release();  // delivered or lost
        }
        push = {};
        return true;
    }
    if (!push.started)
    {
        auto* storage = reg->try_get<Storage>(parent);
        const gobj::ItemHandle handle(push.item);
        const auto* itemData =
            ptrHandle->modManager->getItemLib().getItem(handle);
        const uint32_t quantity =
            storage && itemData && inRange(targetTr->pos)
                ? storage->removeItem(handle, *itemData, push.quantity)
                : 0;
        if (quantity == 0)
        {
            push = {};
            return true;
        }
        release();  // it may have pulled something
        opool::ItemClaim claim;
        claim.reserve(
            getFaction(*reg, parent), now, ptrHandle->itemReservation);
        claim.grab(module.parent, now);
        claim.deliver(push.target, now);
        collector.currTarget =
            sector
                ->spawnOpool<opool::Item>(
                    ptrHandle,
                    opool::Item{.transform = {transform.pos, transform.rot},
                                .item = handle,
                                .quantity = quantity,
                                .vel = vec2(0.0f),
                                .collExcept = module.parent,
                                .lifetimeMax = ptrHandle->itemLifetime,
                                .claim = claim})
                .toGenericHandle();
        collector.beamHandle =
            sector
                ->spawnOpool<opool::Beam>(ptrHandle,
                                          opool::Beam{.origin = transform,
                                                      .point2 = transform.pos,
                                                      .beam = data->beam})
                .toGenericHandle();
        push.quantity = quantity;
        push.started = true;
        return true;
    }
    item->claim.grab(module.parent, now);
    item->claim.deliver(push.target, now);
    const auto* body = reg->try_get<PhysicsBody>(target);
    const vec2 diff = targetTr->pos - item->transform.pos;
    item->vel = (body ? body->vel : vec2(0.0f))
                + diff / std::max(glm::length(diff), 1e-3f) * data->spd;
    if (auto* beam = sector->beamPool.getObject(collector.beamHandle))
    {
        beam->origin.pos = transform.pos;
        beam->point2 = item->transform.pos;
    }
    return true;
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
            if (!collector.en
                || pushItem(ptrHandle, sector, collector, module, transform))
            {
                return;
            }
            const auto* filter =
                getParentFilter(ptrHandle, sector, module.parent);
            if (collector.currTarget != GenericHandle32::Invalid())
            {
                auto* item = sector->itemPool.getObject(collector.currTarget);
                // Else it is the item of another ship: after a change of the
                // sector the handle belongs to the wrong pool
                if (item && item->claim.grabbedBy == module.parent
                    && (!filter
                        || (filter->beam
                            && filter->accepts(item->item.toGenericHandle())))
                    && hasStorageFor(
                        ptrHandle, sector, module.parent, item->item))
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
                    if (item && item->claim.grabbedBy == module.parent)
                    {
                        item->claim.grabbedUntil = 0;  // free for others
                    }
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
                if (filter && !filter->beam)
                {
                    return;
                }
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
                         filter,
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
                                    && (!filter
                                        || filter->accepts(
                                            item->item.toGenericHandle()))
                                    && item->claim.canCollect(
                                        module.parent, faction, now)
                                    && hasStorageFor(ptrHandle,
                                                     sector,
                                                     module.parent,
                                                     item->item))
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
