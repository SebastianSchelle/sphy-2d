#include "world-setup.hpp"
#include <initializer_list>
#include <stdexcept>

namespace sphys
{

namespace
{

[[noreturn]] void fail(const YAML::Node& node, const string& message)
{
    throw std::runtime_error(
        fmt::format("line {}: {}", node.Mark().line + 1, message));
}

/** Typos would otherwise silently result in a wrong world */
void checkKeys(const YAML::Node& node,
               std::initializer_list<const char*> keys,
               bool placement = false)
{
    static const std::initializer_list<const char*> placementKeys = {"sector",
                                                                     "pos",
                                                                     "count",
                                                                     "step",
                                                                     "ring",
                                                                     "spread",
                                                                     "rot",
                                                                     "vel"};
    if (!node.IsMap())
    {
        fail(node, "expected a map");
    }
    const auto contains = [](const auto& list, const string& key)
    { return std::find(list.begin(), list.end(), key) != list.end(); };
    for (const auto& entry : node)
    {
        const string key = entry.first.as<string>();
        if (!contains(keys, key)
            && !(placement && contains(placementKeys, key)))
        {
            fail(entry.first, "unknown key " + key);
        }
    }
}

template <class T>
void read(const YAML::Node& node, const char* key, T& value)
{
    if (const YAML::Node child = node[key])
    {
        try
        {
            value = child.as<T>();
        }
        catch (const YAML::Exception&)
        {
            fail(child, string("invalid value for ") + key);
        }
    }
}

template <class T> std::pair<T, T> toPair(const YAML::Node& node)
{
    if (!node.IsSequence() || node.size() != 2)
    {
        fail(node, "expected [x, y]");
    }
    try
    {
        return {node[0].as<T>(), node[1].as<T>()};
    }
    catch (const YAML::Exception&)
    {
        fail(node, "expected [x, y]");
    }
}

void readVec(const YAML::Node& node, const char* key, vec2& value)
{
    if (const YAML::Node child = node[key])
    {
        const auto [x, y] = toPair<float>(child);
        value = vec2(x, y);
    }
}

void readSector(const YAML::Node& node, def::SectorPos& value)
{
    if (const YAML::Node child = node["sector"])
    {
        const auto [x, y] = toPair<uint32_t>(child);
        value = {.x = x, .y = y};
    }
}

Placement readPlacement(const YAML::Node& node)
{
    Placement place;
    readSector(node, place.sector);
    readVec(node, "pos", place.pos);
    read(node, "count", place.count);
    readVec(node, "step", place.step);
    read(node, "ring", place.ring);
    read(node, "spread", place.spread);
    readVec(node, "vel", place.vel);
    if (const YAML::Node rot = node["rot"])
    {
        if (rot.IsScalar() && rot.Scalar() == "random")
        {
            place.randomRot = true;
        }
        else
        {
            float deg = 0.0f;
            read(node, "rot", deg);
            place.rot = smath::degToRad(deg);
        }
    }
    return place;
}

void forEach(const YAML::Node& list,
             const std::function<void(const YAML::Node&)>& clb)
{
    if (!list || list.IsNull())
    {
        return;
    }
    if (!list.IsSequence())
    {
        fail(list, "expected a list");
    }
    for (const auto& node : list)
    {
        clb(node);
    }
}

ShipSetup::Task readTask(const YAML::Node& node)
{
    const string task = node.as<string>();
    if (task == "idle")
    {
        return ShipSetup::Task::Idle;
    }
    if (task == "sector-patrol")
    {
        return ShipSetup::Task::SectorPatrol;
    }
    if (task == "universe-patrol")
    {
        return ShipSetup::Task::UniversePatrol;
    }
    if (task == "patrol")
    {
        return ShipSetup::Task::Patrol;
    }
    if (task == "goto")
    {
        return ShipSetup::Task::Goto;
    }
    if (task == "hunt")
    {
        return ShipSetup::Task::Hunt;
    }
    if (task == "sector-mine")
    {
        return ShipSetup::Task::SectorMine;
    }
    if (task == "sector-salvage")
    {
        return ShipSetup::Task::SectorSalvage;
    }
    if (task == "sector-resupply")
    {
        return ShipSetup::Task::SectorResupply;
    }
    if (task == "sector-collect")
    {
        return ShipSetup::Task::SectorCollect;
    }
    fail(node, "unknown task " + task);
}

/** Value of an enum, the names are written as sector-mine for SectorMine */
template <class T>
void readEnum(const YAML::Node& node,
              const char* key,
              T& value,
              std::initializer_list<std::pair<const char*, T>> names)
{
    string name;
    read(node, key, name);
    if (!node[key])
    {
        return;
    }
    for (const auto& [valueName, val] : names)
    {
        if (name == valueName)
        {
            value = val;
            return;
        }
    }
    fail(node[key], string("unknown ") + key + " " + name);
}

void readArrive(const YAML::Node& node, ShipSetup::Waypoint& waypoint)
{
    using Arrive = ShipSetup::Waypoint::Arrive;
    string arrive = "halt";
    read(node, "arrive", arrive);
    if (arrive == "flyby")
    {
        waypoint.arrive = Arrive::Flyby;
    }
    else if (arrive == "align")
    {
        waypoint.arrive = Arrive::Align;
    }
    else if (arrive != "halt")
    {
        fail(node, "arrive can be halt, flyby or align");
    }
    if ((waypoint.arrive == Arrive::Align) != bool(node["rot"]))
    {
        fail(node, "arrive: align and rot need each other");
    }
    float degrees = 0.0f;
    read(node, "rot", degrees);
    waypoint.rot = smath::degToRad(degrees);
    read(node, "margin", waypoint.margin);
    if (!(waypoint.margin >= 0.5f))
    {
        fail(node, "margin has to be at least 0.5");
    }
}

ShipSetup readShipData(const YAML::Node& node);

ShipSetup readSubordinate(const YAML::Node& node)
{
    using ecs::EscortBehaviour;
    using ecs::Occupation;
    checkKeys(node,
              {"recipe",
               "role",
               "length",
               "count",
               "occupation",
               "behaviour",
               "turrets",
               "hull",
               "shield",
               "fuel",
               "cargo",
               "drones",
               "tactics",
               "subordinates"});
    ShipSetup ship = readShipData(node);
    if (ship.recipe.empty() && !node["role"] && !node["length"])
    {
        fail(node, "subordinates need a recipe, role or length");
    }
    readEnum(node,
             "occupation",
             ship.occupation,
             {{"escort", Occupation::Escort},
              {"idle", Occupation::Idle},
              {"sector-mine", Occupation::SectorMine},
              {"sector-salvage", Occupation::SectorSalvage},
              {"sector-resupply", Occupation::SectorResupply},
              {"sector-collect", Occupation::SectorCollect},
              {"sector-patrol", Occupation::SectorPatrol},
              {"hunt", Occupation::Hunt}});
    readEnum(node,
             "behaviour",
             ship.behaviour,
             {{"hold", EscortBehaviour::Hold},
              {"defend", EscortBehaviour::Defend},
              {"intercept", EscortBehaviour::Intercept}});
    if (node["behaviour"] && ship.occupation != Occupation::Escort)
    {
        fail(node, "only escorts have a behaviour");
    }
    return ship;
}

void readSubordinates(const YAML::Node& node, ShipSetup& ship)
{
    using def::FormationType;
    checkKeys(node, {"formation", "margin", "max-dist", "ships"});
    readEnum(node,
             "formation",
             ship.formation,
             {{"wedge", FormationType::Wedge},
              {"column", FormationType::Column},
              {"line", FormationType::Line}});
    read(node, "margin", ship.formationMargin);
    if (!(ship.formationMargin >= 0.0f))
    {
        fail(node, "margin can not be negative");
    }
    read(node, "max-dist", ship.formationMaxDist);
    if (!(ship.formationMaxDist > 0.0f))
    {
        fail(node, "max-dist has to be positive");
    }
    forEach(node["ships"],
            [&ship](const YAML::Node& sub)
            { ship.subordinates.push_back(readSubordinate(sub)); });
    if (ship.subordinates.empty())
    {
        fail(node, "subordinates without ships");
    }
}

ShipSetup readShip(const YAML::Node& node)
{
    checkKeys(node,
              {"recipe",
               "role",
               "length",
               "player",
               "faction",
               "task",
               "wreck",
               "waypoints",
               "turrets",
               "hull",
               "shield",
               "fuel",
               "cargo",
               "drones",
               "tactics",
               "subordinates"},
              true);
    return readShipData(node);
}

/** The keys have to be checked before */
ShipSetup readShipData(const YAML::Node& node)
{
    ShipSetup ship;
    ship.place = readPlacement(node);
    read(node, "recipe", ship.recipe);
    if (!ship.recipe.empty() && (node["role"] || node["length"]))
    {
        fail(node, "role and length are only for random ships");
    }
    readEnum(node,
             "role",
             ship.random.role,
             {{"any", RandomShipSetup::Role::Any},
              {"combat", RandomShipSetup::Role::Combat}});
    readVec(node, "length", ship.random.length);
    if (!(ship.random.length.x <= ship.random.length.y))
    {
        fail(node, "length has to be [min, max]");
    }
    read(node, "player", ship.player);
    read(node, "faction", ship.faction);
    if (ship.player && ship.place.count != 1)
    {
        fail(node, "the player can only have one ship");
    }
    read(node, "wreck", ship.wreck);
    if (ship.wreck && (ship.player || node["task"] || node["subordinates"]))
    {
        fail(node, "a wreck has no player, task or subordinates");
    }
    if (const YAML::Node task = node["task"])
    {
        ship.task = readTask(task);
    }
    forEach(node["waypoints"],
            [&ship](const YAML::Node& wp)
            {
                // Short form [x, y] is in the sector of the ship
                ShipSetup::Waypoint waypoint;
                auto& coords = waypoint.pos;
                coords.pos = ship.place.sector;
                if (wp.IsMap())
                {
                    checkKeys(wp, {"sector", "pos", "arrive", "rot", "margin"});
                    readArrive(wp, waypoint);
                    readSector(wp, coords.pos);
                    readVec(wp, "pos", coords.sectorPos);
                }
                else
                {
                    const auto [x, y] = toPair<float>(wp);
                    coords.sectorPos = vec2(x, y);
                }
                ship.waypoints.push_back(waypoint);
            });
    const bool needsWaypoints = ship.task == ShipSetup::Task::Patrol
                                || ship.task == ShipSetup::Task::Goto;
    if (needsWaypoints == ship.waypoints.empty())
    {
        fail(node, "task patrol or goto and waypoints need each other");
    }
    read(node, "hull", ship.hull);
    read(node, "shield", ship.shield);
    if (ship.hull <= 0.0f || ship.hull > 1.0f || ship.shield < 0.0f
        || ship.shield > 1.0f)
    {
        fail(node, "hull has to be > 0 and <= 1, shield 0..1");
    }
    if (node["fuel"])
    {
        read(node, "fuel", ship.fuel.emplace());
        if (!(*ship.fuel >= 0.0f && *ship.fuel <= 1.0f))
        {
            fail(node, "fuel has to be 0..1");
        }
    }
    if (const YAML::Node turrets = node["turrets"])
    {
        const string mode = turrets.as<string>();
        if (mode == "player")
        {
            ship.turrets = ShipSetup::Turrets::Player;
        }
        else if (mode == "off")
        {
            ship.turrets = ShipSetup::Turrets::Off;
        }
        else if (mode != "active")
        {
            fail(turrets, "turrets can be active, player or off");
        }
    }
    readEnum(node,
             "tactics",
             ship.tactics,
             {{"hit-and-run", ecs::AttackTactics::HitAndRun},
              {"strafe", ecs::AttackTactics::Strafe},
              {"keep-range", ecs::AttackTactics::KeepRange},
              {"broadside", ecs::AttackTactics::Broadside}});
    if (const YAML::Node cargo = node["cargo"]; cargo && cargo.IsScalar())
    {
        read(node, "cargo", ship.randomCargo);
    }
    else if (cargo)
    {
        if (!cargo.IsMap())
        {
            fail(cargo, "expected a map of items and quantities");
        }
        for (const auto& entry : cargo)
        {
            const string item = entry.first.as<string>();
            uint32_t quantity = 0;
            read(cargo, item.c_str(), quantity);
            ship.cargo.emplace_back(item, quantity);
        }
    }
    if (const YAML::Node drones = node["drones"])
    {
        if (!drones.IsMap())
        {
            fail(drones, "expected a map of drones and quantities");
        }
        ship.drones.emplace();
        for (const auto& entry : drones)
        {
            const string drone = entry.first.as<string>();
            uint32_t quantity = 0;
            read(drones, drone.c_str(), quantity);
            ship.drones->emplace_back(drone, quantity);
        }
    }
    if (const YAML::Node subordinates = node["subordinates"])
    {
        readSubordinates(subordinates, ship);
    }
    return ship;
}

}  // namespace

vec2 Placement::getPos(uint32_t idx, misc::RandGen& rand) const
{
    vec2 res = pos + step * (float)idx;
    if (ring > 0.0f)
    {
        const float angle = 2.0f * M_PIf * (float)idx / (float)count;
        res += ring * vec2(-sinf(angle), cosf(angle));
    }
    if (spread > 0.0f)
    {
        // sqrt: evenly distributed on the area
        const float dist = spread * sqrtf(rand.float_range(0.0f, 1.0f));
        const float angle = rand.float_range(0.0f, 2.0f * M_PIf);
        res += dist * vec2(cosf(angle), sinf(angle));
    }
    return res;
}

float Placement::getRot(misc::RandGen& rand) const
{
    return randomRot ? rand.float_range(0.0f, 2.0f * M_PIf) : rot;
}

WorldSetup WorldSetup::fromYaml(const YAML::Node& root)
{
    WorldSetup setup;
    if (const YAML::Node seed = root["seed"]; seed && seed.IsMap())
    {
        string value;
        read(seed, "world-gen", value);
        setup.randomSeed = value == "random";
    }
    forEach(root["factions"],
            [&setup](const YAML::Node& node)
            {
                checkKeys(node, {"id", "name", "description", "race"});
                FactionSetup faction;
                read(node, "id", faction.id);
                if (faction.id.empty())
                {
                    fail(node, "faction without id");
                }
                read(node, "race", faction.race);
                faction.name = faction.race.empty() ? faction.id : "";
                read(node, "name", faction.name);
                read(node, "description", faction.description);
                setup.factions.push_back(faction);
            });
    if (const YAML::Node player = root["player"])
    {
        checkKeys(player, {"name", "faction"});
        read(player, "name", setup.player.name);
        read(player, "faction", setup.player.faction);
    }
    const YAML::Node spawn = root["spawn"];
    if (!spawn)
    {
        return setup;
    }
    checkKeys(spawn, {"ships", "asteroids", "items"});
    bool hasPlayer = false;
    forEach(spawn["ships"],
            [&](const YAML::Node& node)
            {
                setup.ships.push_back(readShip(node));
                if (setup.ships.back().player)
                {
                    if (hasPlayer)
                    {
                        fail(node, "the player can only have one ship");
                    }
                    hasPlayer = true;
                }
            });
    forEach(spawn["asteroids"],
            [&setup](const YAML::Node& node)
            {
                checkKeys(node, {"type", "rot-vel"}, true);
                AsteroidSetup asteroid;
                asteroid.place = readPlacement(node);
                read(node, "type", asteroid.type);
                float degPerSec = 0.0f;
                read(node, "rot-vel", degPerSec);
                asteroid.rotVel = smath::degToRad(degPerSec);
                setup.asteroids.push_back(asteroid);
            });
    forEach(spawn["items"],
            [&setup](const YAML::Node& node)
            {
                checkKeys(node, {"item", "quantity"}, true);
                ItemSetup item;
                item.place = readPlacement(node);
                read(node, "item", item.item);
                read(node, "quantity", item.quantity);
                if (item.item.empty())
                {
                    fail(node, "missing item name");
                }
                setup.items.push_back(item);
            });
    return setup;
}

}  // namespace sphys
