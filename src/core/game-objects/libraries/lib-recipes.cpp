#include "lib-modules.hpp"
#include <lib-recipes.hpp>

namespace gobj
{

gobj::HullHandle resolveHullHandle(const string& key,
                                   const con::ItemLib<gobj::Hull>& hullLib)
{
    if (key.empty())
    {
        LG_E("Hull key is empty");
        return gobj::HullHandle::Invalid();
    }
    auto handle = hullLib.getHandle(key);
    if (!handle.isValid())
    {
        LG_E("Hull {} not found", key);
        return gobj::HullHandle::Invalid();
    }
    return handle;
}

gobj::ModuleHandle
resolveModuleHandle(const string& key,
                    const con::ItemLib<gobj::Module>& moduleLib)
{
    if (key.empty())
    {
        LG_E("Module key is empty");
        return gobj::ModuleHandle::Invalid();
    }
    auto handle = moduleLib.getHandle(key);
    if (!handle.isValid())
    {
        LG_E("Module {} not found", key);
        return gobj::ModuleHandle::Invalid();
    }
    return handle;
}

ShipRecipe ShipRecipe::fromYaml(const YAML::Node& node,
                                con::ItemLib<gobj::Hull>& hullLib,
                                con::ItemLib<gobj::Module>& moduleLib,
                                const con::ItemLib<gobj::Race>& raceLib,
                                const con::ItemLib<gobj::Drone>& droneLib)
{
    ShipRecipe recipe;
    TRY_YAML_DICT(recipe.name, node["name"], "");
    TRY_YAML_DICT(recipe.description, node["description"], "");
    string hullKey;
    TRY_YAML_DICT(hullKey, node["hull"], "");
    recipe.hullHandle = resolveHullHandle(hullKey, hullLib);
    recipe.race = readRace(node, raceLib);
    if (const auto* hull = hullLib.getItem(recipe.hullHandle);
        hull && !recipe.race.isValid())
    {
        recipe.race = hull->race;
    }
    if (node["slots"])
    {
        uint i = 0;
        for (const auto& slotNode : node["slots"])
        {
            string mod;
            string modId = slotNode.as<string>();
            if (modId == "None")
            {
                i++;
                continue;
            }
            auto handle = resolveModuleHandle(modId, moduleLib);
            recipe.modSlot.push_back({.slot = i, .modHandle = handle});
            i++;
        }
    }
    if (const auto drones = node["drones"]; drones && drones.IsMap())
    {
        for (const auto& entry : drones)
        {
            const auto name = entry.first.as<string>();
            const auto handle = droneLib.getHandle(name);
            if (!handle.isValid())
            {
                LG_E("Recipe {}: drone {} not found", recipe.name, name);
                continue;
            }
            recipe.drones.emplace_back(handle, entry.second.as<uint32_t>(0));
        }
    }
    return recipe;
}


}  // namespace gobj
