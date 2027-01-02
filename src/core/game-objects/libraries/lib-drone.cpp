#include <algorithm>
#include <lib-drone.hpp>

namespace gobj
{

Drone Drone::fromYaml(const YAML::Node& node,
                      const con::ItemLib<gobj::Textures>& texturesLib,
                      const con::ItemLib<gobj::Beam>& beamLib)
{
    Drone drone;
    TRY_YAML_DICT(drone.name, node["name"], drone.name);
    TRY_YAML_DICT(drone.description, node["description"], drone.description);
    string type(magic_enum::enum_name(drone.type));
    TRY_YAML_DICT(type, node["type"], type);
    const auto parsed = magic_enum::enum_cast<def::DroneType>(type);
    if (!parsed || *parsed == def::DroneType::NumDroneTypes)
    {
        LG_E("Drone {}: unknown type {}", drone.name, type);
    }
    else
    {
        drone.type = *parsed;
    }
    TRY_YAML_DICT(drone.volume, node["volume"], drone.volume);
    TRY_YAML_DICT(drone.maxSpeed, node["max-speed"], drone.maxSpeed);
    TRY_YAML_DICT(drone.accel, node["accel"], drone.accel);
    TRY_YAML_DICT(drone.turnRate, node["turn-rate"], drone.turnRate);
    TRY_YAML_DICT(drone.health, node["health"], drone.health);
    TRY_YAML_DICT(drone.radius, node["radius"], drone.radius);
    TRY_YAML_DICT(drone.battery, node["battery"], drone.battery);
    TRY_YAML_DICT(drone.chargeTime, node["charge-time"], drone.chargeTime);
    TRY_YAML_DICT(drone.beamExit, node["beam-exit"], drone.beamExit);
    TRY_YAML_DICT(drone.repairRate, node["repair-rate"], drone.repairRate);
    TRY_YAML_DICT(drone.cargo, node["cargo"], drone.cargo);
    drone.volume = std::max(drone.volume, 0.1f);
    drone.maxSpeed = std::max(drone.maxSpeed, 1.0f);
    drone.accel = std::max(drone.accel, 1.0f);
    drone.turnRate = std::max(drone.turnRate, 0.1f);
    drone.health = std::max(drone.health, 0.1f);
    drone.radius = std::max(drone.radius, 0.1f);
    drone.battery = std::max(drone.battery, 1.0f);
    drone.chargeTime = std::max(drone.chargeTime, 0.0f);
    drone.repairRate = std::max(drone.repairRate, 0.0f);
    drone.cargo = std::max(drone.cargo, 0.0f);
    string textures;
    TRY_YAML_DICT(textures, node["textures"], "");
    drone.textures = texturesLib.getHandle(textures);
    string beam;
    TRY_YAML_DICT(beam, node["beam"], "");
    drone.beam = beamLib.getHandle(beam);
    const bool needsBeam = def::usesBeam(drone.type);
    if (!drone.textures.isValid() || (needsBeam && !drone.beam.isValid()))
    {
        LG_E("Drone {}: textures {} or beam {} not found",
             drone.name,
             textures,
             beam);
    }
    return drone;
}

}  // namespace gobj
