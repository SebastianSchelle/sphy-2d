#include <lib-race.hpp>

namespace gobj
{

Race Race::fromYaml(const YAML::Node& node)
{
    Race race;
    TRY_YAML_DICT(race.name, node["name"], "");
    TRY_YAML_DICT(race.description, node["description"], "");
    return race;
}

RaceHandle readRace(const YAML::Node& node, const con::ItemLib<Race>& raceLib)
{
    string name;
    TRY_YAML_DICT(name, node["race"], "");
    if (name.empty())
    {
        return RaceHandle::Invalid();
    }
    const auto handle = raceLib.getHandle(name);
    if (!handle.isValid())
    {
        LG_W("Race {} not found", name);
    }
    return handle;
}

}  // namespace gobj
