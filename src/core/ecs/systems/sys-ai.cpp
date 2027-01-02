#include <reaction.hpp>
#include <sys-ai.hpp>

namespace ecs
{
#ifdef SERVER
/**
 * Ships which are spawned together must not run their tasks in the same tick
 * forever, thousands of them would stop the server for a moment.
 * nextRunFrame is part of the savegame, but frames are counted from 0 again.
 */
static void staggerFirstRun(Ai& ai, const EntityId& entityId, uint32_t frame)
{
    constexpr uint32_t kMaxInterval = 600;  // of all tasks
    constexpr uint32_t kStagger = 60;
    if (ai.nextRunFrame == 0 || ai.nextRunFrame > frame + kMaxInterval)
    {
        // Modules have ids too, so the ids of ships have a regular distance
        const uint32_t hash = (entityId.index * 2654435761u) >> 16;
        ai.nextRunFrame = frame + hash % kStagger;
    }
}

void sysAiImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    reg->view<EntityId, Ai>().each(
        [ptrHandle, sector](auto entity, auto& entityId, auto& ai)
        {
            if (ai.active)
            {
                staggerFirstRun(ai, entityId, ptrHandle->frameCnt);
                if (ptrHandle->frameCnt >= ai.nextReaction)
                {
                    auto* stack =
                        sector->getTaskSystem().getTaskStack(ai.stackHandle);
                    ai::TaskFunArgs args = {
                        entityId, entity, ptrHandle, &ai.nextRunFrame, sector};
                    if (stack)
                    {
                        ai::react(&args, ai, *stack);
                    }
                }
                if (ptrHandle->frameCnt < ai.nextRunFrame)
                {
                    // LG_D("sysAi: nextRunFrame: {}, frameCnt: {}",
                    //      ai->nextRunFrame,
                    //      ptrHandle->frameCnt);
                    return;
                }
                auto& taskSystem = sector->getTaskSystem();
                auto* taskStack = taskSystem.getTaskStack(ai.stackHandle);
                if (taskStack)
                {
                    ai::TaskFunArgs args = {
                        entityId, entity, ptrHandle, &ai.nextRunFrame, sector};
                    taskStack->runTask(&args);
                }
            }
        });
}
#endif
}  // namespace ecs