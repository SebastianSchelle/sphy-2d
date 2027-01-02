#ifndef SUPPORT_HPP
#define SUPPORT_HPP

#include <functional>
#include <optional>
#include <task.hpp>

namespace ecs
{
struct Hull;
}

/** Help for other ships of the own faction, see task-support.hpp */
namespace ai::support
{

/** What is delivered, pushed to the other ship with tractor beams */
struct Supplies
{
    bool fuel = true;
};

/**
 * From the beams of the ship [m]. Empty if it can not help at the
 * moment, e.g. because there is nothing left to deliver.
 */
std::optional<float>
getRange(TaskFunArgs* args, const ecs::Hull& hull, const Supplies& supplies);

/** Has a tank as cargo, others need their fuel for themselves */
bool isSupplyShip(TaskFunArgs* args, const ecs::Hull& hull);

/**
 * Friendly ship in the same sector, which needs help.
 * @param started  already gets help, it only ends when nothing is missing
 */
bool needsHelp(TaskFunArgs* args,
               const Supplies& supplies,
               entt::entity other,
               bool started);

/** Same superior, or one is the superior of the other one */
bool isComrade(const entt::registry& reg,
               entt::entity self,
               entt::entity other);

/** Filter for find() */
using Filter = std::function<
    bool(const ecs::EntityId& id, const vec2& pos, bool isComrade)>;

/** Comrades first, then the ones which need it most. Invalid: nobody */
ecs::EntityId
find(TaskFunArgs* args, const Supplies& supplies, const Filter& filter);

/** Between the centers, close enough to help [m] */
float calcDist(TaskFunArgs* args, entt::entity other, float range);

/** Empty space between the own center and the collider of the other one [m] */
float calcGap(TaskFunArgs* args, entt::entity other);

/** Gives the orders to the beams, they end when everything is delivered */
void help(TaskFunArgs* args, const ecs::Hull& hull, const ecs::EntityId& other);

/** Increases while the other ship gets help: units of fuel */
float readLevel(TaskFunArgs* args, entt::entity other);

}  // namespace ai::support

#endif
