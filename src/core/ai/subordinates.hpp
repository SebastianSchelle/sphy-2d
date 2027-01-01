#ifndef SUBORDINATES_HPP
#define SUBORDINATES_HPP

#include <comp-subordinate.hpp>
#include <ptr-handle.hpp>
#include <task-system.hpp>

/**
 * Chain of command between ships and stations. Everything here accesses
 * several sectors, so it is only allowed while no sector is updated.
 */
namespace ai::subordinates
{

/** Default task for the occupation */
taskdata::TaskData makeTask(const ecs::EntityId& superior,
                            ecs::Occupation occupation);

/**
 * Adds the ship to the end of the list and sets its default task. A ship which
 * already has a superior changes to the new one.
 * @return false if it is not possible, e.g. it is a superior of the superior
 */
bool add(ecs::PtrHandle* ptrHandle,
         const ecs::EntityId& superior,
         const ecs::Subordinate& subordinate);

/** The ship has no default task afterwards */
void remove(ecs::PtrHandle* ptrHandle, const ecs::EntityId& subordinate);

/**
 * @param margin   free space between two ships [m]
 * @param maxDist  the escorts can go away from the superior [m]
 */
void setFormation(ecs::PtrHandle* ptrHandle,
                  const ecs::EntityId& superior,
                  def::FormationType type,
                  float margin,
                  float maxDist);

/** Has to be called before a ship gets a wreck. The others close the gap. */
void onDestroyed(ecs::PtrHandle* ptrHandle, const ecs::EntityId& entityId);

}  // namespace ai::subordinates

#endif
