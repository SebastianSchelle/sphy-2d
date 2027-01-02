#ifndef HANGAR_TOOL_HPP
#define HANGAR_TOOL_HPP

#include <comp-hangar.hpp>
#include <comp-struct.hpp>
#include <mod-manager.hpp>
#ifdef SERVER
#include <registry-mapping.hpp>
#endif

/** Connects ecs::Hangar with the libraries of the mods */
namespace mod
{

/** Of a drone, 0 if the type is unknown [m^3] */
inline float getDroneVolume(ModManager& modManager, const GenericHandle& type)
{
    const auto* drone =
        modManager.getDroneLib().getItem(gobj::DroneHandle(type));
    return drone ? drone->volume : 0.0f;
}

/** Image of a drone, each race has its own ones */
inline gobj::TexturesHandle getDroneTextures(ModManager& modManager,
                                             const gobj::Drone& drone,
                                             const gobj::RaceHandle& race)
{
    const auto* item = modManager.getRaceLib().getItem(race);
    const auto skin = item ? item->droneSkins[(size_t)drone.type]
                           : gobj::TexturesHandle::Invalid();
    return skin.isValid() ? skin : drone.textures;
}

/** nullptr for all other modules */
inline const gobj::mdata::Hangar* getHangarData(const gobj::Module* module)
{
    return module ? std::get_if<gobj::mdata::Hangar>(&module->data) : nullptr;
}

/** True if at least one drone of this type belongs to the ship */
inline bool
hasDrones(ModManager& modManager, const ecs::Hangar& hangar, def::DroneType use)
{
    const auto isSuitable = [&](const GenericHandle& type)
    {
        const auto* drone =
            modManager.getDroneLib().getItem(gobj::DroneHandle(type));
        return drone && drone->type == use;
    };
    return std::ranges::any_of(
               hangar.stock,
               [&](const ecs::Hangar::Stock& entry)
               { return entry.docked > 0 && isSuitable(entry.type); })
           || std::ranges::any_of(
               hangar.active, isSuitable, &ecs::Hangar::ActiveDrone::type);
}

/** New drones, @return how many of them fit into the hangar */
inline uint32_t addDrones(ModManager& modManager,
                          ecs::Hangar& hangar,
                          const gobj::DroneHandle& type,
                          uint32_t quantity)
{
    return hangar.tryAdd(type.toGenericHandle(),
                         quantity,
                         [&modManager](const GenericHandle& handle)
                         { return getDroneVolume(modManager, handle); });
}

#ifdef SERVER
/** Reads the bays of the ship. The component only exists if there are some */
inline void updateHangar(ModManager& modManager,
                         ecs::RegistryMapping& mapping,
                         entt::registry& reg,
                         entt::entity ship)
{
    const auto* hull = reg.try_get<ecs::Hull>(ship);
    vector<ecs::Hangar::Bay> bays;
    float capacity = 0.0f;
    for (size_t i = 0; hull && i < hull->modules.size(); ++i)
    {
        const auto* slot = mapping.getEntity(hull->modules[i].entityId);
        const auto* module =
            slot ? reg.try_get<ecs::Module>(slot->entity) : nullptr;
        const auto* data =
            module ? getHangarData(modManager.getModuleLib().getItem(
                         gobj::ModuleHandle(module->moduleHandle)))
                   : nullptr;
        if (data && bays.size() < ecs::Hangar::kMaxBays)
        {
            bays.push_back(
                {.slot = (uint8_t)i, .module = module->moduleHandle});
            capacity += data->hangarSpace;
        }
    }
    if (bays.empty() && !reg.all_of<ecs::Hangar>(ship))
    {
        return;
    }
    auto& hangar = reg.get_or_emplace<ecs::Hangar>(ship);
    hangar.bays = std::move(bays);
    hangar.capacity = capacity;
}
#endif

}  // namespace mod

#endif
