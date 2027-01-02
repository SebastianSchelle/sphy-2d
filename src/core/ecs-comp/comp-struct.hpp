#ifndef COMP_STRUCT_HPP
#define COMP_STRUCT_HPP

#include "comp-ident.hpp"
#include "std-inc.hpp"
#include <damage-factors.hpp>
#include <lib-modules.hpp>
#include <magic_enum/magic_enum.hpp>

namespace gobj
{
enum class ModuleType : uint8_t;
enum class StationPartType : uint8_t;
}  // namespace gobj

namespace world
{
class Sector;
}

namespace gobj
{
struct Item;
using ItemHandle = typename con::ItemLib<Item>::Handle;
struct Asteroid;
using AsteroidHandle = typename con::ItemLib<Asteroid>::Handle;
}  // namespace gobj

namespace ecs
{
struct PtrHandle;

struct ModuleRef
{
    EntityId entityId;
    gobj::ModuleType slotType;
    gobj::ModuleSlotType moduleSlotType;
};

#define SER_MODULE_REF                                                         \
    SOBJ(o.entityId);                                                          \
    S1b(o.slotType);                                                           \
    S1b(o.moduleSlotType);
EXT_SER(ModuleRef, SER_MODULE_REF)
EXT_DES(ModuleRef, SER_MODULE_REF)

struct Hull
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "hull";

    Hull() : hp(0.0f) {}
    Hull(size_t slotCnt, float hp, float shield, GenericHandle hullHandle)
        : hullHandle(hullHandle), hp(hp), shield(shield)
    {
        modules.resize(slotCnt);
        for (size_t i = 0; i < slotCnt; i++)
        {
            modules[i] = ModuleRef{EntityId::Invalid(), gobj::ModuleType::None};
        }
    }

    bool addModule(uint16_t idx, const ModuleRef& module)
    {
        if (idx >= modules.size())
        {
            return false;
        }
        modules[idx] = module;
        return true;
    }

    // todo: replace with something efficient
    std::vector<ModuleRef> modules;
    GenericHandle hullHandle;
    float hp;
    float shield = 0.0f;  // maximum of both: see gobj::Hull
    long lastHit = 0;     // server time [us], only known by the server
};

/**
 * The shield absorbs the damage first. Only the part which was not needed to
 * break it hits the hull.
 * @return false if the hull is destroyed
 */
inline bool
applyDamage(Hull& hull, float damage, const DamageFactor& factor = {})
{
    if (hull.shield > 0.0f)
    {
        const float absorbed = std::min(hull.shield, damage * factor.shield);
        hull.shield -= absorbed;
        damage =
            factor.shield > 0.0f ? damage - absorbed / factor.shield : 0.0f;
    }
    hull.hp = std::max(0.0f, hull.hp - std::max(0.0f, damage) * factor.hull);
    return hull.hp > 0.0f;
}

#define SER_HULL                                                               \
    SOBJ(o.hullHandle);                                                        \
    S4b(o.hp);                                                                 \
    S4b(o.shield);                                                             \
    SOBJ(o.modules);
EXT_SER(Hull, SER_HULL)
EXT_DES(Hull, SER_HULL)

struct Module
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "module";

    GenericHandle moduleHandle;
    EntityId parent;
};

#define SER_MODULE                                                             \
    SOBJ(o.moduleHandle);                                                      \
    SOBJ(o.parent);
EXT_SER(Module, SER_MODULE)
EXT_DES(Module, SER_MODULE)

struct StationPartRef
{
    EntityId entityId;
    gobj::StationPartType partType;
};

#define SER_STATION_PART_REF                                                   \
    SOBJ(o.entityId);                                                          \
    S1b(o.partType);
EXT_SER(StationPartRef, SER_STATION_PART_REF)
EXT_DES(StationPartRef, SER_STATION_PART_REF)

struct Station
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "station";

    std::vector<StationPartRef> stationParts;
    float hp;
};

#define SER_STATION                                                            \
    SOBJ(o.stationParts);                                                      \
    S4b(o.hp);
EXT_SER(Station, SER_STATION)
EXT_DES(Station, SER_STATION)

struct StationPart
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "station-part";

    GenericHandle stationPartHandle;
};

#define SER_STATION_PART SOBJ(o.stationPartHandle);
EXT_SER(StationPart, SER_STATION_PART)
EXT_DES(StationPart, SER_STATION_PART)

struct Projectile
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "projectile";
    GenericHandle projectileHandle;
};

#define SER_PROJECTILE SOBJ(o.projectileHandle);
EXT_SER(Projectile, SER_PROJECTILE)
EXT_DES(Projectile, SER_PROJECTILE)

struct Asteroid
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "asteroid";
    GenericHandle asteroidHandle;
    float volume;
    float harvestProgress;

#ifdef SERVER
    void damage(PtrHandle* ptrHandle,
                float damage,
                std::function<void(gobj::ItemHandle handle, uint32_t quantity)>
                    harvestCallback);
    void damageAndMine(PtrHandle* ptrHandle,
                       world::Sector* sector,
                       float dmg,
                       entt::entity ast,
                       const vec2& collPos);
#endif
};

#define SER_ASTEROID                                                           \
    SOBJ(o.asteroidHandle);                                                    \
    S4b(o.volume);                                                             \
    S4b(o.harvestProgress);
EXT_SER(Asteroid, SER_ASTEROID)
EXT_DES(Asteroid, SER_ASTEROID)

struct Item
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "item";
    GenericHandle itemHandle;
    float quantity;
};

#define SER_ITEM                                                               \
    SOBJ(o.itemHandle);                                                        \
    S4b(o.quantity);
EXT_SER(Item, SER_ITEM)
EXT_DES(Item, SER_ITEM)

#ifdef SERVER
/** Random item, more often with a larger weight. Invalid if there is none */
gobj::ItemHandle pickCompositionItem(
    const std::vector<std::pair<gobj::ItemHandle, float>>& composition);
#endif

}  // namespace ecs

EXT_FMT(ecs::Hull,
        "(hullHandle: {}, hull: {}, shield: {})",
        o.hullHandle,
        o.hp,
        o.shield);
EXT_FMT(ecs::Module, "(moduleHandle: {})", o.moduleHandle);
EXT_FMT(ecs::Station, "(hp: {})", o.hp);
EXT_FMT(ecs::StationPart, "(stationPartHandle: {})", o.stationPartHandle);
EXT_FMT(ecs::Projectile, "(projectileHandle: {})", o.projectileHandle);
EXT_FMT(ecs::Asteroid,
        "(asteroidHandle: {}, mass: {}, harvestProgress: {})",
        o.asteroidHandle,
        o.volume,
        o.harvestProgress);
EXT_FMT(ecs::Item, "(itemHandle: {}, quantity: {})", o.itemHandle, o.quantity);

#endif
