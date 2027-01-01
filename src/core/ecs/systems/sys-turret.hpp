#ifndef SYS_TURRET_HPP
#define SYS_TURRET_HPP

#include <comp-struct.hpp>
#include <comp-turret.hpp>
#include <lib-modules.hpp>
#include <mod-manager.hpp>
#include <optional>

namespace ecs
{

/**
 * Angle (relative to the turret mount) needed to hit the target entity.
 * Includes target lead for projectile turrets. Not restricted to the turret's
 * angle limits. Returns nullopt if the target has no transform.
 */
std::optional<float> calcTurretAimAngle(PtrHandle* ptrHandle,
                                        entt::registry* reg,
                                        const gobj::mdata::Turret& turretData,
                                        const Transform& trSelf,
                                        EntityId parent,
                                        entt::entity target);

/**
 * True if nothing else is hit before the target. The ship of the turret does
 * not matter, its own shots fly through it.
 * @param angle  of the turret, relative to trSelf
 */
bool isLineOfFireFree(PtrHandle* ptrHandle,
                      world::Sector* sector,
                      const gobj::mdata::Turret& turretData,
                      const Transform& trSelf,
                      float angle,
                      EntityId parent,
                      entt::entity target);

void sysTurretImpl(world::Sector* sector, const float dt, PtrHandle* ptrHandle);

const System sysTurret = {.name = "sysTurret",
                          .sysFlags = SystemFlags::ActiveSector,
                          .function = sysTurretImpl};

void sysCollectorImpl(world::Sector* sector,
                      const float dt,
                      PtrHandle* ptrHandle);

const System sysCollector = {.name = "sysCollector",
                          .sysFlags = SystemFlags::ActiveSector,
                          .function = sysCollectorImpl};

}  // namespace ecs

#endif  // SYS_TURRET_HPP