#ifndef TASK_HUNT_HPP
#define TASK_HUNT_HPP

#include <optional>
#include <task-attack.hpp>
#include <task-basic.hpp>

namespace ai
{
namespace taskdata
{

/** Attacks the ships of all other factions in the sector, one by one */
struct Hunt
{
    TASK_HEADER("hunt", 60);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        WorkArea area;
    };
    struct State
    {
        std::optional<Attack> attack;
    };
    Config config;
    State state;
};

}  // namespace taskdata
}  // namespace ai

#endif
