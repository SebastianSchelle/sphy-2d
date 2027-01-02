#include "subordinates.hpp"
#include <algorithm>
#include <comp-ai.hpp>
#include <sector.hpp>
#include <target-tracker.hpp>
#include <world.hpp>

namespace ai::subordinates
{

namespace
{

struct Ref
{
    world::Sector* sector = nullptr;
    entt::registry* reg = nullptr;
    entt::entity entity = entt::null;

    explicit operator bool() const
    {
        return sector != nullptr;
    }
};

Ref getRef(ecs::PtrHandle* ptrHandle, const ecs::EntityId& entityId)
{
    const auto* slot = ptrHandle->registryMapping->getEntity(entityId);
    auto* sector = slot ? ptrHandle->world->getSector(slot->sectorId) : nullptr;
    return sector ? Ref{.sector = sector,
                        .reg = sector->getRegistry()->getRegistry(),
                        .entity = slot->entity}
                  : Ref{};
}

/** Enough space for the largest escort */
void updateFormation(ecs::PtrHandle* ptrHandle,
                     const Ref& superior,
                     ecs::Subordinates& subs)
{
    float maxSize = 0.0f;
    for (const auto& sub : subs.list)
    {
        const auto ref = getRef(ptrHandle, sub.id);
        if (ref && sub.occupation == ecs::Occupation::Escort)
        {
            maxSize = std::max(
                maxSize,
                TargetTracker::readSize(ref.sector, ref.entity, ptrHandle));
        }
    }
    subs.formation = def::Formation::fromSizes(
        subs.formation.type,
        TargetTracker::readSize(superior.sector, superior.entity, ptrHandle),
        maxSize,
        subs.margin);
}

void setDefaultTask(ecs::PtrHandle* ptrHandle,
                    const Ref& ref,
                    const taskdata::TaskData& task)
{
    auto* ai = ref.reg->try_get<ecs::Ai>(ref.entity);
    auto* stack = ai ? ref.sector->getTaskSystem().getTaskStack(ai->stackHandle)
                     : nullptr;
    if (stack)
    {
        // Also ends the last default task, other orders are done before
        stack->replaceDefaultTask(task);
        ai->nextRunFrame = ptrHandle->frameCnt;
    }
}

void removeFromList(ecs::PtrHandle* ptrHandle, const ecs::EntityId& entityId)
{
    const auto ref = getRef(ptrHandle, entityId);
    const auto* superior =
        ref ? ref.reg->try_get<ecs::Superior>(ref.entity) : nullptr;
    if (!superior)
    {
        return;
    }
    const auto supRef = getRef(ptrHandle, superior->id);
    ref.reg->remove<ecs::Superior>(ref.entity);
    auto* subs = supRef ? supRef.reg->try_get<ecs::Subordinates>(supRef.entity)
                        : nullptr;
    if (subs)
    {
        std::erase_if(subs->list,
                      [&](const ecs::Subordinate& sub)
                      { return sub.id == entityId; });
        updateFormation(ptrHandle, supRef, *subs);
    }
}

}  // namespace

taskdata::TaskData makeTask(const ecs::EntityId& superior,
                            ecs::Occupation occupation)
{
    switch (occupation)
    {
        case ecs::Occupation::Escort:
            return taskdata::Escort{.config = {.superior = superior}};
        case ecs::Occupation::SectorMine:
            return taskdata::SectorMine{};
        case ecs::Occupation::SectorSalvage:
            return taskdata::SectorSalvage{};
        case ecs::Occupation::SectorRepair:
            return taskdata::SectorRepair{};
        case ecs::Occupation::SectorResupply:
            return taskdata::SectorResupply{};
        case ecs::Occupation::SectorCollect:
            return taskdata::SectorCollect{};
        case ecs::Occupation::SectorPatrol:
            return taskdata::SectorPatrol{};
        case ecs::Occupation::Hunt:
            return taskdata::Hunt{};
        case ecs::Occupation::Idle:
            break;
    }
    return taskdata::Idle{};
}

bool add(ecs::PtrHandle* ptrHandle,
         const ecs::EntityId& superior,
         const ecs::Subordinate& subordinate)
{
    const auto supRef = getRef(ptrHandle, superior);
    const auto ref = getRef(ptrHandle, subordinate.id);
    if (!supRef || !ref)
    {
        LG_W("Subordinate {} or superior {} does not exist",
             subordinate.id,
             superior);
        return false;
    }
    for (auto id = superior;;)
    {
        if (id == subordinate.id)
        {
            LG_W("{} can not be a subordinate of {}, it is above it",
                 subordinate.id,
                 superior);
            return false;
        }
        const auto above = getRef(ptrHandle, id);
        const auto* next =
            above ? above.reg->try_get<ecs::Superior>(above.entity) : nullptr;
        if (!next)
        {
            break;
        }
        id = next->id;
    }
    removeFromList(ptrHandle, subordinate.id);
    ref.reg->emplace_or_replace<ecs::Superior>(ref.entity,
                                               ecs::Superior{.id = superior});
    auto& subs = supRef.reg->get_or_emplace<ecs::Subordinates>(supRef.entity);
    subs.list.push_back(subordinate);
    updateFormation(ptrHandle, supRef, subs);
    setDefaultTask(ptrHandle, ref, makeTask(superior, subordinate.occupation));
    return true;
}

void remove(ecs::PtrHandle* ptrHandle, const ecs::EntityId& subordinate)
{
    removeFromList(ptrHandle, subordinate);
    if (const auto ref = getRef(ptrHandle, subordinate))
    {
        setDefaultTask(ptrHandle, ref, taskdata::Idle{});
        if (auto* moveCtrl = ref.reg->try_get<ecs::MoveCtrl>(ref.entity))
        {
            moveCtrl->stop();
        }
    }
}

void setFormation(ecs::PtrHandle* ptrHandle,
                  const ecs::EntityId& superior,
                  def::FormationType type,
                  float margin,
                  float maxDist)
{
    const auto ref = getRef(ptrHandle, superior);
    if (!ref)
    {
        return;
    }
    auto& subs = ref.reg->get_or_emplace<ecs::Subordinates>(ref.entity);
    subs.formation.type = type;
    subs.margin = margin;
    subs.maxDist = maxDist;
    updateFormation(ptrHandle, ref, subs);
}

void onDestroyed(ecs::PtrHandle* ptrHandle, const ecs::EntityId& entityId)
{
    removeFromList(ptrHandle, entityId);
    // The tasks of the subordinates notice it on their own
    const auto ref = getRef(ptrHandle, entityId);
    const auto* subs =
        ref ? ref.reg->try_get<ecs::Subordinates>(ref.entity) : nullptr;
    if (!subs)
    {
        return;
    }
    for (const auto& sub : subs->list)
    {
        if (const auto subRef = getRef(ptrHandle, sub.id))
        {
            subRef.reg->remove<ecs::Superior>(subRef.entity);
        }
    }
    ref.reg->remove<ecs::Subordinates>(ref.entity);
}

}  // namespace ai::subordinates
