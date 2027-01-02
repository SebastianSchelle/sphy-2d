#ifndef SECTOR_HPP
#define SECTOR_HPP

#include "entt/entity/fwd.hpp"
#include "free-vector.hpp"
#include "world-def.hpp"
#include <fast-bodies.hpp>
#include <comp-phy.hpp>
#include <cstdint>
#include <ptr-handle.hpp>
#include <std-inc.hpp>
#ifdef CLIENT
#include <client-pool-obj.hpp>
#include <obj-pool-client.hpp>
#include <render-engine.hpp>
#endif
#include <aabb-tree.hpp>
#ifdef SERVER
#include "registry-mapping.hpp"
#include <obj-pool.hpp>
#include <pool-objects.hpp>
#include <sector-registry.hpp>
#include <task-system.hpp>
#endif

namespace world
{

typedef std::function<void(ecs::PtrHandle* ptrHandle)>
    SingleThreadedTaskFunction;

struct SectorMoveRequest
{
    ecs::EntityId entityId;
    uint32_t newSectorId;
};

#ifdef SERVER
enum class BpUserType : uint8_t
{
    Ecs,
    Item,
    Drone,
};
union BpUserDataUnion
{
    entt::entity ent;
    opool::ItemHandle itemHandle;
    opool::DroneHandle droneHandle;
};
struct BpUserData
{
    BpUserType type = BpUserType::Ecs;
    BpUserDataUnion data = {.ent = entt::null};
};

/** Expected collision if both objects keep their velocity */
struct CollPrediction
{
    entt::entity entity;  // predicting ship, in the registry of the sector
    ecs::EntityId self;
    ecs::EntityId other;
    float time;           // time until first contact [s]
    vec2 pos;             // center of the predicting ship at first contact
};
#endif

class Sector
{
  public:
    struct EntRef
    {
        ecs::EntityId entityId;
        entt::entity entity;
    };

    Sector();
    ~Sector();
    void init(def::SectorPos coord,
              float sectorSize,
              uint32_t id,
              Sector* neighbors[8],
              ecs::RegistryMapping* regMapping);
    vec2 getWorldPosSectorOffset(int32_t sectorOffsetX,
                                 int32_t sectorOffsetY) const;
#ifdef SERVER
    ecs::EntityId spawnObject(ecs::PtrHandle* ptrHandle,
                              const ecs::SpawnCallback& spwnClb);
    bool migrateObject(ecs::PtrHandle* ptrHandle, ecs::EntityId entityId);
    bool removeEntity(ecs::PtrHandle* ptrHandle, ecs::EntityId entityId);
    void markEntityForDestruction(ecs::PtrHandle* ptrHandle,
                                  ecs::EntityId entityId);
    void destroyMarkedEntities(ecs::PtrHandle* ptrHandle);
    void addSingleThreadedTask(SingleThreadedTaskFunction task);
    void executeSingleThreadedTasks(ecs::PtrHandle* ptrHandle);
    void addSectorMoveRequest(ecs::PtrHandle* ptrHandle,
                              const SectorMoveRequest& request);
    void forSectorMoveRequests(
        std::function<void(const SectorMoveRequest& request)> callback);
    void moveAabbProxy(int32_t proxyId, con::AABB& newAabb);
    void destroyBroadphaseProxy(ecs::Broadphase* broadphase);
    void destroyBroadphaseProxyId(int32_t proxyId);
    void visitBroadphaseNodes(
        const con::AABB& aabb,
        std::function<void(const con::AABB&, bool isLeaf)> callback) const;
    /** callback(const BpUserData&), may create, move and destroy objects */
    template <typename Callback>
    void queryBroadphase(const con::AABB& aabb, Callback&& callback) const
    {
        aabbTree.query(aabb, callback);
    }
    template <typename Callback>
    void queryBroadphasePoint(const vec2& point, Callback&& callback) const
    {
        aabbTree.queryPoint(point, callback);
    }
    void markPlayerSector(bool player);
    void update(float dt, ecs::PtrHandle* ptrHandle);
    bool saveSector(const std::string& savedir);
    template <class T>
    inline void foreachOpool(std::function<con::FreeVecForeachRet(
                          T&,
                          typename con::FreeVec<T>::Handle handle)> clb);

    // template <class T> T* getOpool(typename con::FreeVec<T>::Handle handle);
    void objectInitBroadphase(ecs::PtrHandle* ptrHandle, entt::entity entity);
    void itemInitBroadphase(ecs::PtrHandle* ptrHandle,
                            opool::ItemHandle handle,
                            opool::Item& item);
    void itemUpdateBroadphase(ecs::PtrHandle* ptrHandle,
                              opool::ItemHandle handle,
                              opool::Item& item);
    /** Creates, moves or removes the collider. Removed if it is destroyed */
    void updateDroneCollider(opool::DroneHandle handle,
                             opool::Drone& drone,
                             float radius,
                             bool active);
    ecs::SectorRegistry* getRegistry()
    {
        return &sectorRegistry;
    }
    ai::TaskSystem& getTaskSystem()
    {
        return taskSystem;
    }
    template <class T>
    inline typename con::FreeVec<T>::Handle spawnOpool(ecs::PtrHandle* ptrHandle,
                                                const T& item);
    // template <class T>
    // void removeOpool(typename con::FreeVec<T>::Handle handle);
    inline void addBroadphaseQueryEntity(entt::entity entity)
    {
        broadphaseQueryEntities.push_back(entity);
    }
    /**
     * Checks the entity in the next run of the collision detection, even if it
     * does not move on its own. Kept while the sector is inactive.
     */
    inline void addBroadphaseQueryNextTick(entt::entity entity)
    {
        broadphaseQueryNextTick.push_back(entity);
    }
    inline void applyBroadphaseQueryNextTick()
    {
        broadphaseQueryEntities.insert(broadphaseQueryEntities.end(),
                                       broadphaseQueryNextTick.begin(),
                                       broadphaseQueryNextTick.end());
        broadphaseQueryNextTick.clear();
    }
#endif
    float getWorldPosX() const
    {
        return worldPos.x;
    }
    float getWorldPosY() const
    {
        return worldPos.y;
    }
    glm::vec2 getWorldPos() const
    {
        return worldPos;
    }
    uint32_t getId() const
    {
        return id;
    }
    uint32_t getCoordX()
    {
        return coord.x;
    }
    uint32_t getCoordY()
    {
        return coord.y;
    }
    def::SectorPos getCoords()
    {
        return coord;
    }
    bool isActive()
    {
        return active;
    }
#ifdef CLIENT
    void drawDebug(gfx::RenderEngine& renderer, float zoom);
    void drawTacticalMap(gfx::RenderEngine& renderer,
                         const glm::vec4& viewRect,
                         float zoom);
    void drawStrategicMap(gfx::RenderEngine& renderer,
                          const glm::vec4& viewRect,
                          float zoom);
    void drawThirdPerson(gfx::RenderEngine& renderer,
                         const glm::vec4& viewRect,
                         float zoom);
#endif

    std::vector<std::pair<entt::entity, entt::entity>> broadphaseCollisions;
    std::vector<entt::entity> broadphaseQueryEntities;
    vector<ecs::ContactInfo> contactInfos;
    // Server time [us] when two entities were last in contact, see
    // resolveContacts
    unordered_map<uint64_t, long> lastContacts;
#ifdef CLIENT
    opool::OpoolClient<opool::ProjClient> projectiles;
    opool::OpoolClient<opool::BeamClient> beams;
    opool::OpoolClient<opool::ItemClient> items;
    opool::OpoolClient<opool::DroneClient> drones;
#endif
#ifdef SERVER
    opool::ObjectPool<opool::Projectile> projectilePool;
    opool::ObjectPool<opool::Item> itemPool;
    opool::ObjectPool<opool::Beam> beamPool;
    opool::ObjectPool<opool::Drone> dronePool;
    FastBodies fastBodies;
    vector<CollPrediction> collPredictions;
#endif

  private:
    def::SectorPos coord;
    float sectorSize;  // Sector size
    uint32_t id;       // Sector Id
    vec2 worldPos;
    Sector* neighbors[8];  // Neighboring Sectors (8 neighbors)
    bool dirty;            // Sector dirty flag
#ifdef SERVER
    ecs::SectorRegistry sectorRegistry;
    vector<ecs::EntityId> entitiesToDestroy;
    vector<SingleThreadedTaskFunction> singleThreadedTasks;
    vector<SectorMoveRequest> sectorMoveRequests;
    vector<entt::entity> broadphaseQueryNextTick;
    con::DynamicAABBTree<BpUserData> aabbTree;
    ai::TaskSystem taskSystem;
#endif
    bool active = false;
};

#ifdef SERVER

template <>
inline void Sector::foreachOpool<opool::Projectile>(
    std::function<con::FreeVecForeachRet(opool::Projectile&,
                                         opool::ProjectileHandle handle)> clb)
{
    projectilePool.foreach (clb);
}

template <>
inline void Sector::foreachOpool<opool::Item>(
    std::function<con::FreeVecForeachRet(opool::Item&,
                                         opool::ItemHandle handle)> clb)
{
    itemPool.foreach (clb);
}

template <>
inline void Sector::foreachOpool<opool::Beam>(
    std::function<con::FreeVecForeachRet(opool::Beam&,
                                         opool::BeamHandle handle)> clb)
{
    beamPool.foreach (clb);
}

template <>
inline void Sector::foreachOpool<opool::Drone>(
    std::function<con::FreeVecForeachRet(opool::Drone&,
                                         opool::DroneHandle handle)> clb)
{
    dronePool.foreach (clb);
}

// template <> opool::Item* Sector::getOpool<opool::Item>(opool::ItemHandle handle)
// {
//     return itemPool.getObject(handle);
// }

// template <>
// opool::Projectile*
// Sector::getOpool<opool::Projectile>(opool::ProjectileHandle handle)
// {
//     return projectilePool.getObject(handle);
// }

// template <> opool::Beam* Sector::getOpool<opool::Beam>(opool::BeamHandle handle)
// {
//     return beamPool.getObject(handle);
// }

// template <> void Sector::removeOpool<opool::Beam>(opool::BeamHandle handle)
// {
//     beamPool.destroyObject(handle);
// }

// template <> void Sector::removeOpool<opool::Item>(opool::ItemHandle handle)
// {
//     itemPool.destroyObject(handle);
// }

// template <>
// void Sector::removeOpool<opool::Projectile>(opool::ProjectileHandle handle)
// {
//     projectilePool.destroyObject(handle);
// }

template <>
inline opool::ItemHandle Sector::spawnOpool<opool::Item>(ecs::PtrHandle* ptrHandle,
                                                  const opool::Item& item)
{
    auto handle = itemPool.spawnObject(item);
    auto* i = itemPool.getObject(handle);
    if (i)
    {
        itemInitBroadphase(ptrHandle, handle, *i);
    }
    return handle;
}

template <>
inline opool::ProjectileHandle
Sector::spawnOpool<opool::Projectile>(ecs::PtrHandle* ptrHandle,
                                      const opool::Projectile& proj)
{
    return projectilePool.spawnObject(proj);
}

template <>
inline opool::DroneHandle
Sector::spawnOpool<opool::Drone>(ecs::PtrHandle* ptrHandle,
                                 const opool::Drone& drone)
{
    return dronePool.spawnObject(drone);
}

template <>
inline opool::BeamHandle Sector::spawnOpool<opool::Beam>(ecs::PtrHandle* ptrHandle,
                                                  const opool::Beam& beam)
{
    return beamPool.spawnObject(beam);
}

#endif

}  // namespace world

#endif