#ifndef SYS_SHIELD_HPP
#define SYS_SHIELD_HPP

#include "sys-defs.hpp"
#include <sector.hpp>

namespace ecs
{

/** Recharges shields which were not hit for some time */
void sysShieldImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle);

const System sysShield = {.name = "sysShield",
                          .sysFlags = SystemFlags::ActiveSector
                                      | SystemFlags::InactiveSector,
                          .function = sysShieldImpl};

}  // namespace ecs

#endif
