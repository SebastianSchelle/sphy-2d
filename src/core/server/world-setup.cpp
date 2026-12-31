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
    fail(node, "unknown task " + task);
}

ShipSetup readShip(const YAML::Node& node)
{
    checkKeys(node,
              {"recipe",
               "player",
               "faction",
               "task",
               "waypoints",
               "turrets",
               "cargo"},
              true);
    ShipSetup ship;
    ship.place = readPlacement(node);
    read(node, "recipe", ship.recipe);
    read(node, "player", ship.player);
    read(node, "faction", ship.faction);
    if (ship.player && ship.place.count != 1)
    {
        fail(node, "the player can only have one ship");
    }
    if (const YAML::Node task = node["task"])
    {
        ship.task = readTask(task);
    }
    forEach(node["waypoints"],
            [&ship](const YAML::Node& wp)
            {
                // Short form [x, y] is in the sector of the ship
                def::SectorCoords coords{.pos = ship.place.sector};
                if (wp.IsMap())
                {
                    checkKeys(wp, {"sector", "pos"});
                    readSector(wp, coords.pos);
                    readVec(wp, "pos", coords.sectorPos);
                }
                else
                {
                    const auto [x, y] = toPair<float>(wp);
                    coords.sectorPos = vec2(x, y);
                }
                ship.waypoints.push_back(coords);
            });
    if ((ship.task == ShipSetup::Task::Patrol) == ship.waypoints.empty())
    {
        fail(node, "task patrol and waypoints need each other");
    }
    if (const YAML::Node turrets = node["turrets"])
    {
        const string mode = turrets.as<string>();
        if (mode != "active" && mode != "off")
        {
            fail(turrets, "turrets can be active or off");
        }
        ship.turretsActive = mode == "active";
    }
    if (const YAML::Node cargo = node["cargo"])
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
    forEach(root["factions"],
            [&setup](const YAML::Node& node)
            {
                checkKeys(node, {"id", "name", "description"});
                FactionSetup faction;
                read(node, "id", faction.id);
                if (faction.id.empty())
                {
                    fail(node, "faction without id");
                }
                faction.name = faction.id;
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
