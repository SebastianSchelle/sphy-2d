#ifndef OBJECT_INFO_HPP
#define OBJECT_INFO_HPP

#include "item-icons.hpp"
#include <client-registry.hpp>
#include <comp-struct.hpp>
#include <dm-object-info.hpp>
#include <mod-manager.hpp>
#include <optional>
#include <world-def.hpp>
#include <wreck.hpp>

/** Texts about asteroids, wrecks and items for the UI */
namespace sphyc::objectinfo
{

/** Translated by the UI */
string getTypeLabel(gobj::ItemType type);
/** Name and amount */
string describeAmount(const string& name, uint32_t quantity);
/** Name and remaining volume */
string describeAsteroid(mod::ModManager& modManager,
                        const ecs::Asteroid& asteroid);

/** Own name of a ship or wreck, else the name of its hull, may be empty */
string
getShipName(Registry& reg, mod::ModManager& modManager, game_entity ship);
/** Name and condition */
string
describeWreck(Registry& reg, mod::ModManager& modManager, game_entity entity);

/** Values for the info windows, empty if the type is unknown */
std::optional<ui::DmObjectInfo> getAsteroidInfo(mod::ModManager& modManager,
                                                ItemIcons& icons,
                                                const ecs::Asteroid& asteroid);
std::optional<ui::DmObjectInfo> getWreckInfo(Registry& reg,
                                             mod::ModManager& modManager,
                                             ItemIcons& icons,
                                             game_entity entity);
std::optional<ui::DmObjectInfo> getItemInfo(mod::ModManager& modManager,
                                            ItemIcons& icons,
                                            const gobj::ItemHandle& item,
                                            uint32_t quantity);

/** What is left of a ship, nullptr for everything else */
const ecs::Wreck* findWreck(Registry& reg, game_entity entity);

/** Has storage for fuel and a tractor beam to deliver it */
bool canResupply(ecs::ClientRegistry& registry, const ecs::EntityId& ship);

/** At least one turret with this damage, e.g. Mining. False for wrecks */
bool hasTurret(ecs::ClientRegistry& registry,
               mod::ModManager& modManager,
               const ecs::EntityId& ship,
               def::DamageType type);

/** At least one drone of this type, docked or in space. False for wrecks */
bool hasDrones(ecs::ClientRegistry& registry,
               mod::ModManager& modManager,
               const ecs::EntityId& ship,
               def::DroneType type);

}  // namespace sphyc::objectinfo

#endif
