#ifndef LIB_DRONE_HPP
#define LIB_DRONE_HPP

#include <drone-def.hpp>
#include <item-lib.hpp>
#include <lib-projectile.hpp>
#include <lib-textures.hpp>
#include <std-inc.hpp>
#include <yaml-cpp/yaml.h>

namespace gobj
{

/**
 * Small vehicle without modules, lives in the hangar of a ship. There is only
 * one for each def::DroneType, all races use the same ones. Its size is
 * always def::ShipClass::Drone. See opool::Drone for the ones in space.
 */
struct Drone
{
    string name;
    string description;
    def::DroneType type = def::DroneType::Mining;
    float volume = 6.0f;  // space it needs in a hangar [m^3]
    // Default, the races have own images: gobj::Race::droneSkins
    TexturesHandle textures = TexturesHandle::Invalid();
    float maxSpeed = 40.0f;    // relative to its ship or target [m/s]
    float accel = 25.0f;       // [m/s^2]
    float turnRate = 3.0f;     // [rad/s]
    float health = 30.0f;      // hit points, drones have no shield
    float radius = 1.2f;       // of the collider, a circle [m]
    float battery = 90.0f;     // lasts for this time outside [s]
    float chargeTime = 20.0f;  // in the hangar, from empty to full [s]
    BeamHandle beam = BeamHandle::Invalid();  // see def::usesBeam()
    vec2 beamExit = vec2(0.0f);               // the front is +y [m]
    float repairRate = 0.0f;                  // of repair drones [hit points/s]
    float cargo = 0.0f;  // universal storage of freight drones [m^3]

    static Drone fromYaml(const YAML::Node& node,
                          const con::ItemLib<gobj::Textures>& texturesLib,
                          const con::ItemLib<gobj::Beam>& beamLib);
};

using DroneHandle = typename con::ItemLib<Drone>::Handle;

}  // namespace gobj

#endif
