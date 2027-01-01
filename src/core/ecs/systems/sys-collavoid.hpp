#ifndef SYS_COLLAVOID_HPP
#define SYS_COLLAVOID_HPP

#include "coll-sweep.hpp"
#include "config-manager.hpp"
#include "sys-defs.hpp"
#include <sector.hpp>

namespace ecs
{

void initCollAvoid(const cfg::ConfigManager& config);
const SweepParams& getSweepParams();
void sysCollAvoidImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle);

/** False if collisions between both are disabled */
bool canCollide(const entt::registry& reg,
                entt::entity a,
                entt::entity b,
                const PtrHandle* ptrHandle);

const System sysCollAvoid = {.name = "sysCollAvoid",
                             .sysFlags = SystemFlags::ActiveSector,
                             .function = sysCollAvoidImpl};

}  // namespace ecs

#endif
