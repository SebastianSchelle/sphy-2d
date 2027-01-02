#ifndef LIB_RACE_HPP
#define LIB_RACE_HPP

#include <drone-def.hpp>
#include <item-lib.hpp>
#include <lib-textures.hpp>
#include <std-inc.hpp>

namespace gobj
{

/** Hulls, modules, ship recipes and station parts belong to a race, `race`
 * in their YAML. Everything can use the modules of other races. */
struct Race
{
    string name;
    string description;
    /** The drones of all races are the same, only their images are different.
     * From drone-skins in the YAML, invalid: default image of the drone */
    vector<TexturesHandle> droneSkins =
        vector<TexturesHandle>((size_t)def::DroneType::NumDroneTypes,
                               TexturesHandle::Invalid());

    /** @param node  name of the textures for each def::DroneType */
    void readDroneSkins(const YAML::Node& node,
                        const con::ItemLib<gobj::Textures>& texturesLib);

    static Race fromYaml(const YAML::Node& node);
};

using RaceHandle = typename con::ItemLib<Race>::Handle;

/** Race of an object from its YAML, invalid if it does not have one */
RaceHandle readRace(const YAML::Node& node, const con::ItemLib<Race>& raceLib);

}  // namespace gobj

EXT_FMT(gobj::Race, "(name: {}, description: {})", o.name, o.description);

#endif  // LIB_RACE_HPP
