#include <lib-modules.hpp>

namespace gobj
{

namespace mdata
{

namespace
{

constexpr const char* kStorageVolumeYamlKeys[static_cast<size_t>(
    gobj::ItemStorageType::NumStorageTypes)] = {
    "volume-container-s",
    "volume-container-l",
    "volume-tank",
    "volume-bulk",
};

ProjectileHandle
resolveProjectileHandle(const string& key,
                        const con::ItemLib<gobj::Projectile>& projectileLib)
{
    if (key.empty())
    {
        LG_E("Projectile key is empty");
        return ProjectileHandle::Invalid();
    }
    auto handle = projectileLib.getHandle(key);
    if (!handle.isValid())
    {
        LG_E("Projectile {} not found", key);
        return ProjectileHandle::Invalid();
    }
    return handle;
}

MissileHandle
resolveMissileHandle(const string& key,
                     const con::ItemLib<gobj::Missile>& missileLib)
{
    if (key.empty())
    {
        LG_E("Missile key is empty");
        return MissileHandle::Invalid();
    }
    auto handle = missileLib.getHandle(key);
    if (!handle.isValid())
    {
        LG_E("Missile {} not found", key);
        return MissileHandle::Invalid();
    }
    return handle;
}

BeamHandle resolveBeamHandle(const string& key,
                             const con::ItemLib<gobj::Beam>& beamLib)
{
    if (key.empty())
    {
        LG_E("Beam key is empty");
        return BeamHandle::Invalid();
    }
    auto handle = beamLib.getHandle(key);
    if (!handle.isValid())
    {
        LG_E("Beam {} not found", key);
        return BeamHandle::Invalid();
    }
    return handle;
}

}  // namespace

ThrusterFire ThrusterFire::fromYaml(const YAML::Node& node)
{
    ThrusterFire fire;
    TRY_YAML_DICT(fire.exhaust, node["exhaust"], fire.exhaust);
    TRY_YAML_DICT(fire.color, node["color"], fire.color);
    TRY_YAML_DICT(fire.width, node["fire-width"], fire.width);
    TRY_YAML_DICT(fire.length, node["fire-length"], fire.length);
    return fire;
}

MuzzleFire MuzzleFire::fromYaml(const YAML::Node& node)
{
    MuzzleFire muzzle;
    if (!node || !node.IsMap())
    {
        return muzzle;
    }
    TRY_YAML_DICT(muzzle.fireColor, node["fire-color"], muzzle.fireColor);
    TRY_YAML_DICT(muzzle.fireWidth, node["fire-width"], muzzle.fireWidth);
    TRY_YAML_DICT(muzzle.fireLength, node["fire-length"], muzzle.fireLength);
    TRY_YAML_DICT(muzzle.smokeColor, node["smoke-color"], muzzle.smokeColor);
    TRY_YAML_DICT(muzzle.smokeSize, node["smoke-size"], muzzle.smokeSize);
    return muzzle;
}

MainThruster MainThruster::fromYaml(const YAML::Node& node,
                                    const con::ItemLib<gobj::Sfx>& sfxLib)
{
    MainThruster mainThruster;
    TRY_YAML_DICT(mainThruster.maxThrust, node["max-thrust"], 100.0f);
    mainThruster.fire = ThrusterFire::fromYaml(node);
    mainThruster.sfxThrust = SfxRef::fromYaml(node, "sfx-thrust", sfxLib);
    return mainThruster;
}

ManeuverThruster
ManeuverThruster::fromYaml(const YAML::Node& node,
                           const con::ItemLib<gobj::Sfx>& sfxLib)
{
    ManeuverThruster maneuverThruster;
    TRY_YAML_DICT(maneuverThruster.maxThrust, node["max-thrust"], 100.0f);
    maneuverThruster.fire = ThrusterFire::fromYaml(node);
    maneuverThruster.sfxThrust = SfxRef::fromYaml(node, "sfx-thrust", sfxLib);
    return maneuverThruster;
}

Storage Storage::fromYaml(const YAML::Node& node)
{
    Storage storage{};
    for (size_t i = 0;
         i < static_cast<size_t>(gobj::ItemStorageType::NumStorageTypes);
         ++i)
    {
        storage.volume[i] = 0.0f;
    }

    bool anyPerType = false;
    for (size_t i = 0;
         i < static_cast<size_t>(gobj::ItemStorageType::NumStorageTypes);
         ++i)
    {
        if (node[kStorageVolumeYamlKeys[i]])
        {
            anyPerType = true;
            float parsed = 0.0f;
            TRY_YAML_DICT(parsed, node[kStorageVolumeYamlKeys[i]], 0.0f);
            storage.volume[i] = parsed;
        }
    }

    return storage;
}

Hangar Hangar::fromYaml(const YAML::Node& node)
{
    Hangar hangar{};
    string shipClassStr = "Drone";
    TRY_YAML_DICT(shipClassStr, node["max-ship-class"], "Drone");
    hangar.maxShipClass = magic_enum::enum_cast<def::ShipClass>(shipClassStr)
                              .value_or(def::ShipClass::Drone);
    TRY_YAML_DICT(hangar.hangarSpace, node["hangar-space"], 0.0f);
    TRY_YAML_DICT(hangar.launchFrom, node["launch-from"], hangar.launchFrom);
    TRY_YAML_DICT(
        hangar.launchDistance, node["launch-distance"], hangar.launchDistance);
    return hangar;
}

Collector Collector::fromYaml(const YAML::Node& node,
                              con::ItemLib<gobj::Beam>& beamLib)
{
    Collector collector{};
    TRY_YAML_DICT(collector.spd, node["spd"], collector.spd);
    string beamKey;
    TRY_YAML_DICT(beamKey, node["beam"], "");
    collector.beam = resolveBeamHandle(beamKey, beamLib);
    return collector;
}

Turret Turret::fromYaml(const YAML::Node& node,
                        con::ItemLib<gobj::Projectile>& projectileLib,
                        con::ItemLib<gobj::Missile>& missileLib,
                        con::ItemLib<gobj::Beam>& beamLib,
                        const con::ItemLib<gobj::Sfx>& sfxLib)
{
    Turret turret{};
    string turretTypeStr = string(magic_enum::enum_name(turret.type));
    TRY_YAML_DICT(turretTypeStr, node["turret-type"], turretTypeStr);
    turret.type = magic_enum::enum_cast<def::TurretType>(turretTypeStr)
                      .value_or(def::TurretType::Projectile);

    const YAML::Node exitsNode = node["barrel-exits"];
    if (exitsNode && exitsNode.IsSequence())
    {
        for (const YAML::Node& en : exitsNode)
        {
            if (!en || !en.IsSequence() || en.size() < 2)
            {
                continue;
            }
            turret.barrelExits.emplace_back(en[0].as<float>(),
                                            en[1].as<float>());
        }
    }

    if (turret.barrelExits.empty())
    {
        turret.barrelExits.emplace_back(0.0f, 0.0f);
    }
    turret.numBarrels =
        static_cast<uint8_t>(std::min<size_t>(255, turret.barrelExits.size()));
    TRY_YAML_DICT(turret.rotSpeed, node["rot-speed"], turret.rotSpeed);
    TRY_YAML_DICT(
        turret.pointDefense, node["point-defense"], turret.pointDefense);

    TRY_YAML_DICT(turret.offset, node["turret-offset"], turret.offset);
    float rotDeg = 0.0f;
    TRY_YAML_DICT(rotDeg, node["turret-rot"], rotDeg);
    turret.rot = smath::degToRad(rotDeg);

    turret.muzzle = MuzzleFire::fromYaml(node["muzzle"]);
    turret.sfxFire = SfxRef::fromYaml(node, "sfx-fire", sfxLib);
    turret.sfxOn = SfxRef::fromYaml(node, "sfx-on", sfxLib);
    turret.sfxOff = SfxRef::fromYaml(node, "sfx-off", sfxLib);

    switch (turret.type)
    {
        case def::TurretType::Projectile:
        {
            string projectileKey;
            TRY_YAML_DICT(projectileKey, node["projectile"], "");
            ProjectileData projectile{};
            TRY_YAML_DICT(
                projectile.exitSpeed, node["exit-speed"], projectile.exitSpeed);
            TRY_YAML_DICT(projectile.reloadTime,
                          node["reload-time"],
                          projectile.reloadTime);
            projectile.projectile =
                resolveProjectileHandle(projectileKey, projectileLib);
            turret.data = projectile;
            auto* projectileData = projectileLib.getItem(projectile.projectile);
            if (projectileData)
            {
                turret.range = projectile.exitSpeed * projectileData->lifetime;
            }
            else
            {
                turret.range = 0.0f;
            }
            break;
        }
        case def::TurretType::Railgun:
        {
            string projectileKey;
            TRY_YAML_DICT(projectileKey, node["projectile"], "");
            RailgunData railgun{};
            TRY_YAML_DICT(
                railgun.exitSpeed, node["exit-speed"], railgun.exitSpeed);
            railgun.projectile =
                resolveProjectileHandle(projectileKey, projectileLib);
            turret.data = railgun;
            auto* projectileData = projectileLib.getItem(railgun.projectile);
            if (projectileData)
            {
                turret.range = railgun.exitSpeed * projectileData->lifetime;
            }
            else
            {
                turret.range = 0.0f;
            }
            break;
        }
        case def::TurretType::Missile:
        {
            string missileKey;
            TRY_YAML_DICT(missileKey, node["missile"], "");
            MissileData missile{};
            missile.missile = resolveMissileHandle(missileKey, missileLib);
            turret.data = missile;
            break;
        }
        case def::TurretType::Laser:
        {
            string beamKey;
            TRY_YAML_DICT(beamKey, node["beam"], "");
            LaserData laser{};
            TRY_YAML_DICT(laser.onTime, node["on-time"], laser.onTime);
            TRY_YAML_DICT(laser.offTime, node["off-time"], laser.offTime);
            laser.beam = resolveBeamHandle(beamKey, beamLib);
            turret.data = laser;
            auto* beamData = beamLib.getItem(laser.beam);
            if (beamData)
            {
                turret.range = beamData->range;
            }
            else
            {
                turret.range = 0.0f;
            }
            break;
        }
        case def::TurretType::Arc:
        {
            ArcData arc{};
            TRY_YAML_DICT(arc.dps, node["dps"], arc.dps);
            TRY_YAML_DICT(arc.arcAngle, node["arc-angle"], arc.arcAngle);
            TRY_YAML_DICT(arc.arcLength, node["arc-length"], arc.arcLength);
            TRY_YAML_DICT(arc.arcColor, node["arc-color"], arc.arcColor);
            turret.data = arc;
            turret.range = arc.arcLength;
            break;
        }
        default:
            break;
    }
    return turret;
}

}  // namespace mdata

Module Module::fromYaml(const YAML::Node& node,
                        const con::ItemLib<gobj::Textures>& texturesLib,
                        con::ItemLib<gobj::Projectile>& projectileLib,
                        con::ItemLib<gobj::Missile>& missileLib,
                        con::ItemLib<gobj::Beam>& beamLib,
                        const con::ItemLib<gobj::Sfx>& sfxLib,
                        const con::ItemLib<gobj::Race>& raceLib)
{
    Module module;
    TRY_YAML_DICT(module.name, node["name"], "");
    TRY_YAML_DICT(module.description, node["description"], "");
    module.race = readRace(node, raceLib);
    string texturesName = "";
    TRY_YAML_DICT(texturesName, node["textures"], "");
    if (texturesName != "")
    {
        module.textures = texturesLib.getHandle(texturesName);
    }
    string baseTextureName = "";
    TRY_YAML_DICT(baseTextureName, node["base-texture"], "");
    if (baseTextureName != "")
    {
        module.texturesBase = texturesLib.getHandle(baseTextureName);
    }
    string topTextureName = "";
    TRY_YAML_DICT(topTextureName, node["top-texture"], "");
    if (topTextureName != "")
    {
        module.texturesTop = texturesLib.getHandle(topTextureName);
    }
    string slotTypeStr = "";
    TRY_YAML_DICT(slotTypeStr, node["slot-type"], "");
    module.slotType =
        magic_enum::enum_cast<ModuleSlotType>(slotTypeStr).value();
    string typeStr = "";
    TRY_YAML_DICT(typeStr, node["type"], "");
    module.type = magic_enum::enum_cast<ModuleType>(typeStr).value();
    TRY_YAML_DICT(module.mass, node["mass"], 1.0f);

    const auto& dataNode = node["data"];
    if (dataNode && dataNode.IsMap())
    {
        switch (module.type)
        {
            case ModuleType::MainThruster:
                module.data = mdata::MainThruster::fromYaml(dataNode, sfxLib);
                break;
            case ModuleType::ManeuverThruster:
                module.data = mdata::ManeuverThruster::fromYaml(dataNode, sfxLib);
                break;
            case ModuleType::Storage:
                module.data = mdata::Storage::fromYaml(dataNode);
                break;
            case ModuleType::Hangar:
                module.data = mdata::Hangar::fromYaml(dataNode);
                break;
            case ModuleType::DroneLauncher:
            {
                // No ships, see mdata::Hangar
                auto launcher = mdata::Hangar::fromYaml(dataNode);
                launcher.maxShipClass = def::ShipClass::Drone;
                launcher.launchFrom = vec2(0.0f);
                launcher.isBay = false;
                module.data = launcher;
                if (module.slotType != ModuleSlotType::RoofS_Common)
                {
                    LG_E("Drone launcher {} needs a small turret slot",
                         module.name);
                }
                break;
            }
            case ModuleType::Collector:
                module.data = mdata::Collector::fromYaml(dataNode, beamLib);
                break;
            case ModuleType::Turret:
                module.data = mdata::Turret::fromYaml(
                    dataNode, projectileLib, missileLib, beamLib, sfxLib);
                break;
            default:
                break;
        }
    }
    return module;
}

}  // namespace gobj
