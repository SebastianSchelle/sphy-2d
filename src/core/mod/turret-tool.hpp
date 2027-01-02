#ifndef TURRET_TOOL_HPP
#define TURRET_TOOL_HPP

#include <mod-manager.hpp>
#include <optional>

/** Turrets which are tools: they hardly damage anything else */
namespace mod
{

/** Empty if the ammunition of the turret is unknown */
inline std::optional<def::DamageType>
getDamageType(ModManager& modManager, const gobj::mdata::Turret& turret)
{
    using Turret = gobj::mdata::Turret;
    const auto getType = [](const auto* ammo) -> std::optional<def::DamageType>
    { return ammo ? std::optional(ammo->damageType) : std::nullopt; };
    if (const auto* gun = std::get_if<Turret::ProjectileData>(&turret.data))
    {
        return getType(modManager.getProjectileLib().getItem(gun->projectile));
    }
    if (const auto* laser = std::get_if<Turret::LaserData>(&turret.data))
    {
        return getType(modManager.getBeamLib().getItem(laser->beam));
    }
    if (const auto* rail = std::get_if<Turret::RailgunData>(&turret.data))
    {
        return getType(modManager.getProjectileLib().getItem(rail->projectile));
    }
    return std::nullopt;
}

/** For asteroids */
inline bool isMiningTurret(ModManager& modManager,
                           const gobj::mdata::Turret& turret)
{
    return getDamageType(modManager, turret) == def::DamageType::Mining;
}

/** For wrecks */
inline bool isSalvageTurret(ModManager& modManager,
                            const gobj::mdata::Turret& turret)
{
    return getDamageType(modManager, turret) == def::DamageType::Salvage;
}

/** For the hulls of friendly ships */
inline bool isRepairTurret(ModManager& modManager,
                           const gobj::mdata::Turret& turret)
{
    return getDamageType(modManager, turret) == def::DamageType::Repair;
}

}  // namespace mod

#endif
