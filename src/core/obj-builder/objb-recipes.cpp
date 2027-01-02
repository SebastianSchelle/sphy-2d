#include "comp-ident.hpp"
#include "faction.hpp"
#include "logging.hpp"
#include "objb-general.hpp"
#include "objb-ship.hpp"
#include "ptr-handle.hpp"
#include <engine.hpp>
#include <hangar-tool.hpp>
#include <mod-manager.hpp>
#include <objb-recipes.hpp>

namespace objb
{
namespace ShipRecipe
{
ecs::EntityId spawn(const gobj::ShipRecipeHandle handle,
                    const RecipeSpawnParams& params)
{
    auto ptr = params.ptrHandle;
    auto recipe = ptr->modManager->getShipRecipeLib().getItem(handle);
    if (!recipe)
    {
        LG_W("Ship recipe from handle {} not found", handle.toGenericHandle());
        return ecs::EntityId::Invalid();
    }

    // Spawn ship + modules
    auto shipHull =
        ptr->engine->spawnShipHull(params.sector, recipe->hullHandle);
    for (auto ms : recipe->modSlot)
    {
        auto mod = ptr->engine->spawnModule(
            params.sector, shipHull, ms.modHandle, ms.slot);
    }

    // Update ship stats from modules
    auto slot = ptr->registryMapping->getEntity(shipHull);
    if (!slot)
    {
        LG_E("No registry slot found for entity {}", shipHull);
        return ecs::EntityId::Invalid();
    }
    auto reg = params.sector->getRegistry()->getRegistry();
    reg->emplace_or_replace<ecs::AssetId>(slot->entity, recipe->name);
    ShipHull::updateStats(params.ptrHandle, reg, slot->entity);
    ShipHull::setFuel(ptr, reg, slot->entity, ptr->fuelInitial);
    for (const auto& [type, quantity] : recipe->drones)
    {
        auto* hangar = reg->try_get<ecs::Hangar>(slot->entity);
        const uint32_t added =
            hangar ? mod::addDrones(*ptr->modManager, *hangar, type, quantity)
                   : 0;
        if (added < quantity)
        {
            LG_W("Only {} of {} drones fit into {}",
                 added,
                 quantity,
                 recipe->name);
        }
    }

    // Place at desired pos
    Transform::position(reg, slot->entity, params.pos, params.rot);
    params.sector->objectInitBroadphase(ptr, slot->entity);
    ptr->engine->broadcastEntityToClients(shipHull);

    if (params.hFaction.isValid())
    {
        auto& fid = reg->get<ecs::FactionId>(slot->entity);
        fid.faction = params.hFaction.toGenericHandle();
    }

    return shipHull;
}
}  // namespace ShipRecipe

ecs::EntityId AsteroidRecipe::spawn(const RecipeSpawnParams& params)
{
    auto ptr = params.ptrHandle;

    // Spawn asteroid
    auto asteroid = ptr->engine->spawnAsteroid(params.sector, asteroidHandle);

    // Place at desired pos and rotation
    auto slot = ptr->registryMapping->getEntity(asteroid);
    if (!slot)
    {
        LG_E("No registry slot found for entity {}", asteroid);
        return ecs::EntityId::Invalid();
    }
    auto reg = params.sector->getRegistry()->getRegistry();
    Transform::position(reg, slot->entity, params.pos, params.rot);
    Physics::naturalRot(reg, slot->entity, params.naturalRot);
    params.sector->objectInitBroadphase(ptr, slot->entity);
    ptr->engine->broadcastEntityToClients(asteroid);
    return asteroid;
}

}  // namespace objb
