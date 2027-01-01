#ifndef WORLD_SETUP_HPP
#define WORLD_SETUP_HPP

#include <optional>
#include <rand-gen.hpp>
#include <std-inc.hpp>
#include <world-def.hpp>
#include <yaml-cpp/yaml.h>

namespace sphys
{

/**
 * Position of one or several objects. The objects are placed relative to pos,
 * either in a line (step), on a circle (ring) or randomly (spread).
 */
struct Placement
{
    def::SectorPos sector;
    vec2 pos = vec2(0.0f, 0.0f);  // relative to the sector center
    uint32_t count = 1;
    vec2 step = vec2(0.0f, 0.0f);  // offset between two objects
    float ring = 0.0f;             // radius, objects are evenly distributed
    float spread = 0.0f;           // max. random distance
    float rot = 0.0f;              // [rad]
    bool randomRot = false;
    vec2 vel = vec2(0.0f, 0.0f);

    /** Position of the object with the given index inside of the sector */
    vec2 getPos(uint32_t idx, misc::RandGen& rand) const;
    float getRot(misc::RandGen& rand) const;
};

struct FactionSetup
{
    string id;
    string name;
    string description;
};

struct PlayerSetup
{
    string name = "Based Menu Chad";
    string faction;
};

struct ShipSetup
{
    enum class Task
    {
        Default,  // idle for the ship of the player, else UniversePatrol
        Idle,
        SectorPatrol,
        UniversePatrol,
        Patrol,  // loops through the waypoints
        Goto,    // flies to the waypoints once, one task each
    };

    string recipe;  // random if empty
    Placement place;
    bool player = false;
    string faction;  // the faction of the player for its ship, else none
    Task task = Task::Default;
    struct Waypoint
    {
        enum class Arrive
        {
            Halt,
            Flyby,
            Align,
        };
        def::SectorCoords pos;
        Arrive arrive = Arrive::Halt;
        float rot = 0.0f;      // for align [rad]
        float margin = 10.0f;  // maximum distance to pos [m]
    };
    vector<Waypoint> waypoints;
    bool turretsActive = true;
    vector<std::pair<string, uint32_t>> cargo;  // item, quantity
};

struct AsteroidSetup
{
    string type;  // random if empty
    Placement place;
    float rotVel = 0.0f;  // [rad/s]
};

struct ItemSetup
{
    string item;
    uint32_t quantity = 1;
    Placement place;
};

/**
 * Exactly defined content of a new world, read from its config.yaml:
 *
 * factions:
 *   - {id: Chads, name: Space Chads, description: ...}
 * player: {name: Test Pilot, faction: Chads}
 * spawn:
 *   ships:
 *     - recipe: Mining Bee
 *       player: true
 *       faction: Chads
 *       task: idle | sector-patrol | universe-patrol | patrol | goto
 *       waypoints: [[0, 0], {sector: [1, 0], pos: [0, 0], arrive: flyby}]
 *         arrive: halt (default) | flyby | align (with rot: degrees)
 *         margin: maximum distance to the waypoint, default 10
 *       turrets: active | off
 *       cargo: {Iron Ore: 100}
 *   asteroids:
 *     - {type: Small Asteroid 1, rot-vel: 10}
 *   items:
 *     - {item: Iron Ore, quantity: 5}
 *
 * All objects have the placement: sector: [x, y], pos: [x, y], count,
 * step: [x, y], ring, spread, rot (degrees or "random"), vel: [x, y]
 */
struct WorldSetup
{
    vector<FactionSetup> factions;
    PlayerSetup player;
    vector<ShipSetup> ships;
    vector<AsteroidSetup> asteroids;
    vector<ItemSetup> items;

    bool hasObjects() const
    {
        return !ships.empty() || !asteroids.empty() || !items.empty();
    }

    /** Throws std::runtime_error with the reason if the setup is invalid */
    static WorldSetup fromYaml(const YAML::Node& root);
};

}  // namespace sphys

#endif
