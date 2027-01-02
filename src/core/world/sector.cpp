#include "aabb-tree.hpp"
#include "comp-ai.hpp"
#include "comp-collavoid.hpp"
#include "comp-tag.hpp"
#include "entt/entity/fwd.hpp"
#include "free-vector.hpp"
#include "logging.hpp"
#include "std-inc.hpp"
#include "world-def.hpp"
#include <comp-ident.hpp>
#include <comp-phy.hpp>
#include <ptr-handle.hpp>
#include <sector.hpp>
#include <type_traits>
#include <variant>
#ifdef SERVER
#include "pool-objects.hpp"
#include <engine.hpp>
#endif

namespace world
{

Sector::Sector() {}

Sector::~Sector() {}

void Sector::init(def::SectorPos coord,
                  float sectorSize,
                  uint32_t id,
                  Sector* neighbors[8],
                  ecs::RegistryMapping* regMapping)
{
    this->coord = coord;
    this->sectorSize = sectorSize;
    worldPos = sectorSize * coord.toVec2();
    this->id = id;
    for (int i = 0; i < 8; i++)
    {
        this->neighbors[i] = neighbors[i];
    }
    dirty = true;
#ifdef SERVER
    sectorRegistry.init(regMapping, this);
    itemPool.setDestroyFunction(
        [this](opool::Item& item, opool::ItemHandle handle)
        {
            if (item.proxyId > ecs::Broadphase::INVALID_PROXY_ID)
            {
                destroyBroadphaseProxyId(item.proxyId);
            }
        });
    dronePool.setDestroyFunction(
        [this](opool::Drone& drone, opool::DroneHandle handle)
        { updateDroneCollider(handle, drone, 0.0f, false); });
#endif
}

vec2 Sector::getWorldPosSectorOffset(int32_t sectorOffsetX,
                                     int32_t sectorOffsetY) const
{
    return vec2((float)(coord.x - sectorOffsetX) * sectorSize,
                (float)(coord.y - sectorOffsetY) * sectorSize);
}

#ifdef SERVER

void Sector::moveAabbProxy(int32_t proxyId, con::AABB& newAabb)
{
    if (proxyId <= ecs::Broadphase::INVALID_PROXY_ID)
    {
        return;
    }
    aabbTree.moveProxy(proxyId, newAabb);
}

void Sector::visitBroadphaseNodes(
    const con::AABB& aabb,
    std::function<void(const con::AABB&, bool isLeaf)> callback) const
{
    aabbTree.visitNodes(aabb, callback);
}

void Sector::markPlayerSector(bool player)
{
    active = player;
}

bool Sector::removeEntity(ecs::PtrHandle* ptrHandle, ecs::EntityId entityId)
{
    /*
    if (!ptrHandle->ecs->validId(entityId))
    {
        // LG_W("Entity not valid: {}", entityId);
        return false;
    }
    auto reg = ptrHandle->registry;
    auto it = std::find_if(entityRefs.begin(),
                           entityRefs.end(),
                           [entityId](const EntRef& ref)
                           { return ref.entityId == entityId; });
    if (it == entityRefs.end())
    {
        LG_W("Entity not in sector: {}", entityId);
        return false;
    }
    entt::entity entity = it->entity;
    auto* broadphase = reg->try_get<ecs::Broadphase>(entity);
    if (broadphase)
    {
        destroyBroadphaseProxy(broadphase);
    }
    entityRefs.erase(it);
    */
    return true;
}

bool Sector::saveSector(const std::string& savedir)
{
    if (dirty)
    {
        std::string sectorSaveFld = savedir + "/save-data/world";
        std::string sectorFilePath = savedir + "/sector-" + std::to_string(id)
                                     + "." + GAME_NAME + ".sav";
    }
    return true;
}

void Sector::update(float dt, ecs::PtrHandle* ptrHandle)
{
    projectilePool.clearDestroyed();
    projectilePool.clearNew();
    beamPool.clearDestroyed();
    beamPool.clearNew();
    itemPool.clearDestroyed();
    itemPool.clearNew();
    dronePool.clearDestroyed();
    dronePool.clearNew();
    broadphaseQueryEntities.clear();
    ptrHandle->systems->runSystems(this, dt, ptrHandle);
    destroyMarkedEntities(ptrHandle);
}

ecs::EntityId Sector::spawnObject(ecs::PtrHandle* ptrHandle,
                                  const ecs::SpawnCallback& spwnClb)
{
    auto res = sectorRegistry.spawnObject(
        [this, ptrHandle, spwnClb](ecs::SpawnCallbackParams& clbParams)
        {
            clbParams.reg.emplace_or_replace<ecs::SectorId>(
                clbParams.entity,
                ecs::SectorId{id, coord});
            if (!spwnClb || !spwnClb(clbParams))
            {
                return false;
            }
            // objectInitBroadphase(ptrHandle, clbParams.entity);
            return true;
        });
    return res;
}

bool Sector::migrateObject(ecs::PtrHandle* ptrHandle, ecs::EntityId entityId)
{
    auto regMap = ptrHandle->registryMapping;
    auto newReg = sectorRegistry.getRegistry();

    auto slot = regMap->getEntity(entityId);
    if (!slot)
    {
        LG_W(
            "Could not migrate {} to sector. EntityId does not exist in the "
            "registry mapping.",
            entityId);
        return false;
    }
    auto lastSector = ptrHandle->world->getSector(slot->sectorId);
    if (!lastSector)
    {
        LG_W("Entities last sector does not seem to exist");
        return false;
    }
    auto oldReg = lastSector->getRegistry()->getRegistry();

    // destroy old broadphase proxy
    auto* broadphase = oldReg->try_get<ecs::Broadphase>(slot->entity);
    if (broadphase)
    {
        lastSector->destroyBroadphaseProxy(broadphase);
    }

    // Move task stack
    auto* ai = oldReg->try_get<ecs::Ai>(slot->entity);
    if (ai)
    {
        ai->stackHandle = lastSector->getTaskSystem()
                              .moveTaskStackTo(ai->stackHandle, taskSystem)
                              .toGenericHandle();
    }

    // Clear flags
    auto* flags = oldReg->try_get<ecs::Flags>(slot->entity);
    if (flags)
    {
        flags->removeFlag(ecs::Flags::Moved);
    }

    bool res = sectorRegistry.migrateEntity(
        ptrHandle, entityId, slot, lastSector->getRegistry());

    auto newSlot = regMap->getEntity(entityId);
    if (!newSlot)
    {
        LG_W("Could not get new migrated slot");
        return false;
    }
    objectInitBroadphase(ptrHandle, newSlot->entity);

    // Predictions stayed in the old sector, calculate them again immediately
    if (auto* collAvoid = newReg->try_get<ecs::CollAvoid>(newSlot->entity))
    {
        collAvoid->nextRunFrame = 0;
    }

    return res;
}

void Sector::objectInitBroadphase(ecs::PtrHandle* ptrHandle,
                                  entt::entity entity)
{
    auto reg = sectorRegistry.getRegistry();
    auto* transform = reg->try_get<ecs::Transform>(entity);
    auto* collider = reg->try_get<ecs::Collider>(entity);
    auto* broadphase = reg->try_get<ecs::Broadphase>(entity);
    if (collider && broadphase)
    {
        auto* transformCache = reg->try_get<ecs::TransformCache>(entity);
        float c = cosf(transform->rot);
        float s = sinf(transform->rot);
        if (transformCache)
        {
            transformCache->c = c;
            transformCache->s = s;
        }
        con::AABB aabb = ecs::calculateAABB(
            *transform, {c, s}, *collider, ptrHandle->colliderLib);
        if (broadphase->proxyId <= ecs::Broadphase::INVALID_PROXY_ID)
        {
            broadphase->proxyId =
                aabbTree.createProxy(aabb, BpUserData{BpUserType::Ecs, entity});
        }
        moveAabbProxy(broadphase->proxyId, aabb);
        broadphase->fatAABB = aabb;
        // Could overlap with others at this position without moving
        addBroadphaseQueryNextTick(entity);
    }
}

void Sector::itemInitBroadphase(ecs::PtrHandle* ptrHandle,
                                opool::ItemHandle handle,
                                opool::Item& item)
{
    auto reg = sectorRegistry.getRegistry();
    const vec2 pos = item.transform.pos;
    con::AABB aabb{
        .lower = pos - opool::Item::HalfSize,
        .upper = pos + opool::Item::HalfSize,
    };
    if (item.proxyId <= ecs::Broadphase::INVALID_PROXY_ID)
    {
        item.proxyId = aabbTree.createProxy(
            aabb,
            BpUserData{.type = BpUserType::Item,
                       .data = BpUserDataUnion{.itemHandle = handle}});
    }
}

void Sector::itemUpdateBroadphase(ecs::PtrHandle* ptrHandle,
                                  opool::ItemHandle handle,
                                  opool::Item& item)
{
    if (item.proxyId > ecs::Broadphase::INVALID_PROXY_ID)
    {
        const vec2 pos = item.transform.pos;
        con::AABB newAabb{
            .lower = pos - opool::Item::HalfSize,
            .upper = pos + opool::Item::HalfSize,
        };
        moveAabbProxy(item.proxyId, newAabb);
    }
}

void Sector::updateDroneCollider(opool::DroneHandle handle,
                                 opool::Drone& drone,
                                 float radius,
                                 bool active)
{
    if (!active)
    {
        if (drone.hasCollider())
        {
            destroyBroadphaseProxyId(drone.proxyId);
            drone.proxyId = opool::Drone::INVALID_PROXY_ID;
        }
        return;
    }
    con::AABB aabb{.lower = drone.transform.pos - vec2(radius),
                   .upper = drone.transform.pos + vec2(radius)};
    if (drone.hasCollider())
    {
        moveAabbProxy(drone.proxyId, aabb);
        return;
    }
    drone.proxyId = aabbTree.createProxy(
        aabb,
        BpUserData{.type = BpUserType::Drone,
                   .data = BpUserDataUnion{.droneHandle = handle}});
}

void Sector::destroyBroadphaseProxy(ecs::Broadphase* broadphase)
{
    if (!broadphase)
    {
        LG_W("broadphase is null");
        return;
    }
    destroyBroadphaseProxyId(broadphase->proxyId);
    broadphase->proxyId = ecs::Broadphase::INVALID_PROXY_ID;
}

void Sector::destroyBroadphaseProxyId(int32_t id)
{
    aabbTree.destroyProxy(id);
}

void Sector::markEntityForDestruction(ecs::PtrHandle* ptrHandle,
                                      ecs::EntityId entityId)
{
    auto reg = sectorRegistry.getRegistry();
    auto slot = ptrHandle->registryMapping->getEntity(entityId);
    if (!slot || slot->sectorId != id)
    {
        return;
    }
    auto& flags = reg->get<ecs::Flags>(slot->entity);
    if (flags.hasFlag(ecs::Flags::Flag::Destroyed))
    {
        return;
    }
    if (flags.hasFlag(ecs::Flags::Flag::Moved))
    {
        sectorMoveRequests.erase(
            std::remove_if(sectorMoveRequests.begin(),
                           sectorMoveRequests.end(),
                           [=](const SectorMoveRequest& request)
                           { return request.entityId == entityId; }),
            sectorMoveRequests.end());
    }
    flags.setFlag(ecs::Flags::Flag::Destroyed);
    entitiesToDestroy.push_back(entityId);
}

void Sector::destroyMarkedEntities(ecs::PtrHandle* ptrHandle)
{
    for (const auto& entityId : entitiesToDestroy)
    {
        if (!sectorRegistry.destroyObject(ptrHandle, entityId))
        {
            LG_W("Could not destroy entityId {}", entityId.toGenericHandle32());
            continue;
        }
        ptrHandle->engine->broadcastEntityDestructionToClients(entityId);
    }
    entitiesToDestroy.clear();
}

void Sector::addSingleThreadedTask(SingleThreadedTaskFunction task)
{
    singleThreadedTasks.push_back(task);
}

void Sector::executeSingleThreadedTasks(ecs::PtrHandle* ptrHandle)
{
    for (const auto& task : singleThreadedTasks)
    {
        task(ptrHandle);
    }
    singleThreadedTasks.clear();
}

void Sector::addSectorMoveRequest(ecs::PtrHandle* ptrHandle,
                                  const SectorMoveRequest& request)
{
    auto reg = sectorRegistry.getRegistry();
    auto slot = ptrHandle->registryMapping->getEntity(request.entityId);
    if (!slot)
    {
        return;
    }
    auto& flags = reg->get<ecs::Flags>(slot->entity);
    if (flags.hasFlag((ecs::Flags::Flag)(ecs::Flags::Flag::Destroyed
                                         | ecs::Flags::Flag::Moved)))
    {
        return;
    }
    flags.setFlag(ecs::Flags::Flag::Moved);
    sectorMoveRequests.push_back(request);
}

void Sector::forSectorMoveRequests(
    std::function<void(const SectorMoveRequest& request)> callback)
{
    for (const auto& request : sectorMoveRequests)
    {
        callback(request);
    }
    sectorMoveRequests.clear();
}

#endif

#ifdef CLIENT
void Sector::drawDebug(gfx::RenderEngine& renderer, float zoom)
{
    int32_t sectorOffsetX = renderer.getSectorOffsetX();
    int32_t sectorOffsetY = renderer.getSectorOffsetY();
    glm::vec2 pos = getWorldPosSectorOffset(sectorOffsetX, sectorOffsetY);
    renderer.drawShapeRectangle(
        pos, glm::vec2(sectorSize, sectorSize), 0x10aaaa00, 1.0f / zoom);
}

void Sector::drawTacticalMap(gfx::RenderEngine& renderer,
                             const glm::vec4& viewRect,
                             float zoom)
{
}

void Sector::drawStrategicMap(gfx::RenderEngine& renderer,
                              const glm::vec4& viewRect,
                              float zoom)
{
    int32_t sectorOffsetX = renderer.getSectorOffsetX();
    int32_t sectorOffsetY = renderer.getSectorOffsetY();
    glm::vec2 pos = getWorldPosSectorOffset(sectorOffsetX, sectorOffsetY);
    renderer.drawShapeRectangle(
        pos, glm::vec2(sectorSize, sectorSize), 0x10aaaa00, 1.0f / zoom);
}

void Sector::drawThirdPerson(gfx::RenderEngine& renderer,
                             const glm::vec4& viewRect,
                             float zoom)
{
}

#endif

}  // namespace world