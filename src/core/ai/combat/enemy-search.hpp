#ifndef ENEMY_SEARCH_HPP
#define ENEMY_SEARCH_HPP

#include <optional>
#include <target-list.hpp>
#include <task.hpp>

namespace ai
{

/**
 * A close ship of another faction in the same sector, Invalid if there is none.
 * @param area  only ships inside of it
 */
ecs::EntityId findEnemy(TaskFunArgs* args,
                        const std::optional<SearchArea>& area = std::nullopt);

}  // namespace ai

#endif
