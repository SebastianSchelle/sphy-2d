#include "aabb-tree.hpp"
#include "comp-collavoid.hpp"
#include "comp-ident.hpp"
#include "comp-phy.hpp"
#include "config-manager.hpp"
#include "ptr-handle.hpp"
#include "sector.hpp"
#include <sys-collavoid.hpp>
#include <world.hpp>

#define CFG_PATH_BP "engine", "physics", "avoidance", "broadphase"

namespace ecs
{

static SweepParams sweepParams;
static uint32_t frameskip;

void initCollAvoid(const cfg::ConfigManager& config)
{
    sweepParams = {
        .cone = CFG_FLOAT(config, 50.0f, CFG_PATH_BP, "swp-cone"),
        .overlap = CFG_FLOAT(config, 1.0f, CFG_PATH_BP, "swp-overlap"),
        .minStep = CFG_FLOAT(config, 0.1f, CFG_PATH_BP, "swp-t0"),
        .timeHorizon = CFG_FLOAT(config, 5.0f, CFG_PATH_BP, "swp-time-horizon"),
    };
    frameskip = std::max(1.0f, CFG_FLOAT(config, 1.0f, CFG_PATH_BP, "frameskip"));
}

const SweepParams& getSweepParams()
{
    return sweepParams;
}

/**
 * nextRunFrame is part of the savegame, but frames are counted from 0 again
 * after loading. Values too far in the future are leftovers from that.
 */
static bool isDue(const CollAvoid& collAvoid, uint32_t frame)
{
    return frame >= collAvoid.nextRunFrame
           || collAvoid.nextRunFrame > frame + frameskip;
}

bool canCollide(const entt::registry& reg,
                entt::entity a,
                entt::entity b,
                const PtrHandle* ptrHandle)
{
    const auto* collA = reg.try_get<Collider>(a);
    const auto* collB = reg.try_get<Collider>(b);
    return !collA || !collB
           || ptrHandle->collisionLayerMat
                  ->getInteraction(collA->colliderType, collB->colliderType)
                  .enabled;
}

struct Candidate
{
    EntityId id;
    con::AABB aabb;
    vec2 vel;
};

/**
 * Only looks at objects in the same sector. Ships close to a border do not see
 * the other side, this keeps the sector updates independent of each other.
 */
static uint32_t predict(world::Sector* sector,
                        entt::entity entity,
                        const EntityId entityId,
                        const con::AABB& aabb,
                        const vec2& vel,
                        const PtrHandle* ptrHandle)
{
    static thread_local vector<Candidate> candidates;
    candidates.clear();
    const SweepBoxes sweep = calculateSweep(aabb, vel, sweepParams);
    auto* reg = sector->getRegistry()->getRegistry();
    for (int i = 0; i < sweep.count; ++i)
    {
        sector->queryBroadphase(
            sweep.boxes[i],
            [reg, entityId, entity, ptrHandle](const world::BpUserData& data)
            {
                if (data.type != world::BpUserType::Ecs)
                {
                    return;
                }
                const auto ent = data.data.ent;
                const auto* id = reg->try_get<EntityId>(ent);
                const auto* bp = reg->try_get<Broadphase>(ent);
                if (!id || !bp || *id == entityId
                    || !canCollide(*reg, entity, ent, ptrHandle))
                {
                    return;
                }
                const auto* phy = reg->try_get<PhysicsBody>(ent);
                candidates.push_back({.id = *id,
                                      .aabb = bp->fatAABB,
                                      .vel = phy ? phy->vel : vec2(0.0f)});
            });
    }
    // The sweep only covers others up to cone speed, test faster ones directly
    for (const auto& fast : sector->fastBodies)
    {
        if (fast.id != entityId)
        {
            candidates.push_back(
                {.id = fast.id, .aabb = fast.aabb, .vel = fast.vel});
        }
    }

    std::sort(candidates.begin(),
              candidates.end(),
              [](const Candidate& a, const Candidate& b)
              { return a.id.index < b.id.index; });
    EntityId last = EntityId::Invalid();
    bool first = true;
    uint32_t num = 0;
    for (const auto& cand : candidates)
    {
        if (!first && cand.id == last)
        {
            continue;
        }
        first = false;
        last = cand.id;
        const auto t = con::AABB::timeToOverlap(
            aabb, cand.aabb, cand.vel - vel, sweepParams.timeHorizon);
        if (t)
        {
            ++num;
            sector->collPredictions.push_back(
                {.entity = entity,
                 .self = entityId,
                 .other = cand.id,
                 .time = *t,
                 .pos = aabb.center() + vel * *t});
        }
    }
    return num;
}

void sysCollAvoidImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    const uint32_t frame = ptrHandle->frameCnt;

    // Predictions stay valid until the ship is calculated again
    std::erase_if(sector->collPredictions,
                  [reg, frame](const world::CollPrediction& pred)
                  {
                      if (!reg->valid(pred.entity))
                      {
                          return true;
                      }
                      auto* collAvoid = reg->try_get<CollAvoid>(pred.entity);
                      return !collAvoid || !collAvoid->active
                             || isDue(*collAvoid, frame);
                  });

    reg->view<EntityId, CollAvoid, PhysicsBody, Broadphase>().each(
        [sector, frame, ptrHandle](auto entity,
                                   const EntityId& entityId,
                                   CollAvoid& collAvoid,
                                   const PhysicsBody& phy,
                                   const Broadphase& bp)
        {
            if (!collAvoid.active || !isDue(collAvoid, frame)
                || bp.proxyId <= Broadphase::INVALID_PROXY_ID)
            {
                return;
            }
            collAvoid.numPredictions = predict(
                sector, entity, entityId, bp.fatAABB, phy.vel, ptrHandle);
            collAvoid.lastRunFrame = frame;
            // Distribute first runs, otherwise all ships run in the same frame
            const uint32_t stagger =
                collAvoid.nextRunFrame == 0 ? entityId.index % frameskip : 0;
            collAvoid.nextRunFrame = frame + frameskip - stagger;
        });
}

}  // namespace ecs
