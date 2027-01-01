#include "target-tracker.hpp"
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <sector.hpp>
#include <world.hpp>

namespace ai
{

float TargetTracker::readSize(world::Sector* sector,
                              entt::entity entity,
                              ecs::PtrHandle* ptrHandle)
{
    const auto* collider =
        sector->getRegistry()->getRegistry()->try_get<ecs::Collider>(entity);
    const auto* def =
        collider ? collider->getColliderDef(ptrHandle->colliderLib) : nullptr;
    return def ? def->getSimpleMaxDist() : 0.0f;
}

TargetInfo TargetTracker::read(world::Sector* sector,
                               entt::entity entity,
                               ecs::PtrHandle* ptrHandle)
{
    const auto* reg = sector->getRegistry()->getRegistry();
    const auto* transform = reg->try_get<ecs::Transform>(entity);
    if (!transform)
    {
        return {};
    }
    const auto* body = reg->try_get<ecs::PhysicsBody>(entity);
    const auto* hull = reg->try_get<ecs::Hull>(entity);
    return {.exists = true,
            .alive = hull && hull->hp > 0.0f,
            .pos = {.pos = sector->getCoords(), .sectorPos = transform->pos},
            // Nothing moves in inactive sectors
            .vel = body && sector->isActive() ? body->vel : vec2(0.0f, 0.0f),
            .size = readSize(sector, entity, ptrHandle),
            .time = ptrHandle->simTime};
}

std::optional<TargetInfo> TargetTracker::update(TaskFunArgs* args,
                                                ecs::EntityId target)
{
    const auto* slot = args->ptrHandle->registryMapping->getEntity(target);
    if (!slot)
    {
        return TargetInfo{};
    }
    if (slot->sectorId == args->sector->getId())
    {
        request.reset();
        last = read(args->sector, slot->entity, args->ptrHandle);
        return last;
    }
    if (request && *request)
    {
        last = *request;
    }
    // Not shared with the last request or with a copy of the task
    request = std::make_shared<std::optional<TargetInfo>>();
    args->sector->addSingleThreadedTask(
        [answer = request, target](ecs::PtrHandle* ptrHandle)
        {
            const auto* slot = ptrHandle->registryMapping->getEntity(target);
            auto* sector =
                slot ? ptrHandle->world->getSector(slot->sectorId) : nullptr;
            *answer =
                sector ? read(sector, slot->entity, ptrHandle) : TargetInfo{};
        });
    auto result = last;
    if (result)
    {
        result->pos.sectorPos +=
            result->vel
            * (float(args->ptrHandle->simTime - result->time) / float(TIM_1S));
    }
    return result;
}

}  // namespace ai
