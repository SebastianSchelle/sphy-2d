#ifndef TASK_NODES_HPP
#define TASK_NODES_HPP

#include <task-path.hpp>
#include <task-system.hpp>

namespace ai
{

/**
 * The places and targets of all tasks of a ship, the current one first. Tasks
 * without a place (e.g. idle) are left out. The position of nodes with a target
 * is not set.
 *
 * @param coords  sector of the ship
 */
std::vector<taskpath::Node> collectTaskNodes(const TaskStack& stack,
                                             const def::SectorPos& coords);

}  // namespace ai

#endif
