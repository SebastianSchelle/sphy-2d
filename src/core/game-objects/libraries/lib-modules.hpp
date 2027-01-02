#ifndef LIB_MODULES_HPP
#define LIB_MODULES_HPP

#include <lib-item.hpp>
#include <lib-projectile.hpp>
#include <lib-race.hpp>
#include <lib-sfx.hpp>
#include <lib-textures.hpp>
#include <magic_enum/magic_enum.hpp>
#include <ship-def.hpp>
#include <std-inc.hpp>
#include <turret-def.hpp>
#include <yaml-cpp/yaml.h>

namespace gobj
{

enum class ModuleSlotType : uint8_t
{
    ThrusterMainS_Common,
    ThrusterMainM_Common,
    ThrusterMainL_Common,
    ThrusterManeuverS_Common,
    ThrusterManeuverM_Common,
    ThrusterManeuverL_Common,
    // 6..8 were internal slots, now see Hull::internalVolume. The numbers are
    // part of savegames.
    RoofS_Common = 9,
    RoofM_Common,
    RoofL_Common,
    BayS_Common,
    BayM_Common,
    BayL_Common,
    BayXL_Common,
    NumSlotTypes
};

constexpr int8_t
    ModuleSlotZOffset[static_cast<size_t>(ModuleSlotType::NumSlotTypes)] = {
        -5,  // ThrusterMainS_Common
        -5,  // ThrusterMainM_Common
        -5,  // ThrusterMainL_Common
        -5,  // ThrusterManeuverS_Common
        -5,  // ThrusterManeuverM_Common
        -5,  // ThrusterManeuverL_Common
        0,   // not used
        0,   // not used
        0,   // not used
        5,   // RoofS_Common
        5,   // RoofM_Common
        5,   // RoofL_Common
        -5,  // BayS_Common
        -5,  // BayM_Common
        -5,  // BayL_Common
        -5,  // BayXL_Common
};

inline bool moduleSlotTypeHasAngleLimits(ModuleSlotType type)
{
    switch (type)
    {
        case ModuleSlotType::RoofS_Common:
        case ModuleSlotType::RoofM_Common:
        case ModuleSlotType::RoofL_Common:
        case ModuleSlotType::BayS_Common:
        case ModuleSlotType::BayM_Common:
        case ModuleSlotType::BayL_Common:
        case ModuleSlotType::BayXL_Common:
            return true;
        default:
            return false;
    }
}

struct ModuleSlot
{
    ModuleSlotType type;
    vec2 pos;
    float rot;
    /** Rotation limits of the turret [rad], roof and bay slots only. Relative
     * to its rest direction: the front of a roof slot, the outer side of a bay.
     * -pi <= minAngle <= 0 <= maxAngle <= pi */
    float minAngle = -M_PIf;
    float maxAngle = M_PIf;
};

enum class ModuleType : uint8_t
{
    None,
    MainThruster,
    ManeuverThruster,
    Storage,
    Hangar,
    Turret,
    Collector,
    DroneLauncher,  // small hangar on a turret slot, only for drones
};

namespace mdata
{

/** Appearance of the fire of a thruster, it is ejected to local -y */
struct ThrusterFire
{
    vec2 exhaust = vec2(0.0f);    // relative to the center of the module [m]
    uint32_t color = 0xff3c96ff;  // ABGR, alpha is the brightness
    float width = 1.0f;           // [m]
    float length = 5.0f;          // at full thrust [m]
    static ThrusterFire fromYaml(const YAML::Node& node);
};
struct MainThruster
{
    float maxThrust;
    ThrusterFire fire;
    SfxRef sfxThrust;  // loop, the volume depends on the thrust
    static MainThruster fromYaml(const YAML::Node& node,
                                 const con::ItemLib<gobj::Sfx>& sfxLib);
};
struct ManeuverThruster
{
    float maxThrust;
    ThrusterFire fire;
    SfxRef sfxThrust;  // loop, the volume depends on the thrust
    static ManeuverThruster fromYaml(const YAML::Node& node,
                                     const con::ItemLib<gobj::Sfx>& sfxLib);
};
struct Storage
{
    float volume[static_cast<size_t>(gobj::ItemStorageType::NumStorageTypes)];
    static Storage fromYaml(const YAML::Node& node);
};
/**
 * Hangar bay or drone launcher, both have one launch slot. Vehicles start
 * there, fly away from the ship in a straight line and return the same way.
 * Their systems and colliders are off until they are at the outer end.
 */
struct Hangar
{
    def::ShipClass maxShipClass = def::ShipClass::Drone;
    float hangarSpace = 0.0f;  // [m^3]
    // Start of the way in the space of the slot, +x is the outer side of a bay
    // and the direction of the way. Drone launchers: always the center, to the
    // nearest side of the ship [m]
    vec2 launchFrom = vec2(0.0f);
    float launchDistance = 8.0f;  // outer end of the way, to the hull [m]
    // The way is below the ship, above it for drone launchers
    bool isBay = true;

    static Hangar fromYaml(const YAML::Node& node);
};
struct Collector
{
    float spd = 0.5f;
    BeamHandle beam;
    static Collector fromYaml(const YAML::Node& node, con::ItemLib<gobj::Beam>& beamLib);
};
/** Fire and smoke at the barrel exit for each shot, "muzzle" in YAML */
struct MuzzleFire
{
    uint32_t fireColor = 0xff3c96ff;   // ABGR, alpha is the brightness
    float fireWidth = 1.0f;            // [m]
    float fireLength = 5.0f;           // [m], 0: no fire
    uint32_t smokeColor = 0x80a0a0a0;  // ABGR, alpha is the opacity
    float smokeSize = 2.5f;            // of the cloud [m], 0: no smoke
    static MuzzleFire fromYaml(const YAML::Node& node);
};
struct Turret
{
    struct ProjectileData
    {
        float exitSpeed = 1000.0f;
        float reloadTime = 1.0f;
        ProjectileHandle projectile = ProjectileHandle::Invalid();
    };
    struct LaserData
    {
        float onTime = 1.0f;
        float offTime = 1.0f;
        BeamHandle beam = BeamHandle::Invalid();
    };
    struct ArcData
    {
        float dps = 1.0f;
        float arcAngle = 10.0f;
        float arcLength = 1000.0f;
        uint32_t arcColor = 0xFFFFFFFF;
    };
    struct MissileData
    {
        MissileHandle missile = MissileHandle::Invalid();
    };
    struct RailgunData
    {
        float exitSpeed = 1000.0f;
        ProjectileHandle projectile = ProjectileHandle::Invalid();
    };
    typedef std::variant<ProjectileData,
                         LaserData,
                         ArcData,
                         MissileData,
                         RailgunData>
        TurretData;
    TurretData data = ProjectileData{};
    def::TurretType type = def::TurretType::Projectile;
    uint8_t numBarrels = 1;
    vector<vec2> barrelExits;
    float rotSpeed = 1.0f;
    bool pointDefense = false;  // shoots at drones first
    // Where it sits on the module, for turrets in bays: position of the
    // rotation center [m] and direction of the angle 0 [rad], in the space of
    // the slot. `turret-offset` and `turret-rot` in YAML
    vec2 offset = vec2(0.0f);
    float rot = 0.0f;
    float range = 1.0f;
    // Sounds, all optional. Beams use on and off, all others fire. The
    // constant sound of a beam is defined in Beam.
    SfxRef sfxFire;
    SfxRef sfxOn;
    SfxRef sfxOff;
    MuzzleFire muzzle;  // not used by beams
    static Turret fromYaml(
        const YAML::Node& node,
        con::ItemLib<gobj::Projectile>& projectileLib,
        con::ItemLib<gobj::Missile>& missileLib,
        con::ItemLib<gobj::Beam>& beamLib,
        const con::ItemLib<gobj::Sfx>& sfxLib);
};
using Data =
    std::variant<MainThruster, ManeuverThruster, Storage, Hangar, Collector, Turret>;

}  // namespace mdata

struct Module
{
    string name;
    string description;
    RaceHandle race = RaceHandle::Invalid();
    ModuleSlotType slotType;
    TexturesHandle textures = TexturesHandle::Invalid();
    // Do not rotate with a turret, both are optional. The lower one is drawn
    // below the other textures, the upper one above them.
    TexturesHandle texturesBase = TexturesHandle::Invalid();
    TexturesHandle texturesTop = TexturesHandle::Invalid();
    ModuleType type;
    float mass;
    mdata::Data data;

    /** Position and direction on the ship, also see mdata::Turret::offset */
    struct Mount
    {
        vec2 pos;
        float rot;
    };
    Mount calcMount(const ModuleSlot& slot) const;
    /** Of the slot, for the textures which do not rotate */
    Mount calcSlot(const Mount& mount) const;

    static Module fromYaml(const YAML::Node& node,
                           const con::ItemLib<gobj::Textures>& texturesLib,
                           con::ItemLib<gobj::Projectile>& projectileLib,
                           con::ItemLib<gobj::Missile>& missileLib,
                           con::ItemLib<gobj::Beam>& beamLib,
                           const con::ItemLib<gobj::Sfx>& sfxLib,
                           const con::ItemLib<gobj::Race>& raceLib);
};

inline Module::Mount Module::calcMount(const ModuleSlot& slot) const
{
    const auto* turret = std::get_if<mdata::Turret>(&data);
    return turret
               ? Mount{slot.pos + smath::rotateVec2(turret->offset, slot.rot),
                       slot.rot + turret->rot}
               : Mount{slot.pos, slot.rot};
}

inline Module::Mount Module::calcSlot(const Mount& mount) const
{
    const auto* turret = std::get_if<mdata::Turret>(&data);
    if (!turret)
    {
        return mount;
    }
    const float rot = mount.rot - turret->rot;
    return {mount.pos - smath::rotateVec2(turret->offset, rot), rot};
}

using ModuleHandle = typename con::ItemLib<Module>::Handle;

}  // namespace gobj

EXT_FMT(gobj::ModuleSlotType, "{}", magic_enum::enum_name(o));
EXT_FMT(gobj::ModuleSlot,
        "(modType: {}, pos: {}, rot: {}, minAngle: {}, maxAngle: {})",
        o.type,
        o.pos,
        o.rot,
        o.minAngle,
        o.maxAngle);
EXT_FMT(gobj::ModuleType, "{}", magic_enum::enum_name(o));
EXT_FMT(gobj::Module,
        "(name: {}, description: {}, type: {}, slotType: {}, textures: {})",
        o.name,
        o.description,
        o.type,
        o.slotType,
        o.textures.toString());

#endif  // LIB_MODULES_HPP
