#ifndef TASK_DATA_HPP
#define TASK_DATA_HPP

#include <cmath>
#include <comp-phy.hpp>
#include <std-inc.hpp>
#include <world-def.hpp>
#include <task.hpp>

namespace ai
{
namespace taskdata
{

using ArriveMode = ecs::MoveCtrl::ArriveMode;

struct MoveToTarget
{
    def::SectorCoords spPos;
    float allowedPosError;
    float allowedRotError;
    float minFaceForwardDist = 10.0f;
    ArriveMode arrive = ArriveMode::Halt;
    float rot = 0.0f;  // only for ArriveMode::Align, allowedRotError is needed
    // Flyby: the ship keeps its speed if something follows
    bool hasNext = false;
    std::optional<def::SectorCoords> nextPos = std::nullopt;
    bool nextStop = true;
};

/** Node of a path */
struct Waypoint
{
    def::SectorCoords pos;
    ArriveMode arrive = ArriveMode::Halt;
    float rot = 0.0f;  // only for ArriveMode::Align
    float allowedPosError = 10.0f;
};
constexpr float kAlignRotError = 0.05f;  // [rad]

// Drive toward spPos; returns true when pos/rot targets are reached.
bool applyMoveToTarget(ecs::MoveCtrl* moveCtrl, const MoveToTarget& target);

struct Idle
{
    TASK_HEADER("idle", 60);
    TaskFunResult function(TaskFunArgs* args);
};

struct UniversePatrol
{
    TASK_HEADER("universe-patrol", 600);
    TaskFunResult function(TaskFunArgs* args);
    void makeRandomPos(TaskFunArgs* args);

    struct Config
    {
        float allowedPosError = 100.0f;
        float allowedRotError = M_PIf;
    };
    struct State
    {
        def::SectorCoords randomPos = {0, 0};
        bool initialized = false;
    };
    Config config;
    State state;
};

struct SectorPatrol
{
    TASK_HEADER("sector-patrol", 600);
    TaskFunResult function(TaskFunArgs* args);
    void makeRandomPos(TaskFunArgs* args);

    struct Config
    {
        float allowedPosError = 100.0f;
        float allowedRotError = M_PIf;
    };
    struct State
    {
        vec2 randomPos = {0.0f, 0.0f};
        bool initialized = false;
    };
    Config config;
    State state;
};

struct Patrol
{
    TASK_HEADER("patrol", 600);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        std::vector<Waypoint> wayPoints;
        bool loop = false;  // start again after the last one
    };
    struct State
    {
        uint16_t currentWayPointIndex = 0;
    };
    Config config;
    State state;
};

struct Goto
{
    TASK_HEADER("goto", 60);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        Waypoint target;
    };
    Config config;
};

struct DebugLog
{
    TASK_HEADER("debug-log", 60);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        std::string message;
    };
    Config config;
};

}  // namespace taskdata

}  // namespace ai

#endif
