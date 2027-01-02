#ifndef REACTION_HPP
#define REACTION_HPP

#include <comp-ai.hpp>
#include <task.hpp>

namespace ai
{

class TaskStack;

/** The hull is too damaged to fight, see ecs::Combat::retreatHull */
bool mustRetreat(TaskFunArgs* args);

/**
 * Reaction of a ship to close enemies according to its ecs::Combat. Can put a
 * task on top of the others, which go on afterwards. Cheap, for each tick.
 */
void react(TaskFunArgs* args, ecs::Ai& ai, TaskStack& stack);

}  // namespace ai

#endif
