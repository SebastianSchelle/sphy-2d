#ifndef LIB_RACE_HPP
#define LIB_RACE_HPP

#include <item-lib.hpp>
#include <std-inc.hpp>

namespace gobj
{

/** Hulls, modules, ship recipes and station parts belong to a race, `race`
 * in their YAML. Everything can use the modules of other races. */
struct Race
{
    string name;
    string description;

    static Race fromYaml(const YAML::Node& node);
};

using RaceHandle = typename con::ItemLib<Race>::Handle;

/** Race of an object from its YAML, invalid if it does not have one */
RaceHandle readRace(const YAML::Node& node, const con::ItemLib<Race>& raceLib);

}  // namespace gobj

EXT_FMT(gobj::Race, "(name: {}, description: {})", o.name, o.description);

#endif  // LIB_RACE_HPP
