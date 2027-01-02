#ifndef TASK_DATA_HPP
#define TASK_DATA_HPP

#include <cmath>
#include <comp-phy.hpp>
#include <lib-item.hpp>
#include <memory>
#include <pool-objects.hpp>
#include <std-inc.hpp>
#include <target-tracker.hpp>
#include <task.hpp>
#include <world-def.hpp>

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
/** Limits a task to a part of a sector */
struct WorkArea
{
    float radius = 0.0f;  // 0: the whole sector of the ship [m]
    def::SectorCoords center = {{0, 0}};

    bool isLimited() const
    {
        return radius > 0.0f;
    }
    /** In the space of the sector of the ship */
    vec2 getCenter(TaskFunArgs* args) const;
    bool contains(TaskFunArgs* args, const vec2& pos) const;
    /** If there is nothing to do: flies back to the area, or stops */
    void wait(TaskFunArgs* args) const;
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
    TaskProgress getProgress(TaskFunArgs* args) const;
    void makeRandomPos(TaskFunArgs* args);

    struct Config
    {
        float allowedPosError = 100.0f;
        float allowedRotError = M_PIf;
    };
    struct State
    {
        uint32_t numTargets = 0;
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
    TaskProgress getProgress(TaskFunArgs* args) const;
    void makeRandomPos(TaskFunArgs* args);

    struct Config
    {
        float allowedPosError = 100.0f;
        float allowedRotError = M_PIf;
        WorkArea area;
    };
    struct State
    {
        uint32_t numTargets = 0;
        def::SectorCoords randomPos = {{0, 0}};
        bool initialized = false;
    };
    Config config;
    State state;
};

struct Patrol
{
    TASK_HEADER("patrol", 600);
    TaskFunResult function(TaskFunArgs* args);
    TaskProgress getProgress(TaskFunArgs* args) const;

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
    TaskProgress getProgress(TaskFunArgs* args) const;

    struct Config
    {
        Waypoint target;
    };
    Config config;
};

/**
 * Flies to an item of the item pool and puts it into the storage. Aborted if
 * the item does not exist anymore, if not a single piece of it fits or if it
 * belongs to somebody else, see opool::ItemClaim.
 */
struct CollectItem
{
    TASK_HEADER("collect-item", 60);
    TaskFunResult function(TaskFunArgs* args);
    TaskProgress getProgress(TaskFunArgs* args) const;

    struct Config
    {
        uint32_t sectorId;  // of the item
        GenericHandle32 item = GenericHandle32::Invalid();
        def::SectorCoords pos;  // last known position
    };
    /** Current data of an item */
    struct ItemInfo
    {
        bool exists = true;
        vec2 pos;
        gobj::ItemHandle type = gobj::ItemHandle::Invalid();
        opool::ItemClaim claim;
    };
    struct State
    {
        // Answer to the last request, only for items in other sectors
        std::shared_ptr<ItemInfo> remote;
    };
    Config config;
    State state;

  private:
    static ItemInfo readItem(world::Sector* sector, GenericHandle32 handle);
    /** Items in other sectors can only be read between the updates */
    std::optional<ItemInfo> requestRemoteItem(TaskFunArgs* args);
};

/**
 * Keeps the distance to another entity until it does not exist anymore. The
 * flying is done by sysMoveCtrl (MoveMode::Follow).
 */
struct Follow
{
    TASK_HEADER("follow", 60);
    TaskFunResult function(TaskFunArgs* args);

    struct Config
    {
        ecs::EntityId target;
        float margin = 20.0f;  // between the colliders [m]
    };
    struct State
    {
        // Between the centers, calculated once
        std::optional<float> dist;
        TargetTracker tracker;
    };
    Config config;
    State state;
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
