#ifndef SHIP_DETAILS_HPP
#define SHIP_DETAILS_HPP

#include <algorithm>
#include <cmath>
#include <comp-collect-filter.hpp>
#include <comp-combat.hpp>
#include <comp-ident.hpp>
#include <comp-turret-groups.hpp>
#include <net-shared.hpp>
#include <optional>
#include <std-inc.hpp>
#include <world-def.hpp>

/**
 * Data of a single ship for its info window which is not part of the
 * synchronised components. Shared between server and client.
 *
 * The client subscribes to the ship which is shown (SUB_SHIP_DETAILS, an
 * invalid id ends it). While the map is open, the server periodically sends
 * the details (UPD_SHIP_DETAILS).
 */
namespace shipdetails
{

enum class TaskKind : uint8_t
{
    Idle,
    UniversePatrol,
    SectorPatrol,
    Patrol,
    Goto,
    Collect,
    Follow,
    Attack,
    Hunt,
    Escort,
    SectorMine,
    SectorCollect,
    Mine,
    Defend,
    Flee,
    SectorSalvage,
    Salvage,
    SectorRepair,
    Repair,
    SectorResupply,
    Resupply,
    Other,
    Count,
};

/** Can be selected by the player, all others need more settings */
constexpr std::array kDefaultTaskKinds = {
    TaskKind::Idle,
    TaskKind::SectorPatrol,
    TaskKind::UniversePatrol,
    TaskKind::SectorMine,
    TaskKind::SectorSalvage,
    TaskKind::SectorCollect,
    TaskKind::SectorRepair,
    TaskKind::SectorResupply,
    TaskKind::Hunt,
};

inline bool isDefaultTaskKind(TaskKind kind)
{
    return std::ranges::find(kDefaultTaskKinds, kind)
           != kDefaultTaskKinds.end();
}

/** All settings of a default task, each kind only uses some of them */
struct TaskSettings
{
    static constexpr float kMaxRadius = 1e6f;
    static constexpr float kMinPosError = 10.0f;
    static constexpr float kMaxPosError = 2000.0f;

    TaskKind kind = TaskKind::Idle;
    ecs::AttackTactics tactics = ecs::AttackTactics::HitAndRun;
    float radius = 0.0f;      // of the work area, 0: whole sector [m]
    bool recenter = true;     // to the ship, else the last center is kept
    float posError = 100.0f;  // a waypoint is reached at this distance [m]
    GenericHandle item = GenericHandle::Invalid();  // Invalid: all
    // Without an own filter the one of the ship is used
    bool ownFilter = false;
    ecs::CollectFilter filter;  // only the items
    bool fuel = true;           // is delivered

    static bool hasTactics(TaskKind kind)
    {
        return kind == TaskKind::Hunt;
    }
    static bool hasRadius(TaskKind kind)
    {
        return kind == TaskKind::SectorPatrol || kind == TaskKind::Hunt
               || kind == TaskKind::SectorMine
               || kind == TaskKind::SectorSalvage
               || kind == TaskKind::SectorCollect
               || kind == TaskKind::SectorRepair
               || kind == TaskKind::SectorResupply;
    }
    static bool hasPosError(TaskKind kind)
    {
        return kind == TaskKind::SectorPatrol
               || kind == TaskKind::UniversePatrol;
    }
    static bool hasItem(TaskKind kind)
    {
        return kind == TaskKind::SectorMine;
    }
    static bool hasFilter(TaskKind kind)
    {
        return kind == TaskKind::SectorCollect;
    }
    static bool hasSupplies(TaskKind kind)
    {
        return kind == TaskKind::SectorResupply;
    }
    bool isValid() const
    {
        return isDefaultTaskKind(kind)
               && tactics <= ecs::AttackTactics::Broadside
               && std::isfinite(radius) && radius >= 0.0f
               && radius <= kMaxRadius && std::isfinite(posError)
               && posError >= kMinPosError && posError <= kMaxPosError;
    }
};

#define SER_TASK_SETTINGS                                                      \
    S1b(o.kind);                                                               \
    S1b(o.tactics);                                                            \
    S4b(o.radius);                                                             \
    S1b(o.recenter);                                                           \
    S4b(o.posError);                                                           \
    SOBJ(o.item);                                                              \
    S1b(o.ownFilter);                                                          \
    SOBJ(o.filter);                                                            \
    S1b(o.fuel);
EXT_SER(TaskSettings, SER_TASK_SETTINGS)
EXT_DES(TaskSettings, SER_TASK_SETTINGS)

struct Task
{
    TaskKind kind = TaskKind::Idle;
    ecs::EntityId target = ecs::EntityId::Invalid();
    std::optional<def::SectorCoords> pos;
};

constexpr size_t kMaxTasks = 24;
constexpr size_t kMaxNameLength = 64;
constexpr size_t kMaxModules = 128;

struct Details
{
    ecs::EntityId ship;
    string faction;         // name, empty without faction
    bool autopilot = true;  // false: the player steers, the tasks wait
    Task defaultTask;
    TaskSettings defaultSettings;
    std::array<ecs::TurretGroup, ecs::TurretGroups::kMaxGroups> groups;
    // Group of each turret, same index as Hull::modules. Can be shorter, all
    // others are in the first group.
    std::vector<uint8_t> turretGroups;
    ecs::CollectFilter collectFilter;
    ecs::Combat combat;
    std::vector<Task> tasks;  // in the order of execution
    uint16_t numTasks = 0;    // also the ones which did not fit into the list
};

constexpr uint8_t kHasTarget = 0x80;
constexpr uint8_t kHasPos = 0x40;

template <typename S> void writeTask(S& ser, const Task& task)
{
    const bool hasTarget = task.target != ecs::EntityId::Invalid();
    ser.value1b((uint8_t)((uint8_t)task.kind | (hasTarget ? kHasTarget : 0)
                          | (task.pos ? kHasPos : 0)));
    if (hasTarget)
    {
        ser.object(task.target);
    }
    if (task.pos)
    {
        ser.object(*task.pos);
    }
}

/** False if the data is not valid */
template <typename D> bool readTask(D& des, Task& task)
{
    uint8_t kind = 0;
    des.value1b(kind);
    task = {};
    if (kind & kHasTarget)
    {
        des.object(task.target);
    }
    if (kind & kHasPos)
    {
        des.object(task.pos.emplace());
    }
    kind &= ~(kHasTarget | kHasPos);
    task.kind = (TaskKind)kind;
    return kind < (uint8_t)TaskKind::Count;
}

template <typename S> void write(S& ser, const Details& details)
{
    const string faction = details.faction.substr(0, kMaxNameLength);
    const size_t num = std::min(details.tasks.size(), kMaxTasks);
    ser.object(details.ship);
    ser.text1b(faction, kMaxNameLength);
    ser.value1b((uint8_t)details.autopilot);
    writeTask(ser, details.defaultTask);
    ser.object(details.defaultSettings);
    for (const auto& group : details.groups)
    {
        ser.object(group);
    }
    const size_t numModules =
        std::min(details.turretGroups.size(), kMaxModules);
    ser.value1b((uint8_t)numModules);
    for (size_t i = 0; i < numModules; ++i)
    {
        ser.value1b(details.turretGroups[i]);
    }
    ser.object(details.collectFilter);
    ser.object(details.combat);
    ser.value2b((uint16_t)details.tasks.size());
    ser.value1b((uint8_t)num);
    for (size_t i = 0; i < num; ++i)
    {
        writeTask(ser, details.tasks[i]);
    }
}

/** False if the data is not valid */
template <typename D> bool read(D& des, Details& details)
{
    uint8_t autopilot = 0;
    uint8_t num = 0;
    des.object(details.ship);
    des.text1b(details.faction, kMaxNameLength);
    des.value1b(autopilot);
    details.autopilot = autopilot != 0;
    if (!readTask(des, details.defaultTask))
    {
        return false;
    }
    des.object(details.defaultSettings);
    for (auto& group : details.groups)
    {
        des.object(group);
        if (!group.isValid())
        {
            return false;
        }
    }
    uint8_t numModules = 0;
    des.value1b(numModules);
    if (numModules > kMaxModules)
    {
        return false;
    }
    details.turretGroups.assign(numModules, 0);
    for (auto& group : details.turretGroups)
    {
        des.value1b(group);
    }
    des.object(details.collectFilter);
    des.object(details.combat);
    if (!details.combat.isValid())
    {
        return false;
    }
    des.value2b(details.numTasks);
    des.value1b(num);
    if (num > kMaxTasks)
    {
        return false;
    }
    details.tasks.assign(num, {});
    for (auto& task : details.tasks)
    {
        if (!readTask(des, task))
        {
            return false;
        }
    }
    return des.adapter().error() == bitsery::ReaderError::NoError;
}

}  // namespace shipdetails

#endif
