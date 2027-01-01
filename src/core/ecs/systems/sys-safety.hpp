#ifndef SYS_SAFETY_HPP
#define SYS_SAFETY_HPP

#include "config-manager.hpp"
#include "sys-defs.hpp"
#include <comp-phy.hpp>
#include <sector.hpp>

namespace ecs
{

/**
 * Safety functions work on top of the task stack. They may temporarily replace
 * the target of a moving object (MoveCtrl::override), its task does not notice
 * that. Only for objects which are controlled by a task (MoveMode::MoveTo).
 *
 * New functions are added to the list in sys-safety.cpp.
 */
struct SafetyArgs
{
    world::Sector* sector;
    entt::registry* reg;
    entt::entity entity;
    PtrHandle* ptrHandle;
    MoveCtrl& moveCtrl;
};

struct SafetyFunction
{
    const char* name;
    /** True if the object has the needed components */
    bool (*applies)(const entt::registry& reg, entt::entity entity);
    /** Sets, changes or removes its override in moveCtrl */
    void (*run)(const SafetyArgs& args);
};

void initSafety(const cfg::ConfigManager& config);
void sysSafetyImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle);

/** Has to run between sysCollAvoid and sysMoveCtrl */
const System sysSafety = {.name = "sysSafety",
                          .sysFlags = SystemFlags::ActiveSector,
                          .function = sysSafetyImpl};

}  // namespace ecs

#endif
