#ifndef TASK_DETAILS_HPP
#define TASK_DETAILS_HPP

#include <optional>
#include <ship-details.hpp>
#include <task-system.hpp>

namespace ai
{

/** @param coords  sector of the ship */
shipdetails::Task describeTask(const taskdata::TaskData& task,
                               const def::SectorPos& coords);

/** Of a default task, without the tactics of the ship */
shipdetails::TaskSettings describeSettings(const taskdata::TaskData& task);

/**
 * Empty for tasks which can not be a default task
 * @param pos   of the ship
 * @param last  its center is kept if it should not be changed
 */
std::optional<taskdata::TaskData>
makeDefaultTask(const shipdetails::TaskSettings& settings,
                const def::SectorCoords& pos,
                const taskdata::TaskData& last);

}  // namespace ai

#endif
