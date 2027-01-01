#include "task-escort.hpp"
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <enemy-search.hpp>
#include <move-nav.hpp>
#include <sector.hpp>
#include <turret-orders.hpp>
#include <world.hpp>
#include <wreck.hpp>

namespace ai
{
namespace taskdata
{

/** Distances to the superior [m] */
struct EngageArea
{
    float radius = 0.0f;  // enemies inside are attacked, 0: none
    float leash = 0.0f;   // the escort returns from here on
};

static EngageArea
getEngageArea(ecs::EscortBehaviour behaviour, float maxDist, float turretRange)
{
    // Attack runs go beyond the target, there has to be some space for them
    const float maxRadius = 0.75f * maxDist;
    switch (behaviour)
    {
        case ecs::EscortBehaviour::Defend:
        {
            const float radius = std::min(600.0f, maxRadius);
            return {.radius = radius,
                    .leash =
                        std::min(1.1f * radius + 1.3f * turretRange, maxDist)};
        }
        case ecs::EscortBehaviour::Intercept:
            return {.radius = maxRadius, .leash = maxDist};
        case ecs::EscortBehaviour::Hold:
            break;
    }
    return {};
}

/** The ship needs it to stop its movement away from center [m] */
static float
calcBrakeDist(const entt::registry& reg, entt::entity ship, const vec2& center)
{
    const auto* body = reg.try_get<ecs::PhysicsBody>(ship);
    const auto* thrust = reg.try_get<ecs::PhyThrust>(ship);
    const auto& transform = reg.get<ecs::Transform>(ship);
    const vec2 offset = transform.pos - center;
    const float dist = glm::length(offset);
    if (!body || !thrust || dist < 1.0f)
    {
        return 0.0f;
    }
    const vec2 dir = offset / dist;
    const float vel = std::max(0.0f, glm::dot(body->vel, dir));
    const float acc = ecs::nav::accAlong(
        smath::rotateVec2(dir, -transform.rot),
        vec2(thrust->thrustManeuverMax, thrust->thrustMainMax) / body->mass);
    return vel * vel / (2.0f * std::max(acc, 0.1f));
}

Escort::SuperiorInfo Escort::read(world::Sector* sector,
                                  entt::entity superior,
                                  const ecs::EntityId& self)
{
    const auto* reg = sector->getRegistry()->getRegistry();
    const auto* transform = reg->try_get<ecs::Transform>(superior);
    if (!transform || ecs::wreck::isWreck(*reg, superior))
    {
        return {};
    }
    SuperiorInfo info{
        .alive = true,
        .pos = {.pos = sector->getCoords(), .sectorPos = transform->pos}};
    const auto* subs = reg->try_get<ecs::Subordinates>(superior);
    const auto slot = subs ? subs->getSlot(self) : std::nullopt;
    if (slot)
    {
        info.slot = def::calcFormationOffset(subs->formation, *slot);
        info.behaviour = subs->find(self)->behaviour;
        info.maxDist = subs->maxDist;
    }
    return info;
}

std::optional<Escort::SuperiorInfo> Escort::readSuperior(TaskFunArgs* args)
{
    const auto* slot =
        args->ptrHandle->registryMapping->getEntity(config.superior);
    if (!slot)
    {
        return SuperiorInfo{};
    }
    if (slot->sectorId == args->sector->getId())
    {
        state.request.reset();
        return read(args->sector, slot->entity, args->entityId);
    }
    // Other sectors can only be read between the updates
    std::optional<SuperiorInfo> info = state.superior;
    if (state.request && *state.request)
    {
        info = *state.request;
    }
    state.request = std::make_shared<std::optional<SuperiorInfo>>();
    args->sector->addSingleThreadedTask(
        [answer = state.request,
         superior = config.superior,
         self = args->entityId](ecs::PtrHandle* ptrHandle)
        {
            const auto* slot = ptrHandle->registryMapping->getEntity(superior);
            auto* sector =
                slot ? ptrHandle->world->getSector(slot->sectorId) : nullptr;
            *answer =
                sector ? read(sector, slot->entity, self) : SuperiorInfo{};
        });
    return info;
}

TaskFunResult Escort::function(TaskFunArgs* args)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    const auto* hull = reg->try_get<ecs::Hull>(args->entity);
    SCHED_NEXT(DEFAULT_INTERVAL);
    if (!moveCtrl || !hull || !reg->all_of<ecs::Transform>(args->entity))
    {
        return TaskFunResult::EcsCompMissing;
    }
    if (!state.range)
    {
        const auto range = getTurretRange(args, *hull);
        state.range = range ? range->max : 0.0f;
    }
    if (state.hunt)
    {
        return avenge(args);
    }

    const auto superior = readSuperior(args);
    if (!superior)
    {
        SCHED_NEXT(1);
        return TaskFunResult::Continue;
    }
    if (!superior->alive)
    {
        return avenge(args);
    }
    state.superior = superior;
    if (!superior->slot)
    {
        moveCtrl->stop();
        return TaskFunResult::Done;
    }
    if (engage(args, *superior))
    {
        return TaskFunResult::Continue;
    }
    moveCtrl->startFollow(config.superior, 0.0f, superior->slot);
    shoot(args);
    return TaskFunResult::Continue;
}

TaskFunResult Escort::avenge(TaskFunArgs* args)
{
    const bool hold =
        state.superior
        && state.superior->behaviour == ecs::EscortBehaviour::Hold;
    if (hold || *state.range <= 0.0f)
    {
        args->sector->getRegistry()
            ->getRegistry()
            ->get<ecs::MoveCtrl>(args->entity)
            .stop();
        shoot(args);
        return TaskFunResult::Continue;
    }
    if (!state.hunt)
    {
        state.hunt = Hunt{};
        // Goes on with the current target
        state.hunt->state.attack = std::move(state.attack);
        state.attack.reset();
    }
    return state.hunt->function(args);
}

bool Escort::engage(TaskFunArgs* args, const SuperiorInfo& superior)
{
    const auto area =
        getEngageArea(superior.behaviour, superior.maxDist, *state.range);
    if (area.radius <= 0.0f || *state.range <= 0.0f)
    {
        state.attack.reset();
        state.returning = false;
        return false;
    }
    // In the sector of the ship
    const vec2 center =
        (superior.pos.pos.toVec2() - args->sector->getCoords().toVec2())
            * args->ptrHandle->world->getWorldShape().sectorSize
        + superior.pos.sectorPos;
    const auto& reg = *args->sector->getRegistry()->getRegistry();
    const float dist =
        glm::distance(center, reg.get<ecs::Transform>(args->entity).pos);
    if (state.attack)
    {
        state.returning = dist > area.leash
                          || dist + calcBrakeDist(reg, args->entity, center)
                                 > superior.maxDist;
        if (!state.returning
            && state.attack->function(args) == TaskFunResult::Continue)
        {
            return true;
        }
        state.attack.reset();
        SCHED_NEXT(DEFAULT_INTERVAL);
    }
    if (state.returning)
    {
        // Not at once after the next enemy, the formation would never be
        // complete again. The turrets still shoot on the way.
        state.returning =
            dist > glm::length(*superior.slot) + 0.1f * superior.maxDist;
    }
    if (state.returning || dist > area.radius)
    {
        return false;  // first back to the superior
    }
    const auto target =
        findEnemy(args, SearchArea{.center = center, .radius = area.radius});
    if (target == ecs::EntityId::Invalid())
    {
        return false;
    }
    state.attack = Attack{.config = {.target = target}};
    SCHED_NEXT(1);
    return true;
}

void Escort::shoot(TaskFunArgs* args) const
{
    if (*state.range <= 0.0f)
    {
        return;
    }
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const auto target = findEnemy(
        args,
        SearchArea{.center = reg->get<ecs::Transform>(args->entity).pos,
                   .radius = *state.range});
    if (target != ecs::EntityId::Invalid())
    {
        orderTurretsAttack(args,
                           reg->get<ecs::Hull>(args->entity),
                           target,
                           3 * DEFAULT_INTERVAL);
    }
}

}  // namespace taskdata
}  // namespace ai
