#ifndef DAMAGE_FACTORS_HPP
#define DAMAGE_FACTORS_HPP

#include <array>
#include <turret-def.hpp>

namespace ecs
{

/** Effect of a type of damage on ships */
struct DamageFactor
{
    float shield = 1.0f;
    float hull = 1.0f;
};

/** Can be changed in the engine.yaml: engine/damage */
struct DamageFactors
{
    std::array<DamageFactor, (size_t)def::DamageType::NumDamageTypes> types;

    constexpr DamageFactors()
    {
        using def::DamageType;
        at(DamageType::Kinetic) = {0.7f, 1.1f};
        at(DamageType::Thermal) = {1.0f, 1.0f};
        at(DamageType::Energy) = {2.0f, 0.85f};
        at(DamageType::Explosive) = {0.5f, 1.3f};
        at(DamageType::Ion) = {3.0f, 0.1f};
        at(DamageType::Mining) = {0.1f, 0.1f};   // made for stone
        at(DamageType::Salvage) = {0.1f, 0.1f};  // made for wrecks
        at(DamageType::Repair) = {0.0f, 0.0f};
        at(DamageType::Collector) = {0.0f, 0.0f};
    }
    constexpr DamageFactor& at(def::DamageType type)
    {
        return types[(size_t)type];
    }
    constexpr const DamageFactor& at(def::DamageType type) const
    {
        return types[(size_t)type];
    }
};

}  // namespace ecs

#endif
