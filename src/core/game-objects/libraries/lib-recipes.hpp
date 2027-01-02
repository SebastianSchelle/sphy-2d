#ifndef LIB_RECIPES_HPP
#define LIB_RECIPES_HPP


#include "lib-drone.hpp"
#include "lib-hull.hpp"
#include "lib-modules.hpp"

namespace gobj
{


struct RecipeModuleSlot
{
    uint32_t slot;
    gobj::ModuleHandle modHandle;
};

struct ShipRecipe
{
    string name;
    string description;
    // `race` in YAML, else the one of the hull
    gobj::RaceHandle race = gobj::RaceHandle::Invalid();
    gobj::HullHandle hullHandle;
    std::vector<RecipeModuleSlot> modSlot;
    // In the hangar of a new ship, `drones` in YAML: name and quantity
    std::vector<std::pair<gobj::DroneHandle, uint32_t>> drones;

    static ShipRecipe fromYaml(const YAML::Node& node,
                               con::ItemLib<gobj::Hull>& hullLib,
                               con::ItemLib<gobj::Module>& moduleLib,
                               const con::ItemLib<gobj::Race>& raceLib,
                               const con::ItemLib<gobj::Drone>& droneLib);
};

using ShipRecipeHandle = typename con::ItemLib<ShipRecipe>::Handle;

}  // namespace gobj

#endif