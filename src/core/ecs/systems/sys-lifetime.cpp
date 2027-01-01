#include <comp-struct.hpp>
#include <sys-lifetime.hpp>

namespace ecs
{
#ifdef SERVER

void sysLifetimeImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    reg->view<EntityId, Lifetime>().each(
        [ptrHandle, sector, reg, dt](
            auto entity, auto& entityId, auto& lifetime)
        {
            lifetime.lifetime -= dt;
            if (lifetime.lifetime <= 0.0f)
            {
                if (const auto* hull = reg->try_get<Hull>(entity))
                {
                    for (const auto& module : hull->modules)
                    {
                        sector->markEntityForDestruction(ptrHandle,
                                                         module.entityId);
                    }
                }
                sector->markEntityForDestruction(ptrHandle, entityId);
            }
        });
}
#endif
}  // namespace ecs