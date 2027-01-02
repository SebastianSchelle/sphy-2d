#ifndef COMP_PHY_HPP
#define COMP_PHY_HPP

#include "comp-combat.hpp"
#include "comp-ident.hpp"
#include <aabb-tree.hpp>
#include <algorithm>
#include <cmath>
#include <entt/entt.hpp>
#include <lib-collider.hpp>
#include <magic_enum/magic_enum.hpp>
#include <optional>
#include <ptr-handle.hpp>
#include <std-inc.hpp>
#include <world-def.hpp>
#include <yaml-cpp/yaml.h>

namespace mod
{
class ResourceMap;
}

namespace ecs
{
struct PtrHandle;

struct Transform
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "transform";

    static const Transform ZERO()
    {
        return {vec2(0.0f, 0.0f), 0.0f};
    };

    vec2 pos;
    float rot;

    static void fromYaml(entt::registry& registry,
                         entt::entity entity,
                         const YAML::Node& node,
                         mod::ResourceMap& resourceMap)
    {
        Transform transform;
        TRY_YAML_DICT(transform.pos, node["pos"], vec2(0.0f, 0.0f));
        float rot;
        TRY_YAML_DICT(rot, node["rot"], 0.0f);
        transform.rot = smath::degToRad(rot);
        registry.emplace<Transform>(entity, transform);
    }
};

#define SER_TRANSFORM                                                          \
    SOBJ(o.pos);                                                               \
    S4b(o.rot);

EXT_SER(Transform, SER_TRANSFORM)
EXT_DES(Transform, SER_TRANSFORM)

struct TransformCache
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "transform-cache";

    float c = 1.0f;
    float s = 0.0f;

    static void fromYaml(entt::registry& registry,
                         entt::entity entity,
                         const YAML::Node& node,
                         mod::ResourceMap& resourceMap)
    {
        TransformCache transformCache;
        TRY_YAML_DICT(transformCache.c, node["c"], 0.0f);
        TRY_YAML_DICT(transformCache.s, node["s"], 0.0f);
        registry.emplace<TransformCache>(entity, transformCache);
    }
};

#define SER_TRANSFORM_CACHE                                                    \
    S4b(o.c);                                                                  \
    S4b(o.s);
EXT_SER(TransformCache, SER_TRANSFORM_CACHE)
EXT_DES(TransformCache, SER_TRANSFORM_CACHE)

// Uses vec2 (glm) for components; same role as a hypothetical Vec2 type.
struct Contact
{
    vec2 normal{};        // unit, direction from collider A → collider B
    float penetration{};  // positive overlap along normal (same units as verts)
    sat2d::ContactPoints contact{};  // where the surfaces touch
};

struct ContactInfo
{
    Contact contact;
    entt::entity ent1;
    entt::entity ent2;
    float restitution;
};

/** Spawn position / velocity from a contact, ejecting off `surfaceEnt`. */
struct ContactEjectSpawn
{
    vec2 pos;
    vec2 vel;
    std::optional<float> rot;
};

enum class CollisionLayer : uint8_t
{
    All,
    Projectile,
    Missile,
    Laser,
    Ship,
    Station,
    Drone,
    Asteroid,
    Item,
    NumColliderTypes,
};

class CollisionLayerMat
{
  public:
    struct Interaction
    {
        uint8_t enabled : 1 = 1;
    };
    void setInteraction(CollisionLayer layer1,
                        CollisionLayer layer2,
                        Interaction interaction);
    const Interaction& getInteraction(CollisionLayer layer1,
                                      CollisionLayer layer2) const;

  private:
    Interaction
        interactions[static_cast<size_t>(CollisionLayer::NumColliderTypes)]
                    [static_cast<size_t>(CollisionLayer::NumColliderTypes)];
};

struct Collider
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "collider";

    GenericHandle colliderHandle;
    EntityId exceptEntity;
    CollisionLayer colliderType;

    const gobj::Collider*
    getColliderDef(con::ItemLib<gobj::Collider>* colliderLib) const
    {
        if (!colliderLib)
        {
            return nullptr;
        }
        return colliderLib->getItem(gobj::ColliderHandle(colliderHandle));
    }

    const std::vector<vec2>*
    getVertices(con::ItemLib<gobj::Collider>* colliderLib) const
    {
        return getVertices(getColliderDef(colliderLib));
    }

    float getRestitution(con::ItemLib<gobj::Collider>* colliderLib) const
    {
        return getRestitution(getColliderDef(colliderLib));
    }

    const std::vector<vec2>*
    getVertices(const gobj::Collider* colliderDef) const
    {
        if (colliderDef)
        {
            return &colliderDef->vertices;
        }
        return nullptr;
    }

    float getRestitution(const gobj::Collider* colliderDef) const
    {
        if (colliderDef)
        {
            return colliderDef->restitution;
        }
        return 0.5f;
    }

    // worldPoint and tr.pos are in the same space (e.g. sector-local when
    // sector matches). c,s must match TransformCache / cos(rot),sin(rot) used
    // by collideCollidersWorld.
    bool isPointInsideWorld(
        const vec2& worldPoint,
        const Transform& tr,
        float c,
        float s,
        con::ItemLib<gobj::Collider>* colliderLib = nullptr) const
    {
        const auto* def = getColliderDef(colliderLib);
        if (!def)
        {
            return false;
        }
        const float dx = worldPoint.x - tr.pos.x;
        const float dy = worldPoint.y - tr.pos.y;
        const vec2 local(c * dx + s * dy, -s * dx + c * dy);
        return sat2d::pointInParts(local, def->vertices, def->parts);
    }

    bool isPointInsideWorld(
        const vec2& worldPoint,
        const Transform& tr,
        const TransformCache& tc,
        con::ItemLib<gobj::Collider>* colliderLib = nullptr) const
    {
        return isPointInsideWorld(worldPoint, tr, tc.c, tc.s, colliderLib);
    }
};

// World-space SAT + contact: same rotation/translation as calculateAABB.
inline std::optional<Contact> collideCollidersWorld(const Collider& c1,
                                                    const gobj::Collider* c1Def,
                                                    const Transform& t1,
                                                    const TransformCache& tc1,
                                                    const Collider& c2,
                                                    const gobj::Collider* c2Def,
                                                    const Transform& t2,
                                                    const TransformCache& tc2);
inline std::optional<Contact>
collideCollidersWorld(const Collider& c1,
                      const Transform& t1,
                      const TransformCache& tc1,
                      const Collider& c2,
                      const Transform& t2,
                      const TransformCache& tc2,
                      con::ItemLib<gobj::Collider>* colliderLib = nullptr)
{
    return collideCollidersWorld(c1,
                                 c1.getColliderDef(colliderLib),
                                 t1,
                                 tc1,
                                 c2,
                                 c2.getColliderDef(colliderLib),
                                 t2,
                                 tc2);
}

inline std::optional<Contact> collideCollidersWorld(const Collider& c1,
                                                    const gobj::Collider* c1Def,
                                                    const Transform& t1,
                                                    const TransformCache& tc1,
                                                    const Collider& c2,
                                                    const gobj::Collider* c2Def,
                                                    const Transform& t2,
                                                    const TransformCache& tc2)
{
    if (!c1Def || !c2Def)
    {
        return std::nullopt;
    }
    thread_local std::vector<vec2> w1;
    thread_local std::vector<vec2> w2;
    sat2d::translateVertices(c1Def->vertices, w1, t1.pos, tc1.c, tc1.s);
    sat2d::translateVertices(c2Def->vertices, w2, t2.pos, tc2.c, tc2.s);
    vec2 n;
    float pen;
    if (!sat2d::convexConvexMTV(w1, w2, n, pen))
    {
        return std::nullopt;
    }
    if (c1Def->parts.size() == 1 && c2Def->parts.size() == 1)
    {
        return Contact{.normal = n,
                       .penetration = pen,
                       .contact = sat2d::convexContactPoints(w1, w2, n)};
    }
    // The deepest contact of all parts. At the seam between two parts, this is
    // the one which pushes outwards and not along the surface
    std::optional<Contact> deepest;
    for (const auto& part1 : c1Def->parts)
    {
        sat2d::translateVertices(part1, w1, t1.pos, tc1.c, tc1.s);
        for (const auto& part2 : c2Def->parts)
        {
            sat2d::translateVertices(part2, w2, t2.pos, tc2.c, tc2.s);
            if (sat2d::convexConvexMTV(w1, w2, n, pen)
                && (!deepest || pen > deepest->penetration))
            {
                deepest =
                    Contact{.normal = n,
                            .penetration = pen,
                            .contact = sat2d::convexContactPoints(w1, w2, n)};
            }
        }
    }
    return deepest;
}

#define SER_COLLIDER                                                           \
    SOBJ(o.colliderHandle);                                                    \
    S1b(o.colliderType);                                                       \
    SOBJ(o.exceptEntity);
EXT_SER(Collider, SER_COLLIDER)
EXT_DES(Collider, SER_COLLIDER)

struct Broadphase
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "broadphase";
    static constexpr int32_t INVALID_PROXY_ID = -1;

    int32_t proxyId = INVALID_PROXY_ID;
    con::AABB fatAABB;

    static void fromYaml(entt::registry& registry,
                         entt::entity entity,
                         const YAML::Node& node,
                         mod::ResourceMap& resourceMap)
    {
        Broadphase broadphase;
        registry.emplace<Broadphase>(entity, broadphase);
    }
};

#define SER_BROADPHASE                                                         \
    S4b(o.proxyId);                                                            \
    SOBJ(o.fatAABB);
EXT_SER(Broadphase, SER_BROADPHASE)
EXT_DES(Broadphase, SER_BROADPHASE)

inline con::AABB calculateAABB(const Transform& transform,
                               const TransformCache& transformCache,
                               const gobj::Collider* colliderDef);
inline con::AABB
calculateAABB(const Transform& transform,
              const TransformCache& transformCache,
              const ecs::Collider& collider,
              con::ItemLib<gobj::Collider>* colliderLib = nullptr)
{
    return calculateAABB(transform,
                         transformCache,
                         collider.getColliderDef(colliderLib));
}

inline con::AABB calculateAABB(const Transform& transform,
                               const TransformCache& transformCache,
                               const gobj::Collider* colliderDef)
{
    if (!colliderDef || colliderDef->vertices.empty())
    {
        return {.lower = transform.pos, .upper = transform.pos};
    }
    con::AABB aabb =
        con::AABB{vec2{1.0e10f, 1.0e10f}, vec2{-1.0e10f, -1.0e10f}};
    const auto& verts = colliderDef->vertices;
    for (const auto& vert : verts)
    {
        float x = transformCache.c * vert.x - transformCache.s * vert.y
                  + transform.pos.x;
        float y = transformCache.s * vert.x + transformCache.c * vert.y
                  + transform.pos.y;
        aabb.lower = con::minVec(aabb.lower, vec2{x, y});
        aabb.upper = con::maxVec(aabb.upper, vec2{x, y});
    }
    return aabb;
}

struct TransformNet
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "trans-net";

    TransformNet(Transform transform)
    {
        this->transform = transform;
    }
    Transform transform;
    static void fromYaml(entt::registry& registry,
                         entt::entity entity,
                         const YAML::Node& node,
                         mod::ResourceMap& resourceMap)
    {
        Transform transform;
        transform.pos = node["pos"].as<vec2>();
        transform.rot = node["rot"].as<float>();
        TransformNet transformNet(transform);
        registry.emplace<TransformNet>(entity, transformNet);
    }
};

#define SER_TRANSFORM_NET SOBJ(o.transform);
EXT_SER(TransformNet, SER_TRANSFORM_NET)
EXT_DES(TransformNet, SER_TRANSFORM_NET)

struct PhysicsBody
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "physics-body";

    float mass = 1.0f;        // kg
    vec2 vel = {0.0f, 0.0f};  // m/s
    vec2 acc = {0.0f, 0.0f};  // m/s^2
    float inertia = 1.0f;     // kg*m^2
    float rotVel = 0.0f;      // rad/s
    float rotAcc = 0.0f;      // rad/s^2
    float naturalRotation = 0.0f;

    void applyForce(vec2 force)
    {
        acc += force / mass;
    }
    void applyTorque(float torque)
    {
        rotAcc += torque / inertia;
    }
    static void fromYaml(entt::registry& registry,
                         entt::entity entity,
                         const YAML::Node& node,
                         mod::ResourceMap& resourceMap)
    {
        PhysicsBody physicsBody;
        TRY_YAML_DICT(physicsBody.mass, node["mass"], 1.0f);
        TRY_YAML_DICT(physicsBody.inertia, node["inertia"], 1.0f);
        TRY_YAML_DICT(physicsBody.vel, node["vel"], vec2(0.0f, 0.0f));
        TRY_YAML_DICT(physicsBody.rotVel, node["rotVel"], 0.0f);
        TRY_YAML_DICT(physicsBody.rotAcc, node["rotAcc"], 0.0f);
        TRY_YAML_DICT(physicsBody.acc, node["acc"], vec2(0.0f, 0.0f));
        TRY_YAML_DICT(
            physicsBody.naturalRotation, node["naturalRotation"], 0.0f);
        if (physicsBody.inertia <= 1e-8f)
        {
            physicsBody.inertia = 1.0f;
        }
        if (physicsBody.mass <= 1e-8f)
        {
            physicsBody.mass = 1.0f;
        }
        registry.emplace<PhysicsBody>(entity, physicsBody);
    }
};

#define SER_PHYSICS_BODY                                                       \
    S4b(o.mass);                                                               \
    S4b(o.inertia);                                                            \
    SOBJ(o.vel);                                                               \
    S4b(o.rotVel);                                                             \
    S4b(o.rotAcc);                                                             \
    SOBJ(o.acc);                                                               \
    S4b(o.naturalRotation);
EXT_SER(PhysicsBody, SER_PHYSICS_BODY)
EXT_DES(PhysicsBody, SER_PHYSICS_BODY)

/// Scale local thrust uniformly so |x|<=maneuverMax, |y|<=mainMax; preserves
/// direction (per-axis clamp does not). Hot path: already inside box (no div).
inline void
clampThrustLocalToActuatorBox(vec2& local, float maneuverMax, float mainMax)
{
    constexpr float eps = 1e-8f;
    const float tx = local.x;
    const float ty = local.y;
    const float ax = std::fabsf(tx);
    const float ay = std::fabsf(ty);
    if (ax < eps && ay < eps)
    {
        local = vec2(0.0f);
        return;
    }
    if (ax <= maneuverMax && ay <= mainMax)
    {
        return;
    }
    float s = 1.0f;
    if (ax > eps)
    {
        s = std::fminf(s, maneuverMax / ax);
    }
    if (ay > eps)
    {
        s = std::fminf(s, mainMax / ay);
    }
    local.x = tx * s;
    local.y = ty * s;
}

struct PhyThrust
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "phy-thrust";

    glm::vec2 thrustGlobal;
    glm::vec2 thrustLocal;
    float torque;
    float maxTorque;
    float maxRotVel;
    float thrustMainMax;
    float thrustManeuverMax;
    float maxSpd;
    // Local thrust of the last tick, sent to the clients. Without the part
    // which has no effect anymore, because the ship has its highest speed. The
    // other values are already reset at this time.
    glm::vec2 thrustApplied = {0.0f, 0.0f};
    // Already taken from the storage, see fuel.hpp. Only known by the server
    float fuelReserve = 0.0f;

    void setThrustLocal(vec2 th, Transform& tr)
    {
        const float s = std::sin(tr.rot);
        const float c = std::cos(tr.rot);
        setThrustLocal(th, s, c);
    }

    void setThrustLocal(vec2 th, float s, float c)
    {
        thrustLocal = th;
        clampThrustLocalToActuatorBox(
            thrustLocal, thrustManeuverMax, thrustMainMax);
        if (!std::isfinite(thrustLocal.y) || !std::isfinite(thrustLocal.x)
            || fabsf(thrustLocal.x) > thrustManeuverMax * 1.5f
            || fabsf(thrustLocal.y) > thrustMainMax * 1.5f)
        {
            LG_W("thrustLocal is invalid: {}", thrustLocal);
            exit(1);
        }
        thrustGlobal = smath::rotateVec2(thrustLocal, s, c);
    }

    void setThrustLocalMain(float th, float s, float c)
    {
        thrustLocal.y = th;
        clampThrustLocalToActuatorBox(
            thrustLocal, thrustManeuverMax, thrustMainMax);
        if (!std::isfinite(thrustLocal.y) || !std::isfinite(thrustLocal.x)
            || fabsf(thrustLocal.x) > thrustManeuverMax * 1.5f
            || fabsf(thrustLocal.y) > thrustMainMax * 1.5f)
        {
            LG_W("thrustLocal is invalid: {}", thrustLocal);
            exit(1);
        }
        thrustGlobal = smath::rotateVec2(thrustLocal, s, c);
    }

    void setThrustLocalManeuver(float th, float s, float c)
    {
        thrustLocal.x = th;
        clampThrustLocalToActuatorBox(
            thrustLocal, thrustManeuverMax, thrustMainMax);
        if (!std::isfinite(thrustLocal.y) || !std::isfinite(thrustLocal.x)
            || fabsf(thrustLocal.x) > thrustManeuverMax * 1.5f
            || fabsf(thrustLocal.y) > thrustMainMax * 1.5f)
        {
            LG_W("thrustLocal is invalid: {}", thrustLocal);
            exit(1);
        }
        thrustGlobal = smath::rotateVec2(thrustLocal, s, c);
    }

    void setThrustNone()
    {
        thrustGlobal = vec2(0.0f);
        thrustLocal = vec2(0.0f);
        torque = 0.0f;
    }

    void setTorque(float trq)
    {
        trq = std::clamp(trq, -maxTorque, maxTorque);
        torque = trq;
    }
    void setTorqueNorm(float trq)
    {
        trq = std::clamp(trq, -1.0f, 1.0f);
        torque = trq * maxTorque;
    }

    static void fromYaml(entt::registry& registry,
                         entt::entity entity,
                         const YAML::Node& node,
                         mod::ResourceMap& resourceMap)
    {
        PhyThrust phyThrust;
        TRY_YAML_DICT(phyThrust.thrustGlobal,
                      node["thrustGlobal"],
                      glm::vec2(0.0f, 0.0f));
        TRY_YAML_DICT(
            phyThrust.thrustLocal, node["thrustLocal"], glm::vec2(0.0f, 0.0f));
        TRY_YAML_DICT(phyThrust.torque, node["torque"], 0.0f);
        TRY_YAML_DICT(phyThrust.maxTorque, node["maxTorque"], 0.0f);
        TRY_YAML_DICT(phyThrust.maxRotVel, node["maxRotVel"], 0.0f);
        TRY_YAML_DICT(phyThrust.thrustMainMax, node["thrustMainMax"], 0.0f);
        TRY_YAML_DICT(
            phyThrust.thrustManeuverMax, node["thrustManeuverMax"], 0.0f);
        TRY_YAML_DICT(phyThrust.maxSpd, node["maxSpd"], 0.0f);
        registry.emplace<PhyThrust>(entity, phyThrust);
    }

#ifdef SERVER
    void updateStatsFromEntity(entt::entity entity, entt::registry* reg, ecs::PtrHandle* ptrHandle);
#endif

  private:
    void setThrustGlobal(vec2 th, Transform& tr)
    {
        // World -> body: inverse of CW rotation by tr.rot
        const float s = std::sin(tr.rot);
        const float c = std::cos(tr.rot);
        setThrustGlobal(th, s, c);
    }

    void setThrustGlobal(vec2 th, float s, float c)
    {
        setThrustLocal(smath::rotateVec2(th, -s, c), s, c);
    }
};

#define SER_PHY_THRUST                                                         \
    SOBJ(o.thrustGlobal);                                                      \
    SOBJ(o.thrustLocal);                                                       \
    S4b(o.torque);                                                             \
    S4b(o.maxTorque);                                                          \
    S4b(o.maxRotVel);                                                          \
    S4b(o.thrustMainMax);                                                      \
    S4b(o.thrustManeuverMax);                                                  \
    S4b(o.maxSpd);
EXT_SER(PhyThrust, SER_PHY_THRUST)
EXT_DES(PhyThrust, SER_PHY_THRUST)

struct MoveCtrl
{
    struct MCForwardData
    {
        float minFaceForwardDist;
    };

    struct MCTargetPointData
    {
        vec2 lookAt;
    };
    enum class TurnMode : uint8_t
    {
        None,
        Forward,
        TargetPoint,
        Brake,
    };
    enum class MoveMode : uint8_t
    {
        None,
        MoveTo,
        Brake,
        BrakeMain,
        BrakeManeuver,
        Follow,  // another entity, see Follow
    };
    /** What happens at the target of MoveTo */
    enum class ArriveMode : uint8_t
    {
        Halt,
        Flyby,  // fly through it without braking
        Align,  // halt and turn to alignRot
    };
    /** Temporary target of a safety function, see sys-safety.hpp */
    struct Override
    {
        def::SectorCoords pos;  // fly through it
        float maxSpd;           // 0: brake
        bool turn;              // to pos, else keep the rotation and strafe
        int8_t side;
        bool emergency;  // others which have to give way did not
        uint32_t endFrame;
        uint8_t function = 0;
        std::optional<float> rot = std::nullopt;  // instead of turn
    };

    /** Target of MoveMode::Follow */
    struct Follow
    {
        EntityId target;
        float dist;  // between the centers [m]
        // Instead of dist: position relative to the target, in its space
        std::optional<vec2> slot;
        std::optional<Stance> stance;  // not together with slot
        bool inStance = false;         // close enough, else flies there
        // Set by sysMoveCtrl. Extrapolated if the target is in another sector
        bool known = false;  // pos and vel are valid
        def::SectorCoords pos;
        vec2 vel = vec2(0.0f, 0.0f);
        float rot = 0.0f;
        vec2 goalVel = vec2(0.0f, 0.0f);  // of the place to fly to
        uint32_t nextRequestFrame = 0;

        /** Where to fly to, without dist. Can be outside of the sector. */
        def::SectorCoords getGoal() const
        {
            return slot ? def::SectorCoords{.pos = pos.pos,
                                            .sectorPos =
                                                pos.sectorPos
                                                + smath::rotateVec2(*slot, rot)}
                        : pos;
        }
    };

    static const uint16_t VERSION = 1;
    static constexpr string NAME = "move-ctrl";

    MoveMode moveMode;
    def::SectorCoords spPos;
    float allowedPosError = 100.0f;
    bool posReached = false;

    TurnMode turnMode;
    bool rotReached = false;
    // lookAt only works in sector
    vec2 lookAt;
    float spRot;
    float allowedRotError = M_PIf;

    std::variant<MCForwardData, MCTargetPointData> faceDirData =
        MCForwardData{10.0f};

    // Set again by the task and the safety functions, not saved
    ArriveMode arriveMode = ArriveMode::Halt;
    float alignRot = 0.0f;
    std::optional<def::SectorCoords> nextPos;  // node after a flyby
    bool nextStop = false;                     // halt there
    bool nodePassed = false;     // coast until the task sets the next node
    float blockedRadius = 0.0f;  // an object is at the target, keep distance
    std::optional<Override> override;
    std::optional<Follow> follow;

    /** Can be called again for the same target, e.g. by each run of a task */
    void startFollow(EntityId target,
                     float dist,
                     const std::optional<vec2>& slot = std::nullopt,
                     const std::optional<Stance>& stance = std::nullopt)
    {
        if (moveMode != MoveMode::Follow || !follow || follow->target != target)
        {
            follow = Follow{.target = target};
            posReached = false;
            rotReached = false;
            nodePassed = false;
        }
        follow->dist = dist;
        follow->slot = slot;
        follow->stance = stance;
        moveMode = MoveMode::Follow;
        turnMode = TurnMode::Forward;
        faceDirData = MCForwardData{10.0f};
    }

    /** Flies to spPos on its own. It moves if another entity is followed. */
    bool hasTarget() const
    {
        return moveMode == MoveMode::MoveTo
               || (moveMode == MoveMode::Follow && follow && follow->known);
    }

    /** Brakes until the ship stands still */
    void stop()
    {
        posReached = false;
        rotReached = false;
        nodePassed = false;
        moveMode = MoveMode::Brake;
        turnMode = TurnMode::Brake;
    }

    /** True if the target is reached as required by arriveMode */
    bool isReached() const
    {
        return posReached && rotReached;
    }

    static void fromYaml(entt::registry& registry,
                         entt::entity entity,
                         const YAML::Node& node,
                         mod::ResourceMap& resourceMap)
    {
        MoveCtrl c;
        string dirMode;
        string moveMode;
        TRY_YAML_DICT(moveMode, node["moveMode"], "None");
        auto moveModeEnum = magic_enum::enum_cast<MoveMode>(moveMode);
        if (moveModeEnum.has_value())
        {
            c.moveMode = moveModeEnum.value();
        }
        else
        {
            c.moveMode = MoveMode::None;
        }
        TRY_YAML_DICT(c.posReached, node["targetReached"], false);
        TRY_YAML_DICT(c.spPos.sectorPos.x, node["spPos"][0], 0.0f);
        TRY_YAML_DICT(c.spPos.sectorPos.y, node["spPos"][1], 0.0f);
        TRY_YAML_DICT(c.spPos.pos.x, node["spPosSec"][0], 0u);
        TRY_YAML_DICT(c.spPos.pos.y, node["spPosSec"][1], 0u);
        float rot;
        TRY_YAML_DICT(rot, node["spRot"], 0.0f);
        c.spRot = smath::degToRad(rot);
        TRY_YAML_DICT(c.allowedPosError, node["allowedPosError"], 100.0f);
        float allRotErr;
        TRY_YAML_DICT(allRotErr, node["allowedRotError"], 5.0f);
        c.allowedRotError = smath::degToRad(allRotErr);
        TRY_YAML_DICT(dirMode, node["faceDirMode"], "None");
        auto faceDirMode = magic_enum::enum_cast<TurnMode>(dirMode);
        if (faceDirMode.has_value())
        {
            c.turnMode = faceDirMode.value();
        }
        else
        {
            c.turnMode = TurnMode::None;
        }
        switch (c.turnMode)
        {
            case TurnMode::Forward:
                float minFFDist;
                TRY_YAML_DICT(minFFDist, node["minFFDist"], 100.0f);
                c.faceDirData = MCForwardData{minFFDist};
                break;
            case TurnMode::TargetPoint:
                vec2 lookAt;
                TRY_YAML_DICT(lookAt, node["lookAt"], vec2(0.0f, 0.0f));
                c.faceDirData = MCTargetPointData{vec2(0.0f, 0.0f)};
                break;
            default:
                break;
        }
        registry.emplace<MoveCtrl>(entity, c);
    }
};

#define SER_MOVE_CTRL_FORWARD_DATA S4b(o.minFaceForwardDist);
EXT_SER(MoveCtrl::MCForwardData, SER_MOVE_CTRL_FORWARD_DATA)
EXT_DES(MoveCtrl::MCForwardData, SER_MOVE_CTRL_FORWARD_DATA)

#define SER_MOVE_CTRL_TARGET_POINT_DATA SOBJ(o.lookAt);
EXT_SER(MoveCtrl::MCTargetPointData, SER_MOVE_CTRL_TARGET_POINT_DATA)
EXT_DES(MoveCtrl::MCTargetPointData, SER_MOVE_CTRL_TARGET_POINT_DATA)

#define SER_MOVE_CTRL                                                          \
    S1b(o.posReached);                                                         \
    S1b(o.rotReached);                                                         \
    SOBJ(o.spPos);                                                             \
    S4b(o.spRot);                                                              \
    {                                                                          \
        uint8_t moveModeRaw = static_cast<uint8_t>(o.moveMode);                \
        s.value1b(moveModeRaw);                                                \
        o.moveMode = static_cast<MoveCtrl::MoveMode>(moveModeRaw);             \
    }                                                                          \
    {                                                                          \
        uint8_t turnModeRaw = static_cast<uint8_t>(o.turnMode);                \
        s.value1b(turnModeRaw);                                                \
        o.turnMode = static_cast<MoveCtrl::TurnMode>(turnModeRaw);             \
    }                                                                          \
    SOBJ(o.lookAt);                                                            \
    S4b(o.allowedPosError);                                                    \
    S4b(o.allowedRotError);                                                    \
    switch (o.turnMode)                                                        \
    {                                                                          \
        case MoveCtrl::TurnMode::Forward:                                      \
        {                                                                      \
            MoveCtrl::MCForwardData data =                                     \
                std::holds_alternative<MoveCtrl::MCForwardData>(o.faceDirData) \
                    ? std::get<MoveCtrl::MCForwardData>(o.faceDirData)         \
                    : MoveCtrl::MCForwardData{100.0f};                         \
            s.object(data);                                                    \
            o.faceDirData = data;                                              \
            break;                                                             \
        }                                                                      \
        case MoveCtrl::TurnMode::TargetPoint:                                  \
        {                                                                      \
            MoveCtrl::MCTargetPointData data =                                 \
                std::holds_alternative<MoveCtrl::MCTargetPointData>(           \
                    o.faceDirData)                                             \
                    ? std::get<MoveCtrl::MCTargetPointData>(o.faceDirData)     \
                    : MoveCtrl::MCTargetPointData{o.lookAt};                   \
            s.object(data);                                                    \
            o.faceDirData = data;                                              \
            break;                                                             \
        }                                                                      \
        default:                                                               \
            o.faceDirData = MoveCtrl::MCForwardData{100.0f};                   \
            break;                                                             \
    }

EXT_SER(MoveCtrl, SER_MOVE_CTRL)
EXT_DES(MoveCtrl, SER_MOVE_CTRL)

struct AnchorFixed
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "anchor-fixed";

    vec2 pos;
    float rot;
    EntityId ref;

    static void fromYaml(entt::registry& registry,
                         entt::entity entity,
                         const YAML::Node& node,
                         mod::ResourceMap& resourceMap)
    {
        AnchorFixed anchorFixed;
        TRY_YAML_DICT(anchorFixed.pos, node["pos"], vec2(0.0f, 0.0f));
        float rot;
        TRY_YAML_DICT(rot, node["rot"], 0.0f);
        anchorFixed.rot = smath::degToRad(rot);
        uint16_t refIdx;
        uint16_t refGen;
        TRY_YAML_DICT(refIdx, node["ref"][0], 0);
        TRY_YAML_DICT(refGen, node["ref"][1], 0);
        anchorFixed.ref = {refIdx, refGen};
        registry.emplace<AnchorFixed>(entity, anchorFixed);
    }
};

#define SER_ANCHOR_FIXED                                                       \
    SOBJ(o.pos);                                                               \
    S4b(o.rot);                                                                \
    SOBJ(o.ref);
EXT_SER(AnchorFixed, SER_ANCHOR_FIXED)
EXT_DES(AnchorFixed, SER_ANCHOR_FIXED)

}  // namespace ecs

EXT_FMT(ecs::Transform, "(pos: {}, rot: {})", o.pos, o.rot);

EXT_FMT(ecs::TransformNet, "{}", o.transform);

EXT_FMT(ecs::PhysicsBody,
        "(mass: {}, inertia: {}, vel: {}, acc: {}, rotVel: {}, rotAcc: {})",
        o.mass,
        o.inertia,
        o.vel,
        o.acc,
        o.rotVel,
        o.rotAcc);
EXT_FMT(ecs::PhyThrust,
        "(thrustGlobal: {}, thrustLocal: {}, torque: {}, maxTorque: {}, "
        "maxRotVel: {}, thrustMainMax: {}, thrustManeuverMax: {}, maxSpd: {})",
        o.thrustGlobal,
        o.thrustLocal,
        o.torque,
        o.maxTorque,
        o.maxRotVel,
        o.thrustMainMax,
        o.thrustManeuverMax,
        o.maxSpd);
EXT_FMT(ecs::MoveCtrl,
        "(moveMode: {}, posReached: {}, rotReached: {}, spPos: {}, spRot: "
        "{}, turnMode: {}, allowedPosError: {}, allowedRotError: {}, "
        "faceDirData: {})",
        magic_enum::enum_name(o.moveMode),
        o.posReached,
        o.rotReached,
        o.spPos,
        o.spRot,
        magic_enum::enum_name(o.turnMode),
        o.allowedPosError,
        o.allowedRotError,
        o.faceDirData);

EXT_FMT(ecs::Collider, "(colliderHandle: {})", o.colliderHandle);
EXT_FMT(ecs::Broadphase, "(proxyId: {}, fatAABB: {})", o.proxyId, o.fatAABB);
EXT_FMT(ecs::TransformCache, "(c: {}, s: {})", o.c, o.s);
EXT_FMT(con::AABB, "(lower: {}, upper: {})", o.lower, o.upper);
EXT_FMT(ecs::AnchorFixed, "(pos: {}, rot: {}, ref: {})", o.pos, o.rot, o.ref);
EXT_FMT(ecs::CollisionLayerMat::Interaction, "(enabled: {})", o.enabled);

#endif
