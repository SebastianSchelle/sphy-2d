#ifndef ENEMY_SEARCH_HPP
#define ENEMY_SEARCH_HPP

#include <comp-turret-groups.hpp>
#include <optional>
#include <target-list.hpp>
#include <task.hpp>

namespace ai
{

/**
 * A close ship of another faction in the same sector, Invalid if there is none.
 * @param area      only ships inside of it
 * @param priority  empty: setting of the ship, see ecs::Combat
 */
ecs::EntityId findEnemy(TaskFunArgs* args,
                        const std::optional<SearchArea>& area = std::nullopt,
                        std::optional<ecs::TargetPriority> priority = {});

}  // namespace ai

#endif
