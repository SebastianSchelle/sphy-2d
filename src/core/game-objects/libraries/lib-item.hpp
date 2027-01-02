#ifndef LIB_ITEM_HPP
#define LIB_ITEM_HPP

#include <item-lib.hpp>
#include <magic_enum/magic_enum.hpp>
#include <std-inc.hpp>

#ifdef CLIENT
#include <texture.hpp>
#endif

namespace mod
{
class ResourceMap;
}

namespace gobj
{

enum class ItemStorageType : uint8_t
{
    ContainerS,
    ContainerL,
    Tank,
    Bulk,
    NumStorageTypes,
};

enum class ItemType : uint8_t
{
    Ore,
    Gas,
    Ammo,
    Food,
    Energy,
    Resource,
    Turret,
    Missile,
    Drone,
    Gem,
    Exotic,  // rare and special materials
};

struct PriceRange
{
    float min;
    float max;
};

struct Item
{
    string name;
    string description;
    ItemType type;
    ItemStorageType storageType;
    float volume;
    float density;
    PriceRange priceRange;
    // Mined at once, rare ones are found piece by piece
    uint32_t harvestAmount = 10;

    GenericHandle worldTexture = GenericHandle::Invalid();
    GenericHandle iconTexture = GenericHandle::Invalid();
    string icon;  // name of the icon texture, also used by the UI

    static Item fromYaml(const YAML::Node& node, mod::ResourceMap& resourceMap);
};

using ItemHandle = typename con::ItemLib<Item>::Handle;

}  // namespace gobj

EXT_FMT(gobj::ItemStorageType, "{}", magic_enum::enum_name(o));
EXT_FMT(gobj::ItemType, "{}", magic_enum::enum_name(o));
EXT_FMT(gobj::PriceRange, "(min: {}, max: {})", o.min, o.max);
EXT_FMT(gobj::Item,
        "(name: {}, description: {}, type: {}, storageType: {}, volume: {}, "
        "density: {}, priceRange: {})",
        o.name,
        o.description,
        o.type,
        o.storageType,
        o.volume,
        o.density,
        o.priceRange);

#endif  // LIB_ITEM_HPP