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

void Race::readDroneSkins(const YAML::Node& node,
                          const con::ItemLib<gobj::Textures>& texturesLib)
{
    for (size_t i = 0; i < droneSkins.size(); ++i)
    {
        const string type(magic_enum::enum_name((def::DroneType)i));
        string textures;
        TRY_YAML_DICT(textures, node[type], "");
        if (textures.empty())
        {
            continue;
        }
        droneSkins[i] = texturesLib.getHandle(textures);
        if (!droneSkins[i].isValid())
        {
            LG_E("Race {}: textures {} of drones not found", name, textures);
        }
    }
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
