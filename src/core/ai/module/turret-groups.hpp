#ifndef TURRET_GROUPS_HPP
#define TURRET_GROUPS_HPP

#include <comp-turret-groups.hpp>
#include <ptr-handle.hpp>
#include <task-turret.hpp>

namespace mod
{
class ModManager;
}
namespace gobj::mdata
{
struct Turret;
}

namespace ai::turretgroups
{

/**
 * Changes the group of a turret
 * @param module  index of Hull::modules
 * @return false if it is not possible
 */
bool assign(ecs::PtrHandle* ptrHandle,
            world::Sector* sector,
            entt::entity ship,
            size_t module,
            size_t group);

/** Changes the behaviour of all turrets of a group */
bool configure(ecs::PtrHandle* ptrHandle,
               world::Sector* sector,
               entt::entity ship,
               size_t group,
               const ecs::TurretGroup& settings);

/** Of new turrets, depends on what they are made for */
taskdata::Turret::Mode getDefaultMode(mod::ModManager& modManager,
                                      const gobj::mdata::Turret& turret);

/** Task of all turrets of the ship which have no other orders by a group */
void setAutoMode(ecs::PtrHandle* ptrHandle,
                 world::Sector* sector,
                 entt::entity ship,
                 taskdata::Turret::Mode mode);

}  // namespace ai::turretgroups

#endif
