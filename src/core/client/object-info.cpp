#include "object-info.hpp"
#include <algorithm>
#include <comp-ident.hpp>
#include <hangar-tool.hpp>
#include <lib-asteroid.hpp>
#include <turret-tool.hpp>

namespace sphyc::objectinfo
{

namespace
{

/** Number of items in all parts of the asteroid, with any scale */
void addComposition(mod::ModManager& modManager,
                    const gobj::AsteroidHandle& handle,
                    float scale,
                    vector<std::pair<gobj::ItemHandle, float>>& parts,
                    int depth = 0)
{
    const auto* data = modManager.getAsteroidLib().getItem(handle);
    if (!data || depth > 4)
    {
        return;
    }
    if (const auto* parent =
            std::get_if<gobj::AsteroidParentdata>(&data->content))
    {
        for (const auto& [child, num] : parent->children)
        {
            addComposition(
                modManager, child, scale * float(num), parts, depth + 1);
        }
        return;
    }
    // The values of an asteroid are only weights
    const auto& composition =
        std::get<gobj::AsteroidFragmentdata>(data->content).composition;
    float total = 0.0f;
    for (const auto& [item, weight] : composition)
    {
        total += std::max(weight, 0.0f);
    }
    for (const auto& [item, weight] : composition)
    {
        const auto* itemData = modManager.getItemLib().getItem(item);
        if (weight <= 0.0f || !itemData)
        {
            continue;
        }
        const float amount = scale * data->volume * weight / total
                             * (float)itemData->harvestAmount;
        const auto it = std::ranges::find(
            parts, item, &std::pair<gobj::ItemHandle, float>::first);
        if (it != parts.end())
        {
            it->second += amount;
        }
        else
        {
            parts.emplace_back(item, amount);
        }
    }
}

string toLower(std::string_view text)
{
    string lower(text);
    std::ranges::transform(
        lower, lower.begin(), [](unsigned char c) { return std::tolower(c); });
    return lower;
}

string formatVolume(float volume)
{
    return fmt::format("{:.0f} m\u00b3", std::max(volume, 0.0f));
}

string formatPercent(float part)
{
    // A wreck with 0 % would not exist anymore
    return fmt::format("{:.0f} %", std::ceil(100.0f * part));
}

/** Also shows that there is something rare */
string formatShare(float part)
{
    const float percent = 100.0f * part;
    return percent < 0.1f   ? "< 0.1 %"
           : percent < 1.0f ? fmt::format("{:.1f} %", percent)
                            : fmt::format("{:.0f} %", percent);
}

/** Minutes and seconds */
string formatTime(float seconds)
{
    const auto time = (int)std::max(0.0f, seconds);
    return fmt::format("{}:{:02}", time / 60, time % 60);
}

}  // namespace

string getTypeLabel(gobj::ItemType type)
{
    return "[objectinfo.type." + toLower(magic_enum::enum_name(type)) + "]";
}

string describeAmount(const string& name, uint32_t quantity)
{
    return fmt::format("{}: {}", name, quantity);
}

string describeAsteroid(mod::ModManager& modManager,
                        const ecs::Asteroid& asteroid)
{
    const auto* data = modManager.getAsteroidLib().getItem(
        gobj::AsteroidHandle(asteroid.asteroidHandle));
    return data ? data->name + ": " + formatVolume(asteroid.volume) : "";
}

std::optional<ui::DmObjectInfo> getAsteroidInfo(mod::ModManager& modManager,
                                                ItemIcons& icons,
                                                const ecs::Asteroid& asteroid)
{
    const gobj::AsteroidHandle handle(asteroid.asteroidHandle);
    const auto* data = modManager.getAsteroidLib().getItem(handle);
    if (!data)
    {
        return std::nullopt;
    }
    ui::DmObjectInfo info{.title = "[objectinfo.asteroid]",
                          .name = data->name,
                          .description = data->description};
    info.rows.push_back({"[objectinfo.volume]", formatVolume(asteroid.volume)});
    if (data->type == gobj::AsteroidType::Parent)
    {
        float numParts = 0.0f;  // on average
        for (const auto& [child, num] :
             std::get<gobj::AsteroidParentdata>(data->content).children)
        {
            numParts += num;
        }
        info.rows.push_back(
            {"[objectinfo.parts]", fmt::format("{:.0f}", numParts)});
    }

    vector<std::pair<gobj::ItemHandle, float>> parts;
    addComposition(modManager, handle, 1.0f, parts);
    std::ranges::sort(
        parts, std::greater{}, &std::pair<gobj::ItemHandle, float>::second);
    float total = 0.0f;
    for (const auto& [item, amount] : parts)
    {
        total += amount;
    }
    for (const auto& [handle, amount] : parts)
    {
        if (const auto* item = modManager.getItemLib().getItem(handle);
            item && total > 0.0f)
        {
            info.items.push_back({.icon = icons.get(modManager, *item),
                                  .name = item->name,
                                  .value = formatShare(amount / total)});
        }
    }
    return info;
}

const ecs::Wreck* findWreck(Registry& reg, game_entity entity)
{
    const auto* wreck = reg.valid(entity) && ecs::wreck::isWreck(reg, entity)
                            ? reg.try_get<ecs::Wreck>(entity)
                            : nullptr;
    return wreck && wreck->hp > 0.0f ? wreck : nullptr;
}

string getShipName(Registry& reg, mod::ModManager& modManager, game_entity ship)
{
    if (const auto* asset = reg.try_get<ecs::AssetId>(ship))
    {
        return asset->name;
    }
    const auto* hull = reg.try_get<ecs::Hull>(ship);
    const auto* data = hull ? modManager.getHullLib().getItem(
                                  gobj::HullHandle(hull->hullHandle))
                            : nullptr;
    return data ? data->name : "";
}

string
describeWreck(Registry& reg, mod::ModManager& modManager, game_entity entity)
{
    const auto* wreck = findWreck(reg, entity);
    return wreck ? fmt::format("[objectinfo.wreck.name]: {} ({})",
                               getShipName(reg, modManager, entity),
                               formatPercent(wreck->getHealth()))
                 : "";
}

std::optional<ui::DmObjectInfo> getWreckInfo(Registry& reg,
                                             mod::ModManager& modManager,
                                             ItemIcons& icons,
                                             game_entity entity)
{
    const auto* wreck = findWreck(reg, entity);
    if (!wreck)
    {
        return std::nullopt;
    }
    ui::DmObjectInfo info{.title = "[objectinfo.wreck]",
                          .name = getShipName(reg, modManager, entity),
                          .itemsTitle = "[shipinfo.cargo]"};
    const auto* hull = reg.try_get<ecs::Hull>(entity);
    if (const auto* data = hull ? modManager.getHullLib().getItem(
                                      gobj::HullHandle(hull->hullHandle))
                                : nullptr)
    {
        info.rows.push_back({"[objectinfo.class]",
                             string(magic_enum::enum_name(data->shipClass))});
    }
    info.rows.push_back(
        {"[objectinfo.condition]", formatPercent(wreck->getHealth())});
    info.rows.push_back({"[objectinfo.scrap]",
                         std::to_string(ecs::getRemainingScrap(*wreck)
                                        * ecs::wreck::kScrapStackSize)});
    if (const auto* lifetime = reg.try_get<ecs::Lifetime>(entity))
    {
        info.rows.push_back(
            {"[objectinfo.lifetime]", formatTime(lifetime->lifetime)});
    }
    for (const auto& slot : ecs::getRemainingCargo(*wreck))
    {
        if (const auto* item = modManager.getItemLib().getItem(
                gobj::ItemHandle(slot.itemHandle)))
        {
            info.items.push_back({.icon = icons.get(modManager, *item),
                                  .name = item->name,
                                  .value = std::to_string(slot.quantity)});
        }
    }
    std::ranges::sort(info.items, {}, &ui::ObjectInfoItem::name);
    return info;
}

std::optional<ui::DmObjectInfo> getItemInfo(mod::ModManager& modManager,
                                            ItemIcons& icons,
                                            const gobj::ItemHandle& item,
                                            uint32_t quantity)
{
    const auto* data = modManager.getItemLib().getItem(item);
    if (!data)
    {
        return std::nullopt;
    }
    return ui::DmObjectInfo{
        .title = "[objectinfo.item]",
        .name = data->name,
        .description = data->description,
        .icon = icons.get(modManager, *data),
        .rows = {{"[objectinfo.amount]", std::to_string(quantity)},
                 {"[objectinfo.type]", getTypeLabel(data->type)},
                 {"[objectinfo.storage]",
                  "[shipinfo.cargo."
                      + toLower(magic_enum::enum_name(data->storageType))
                      + "]"},
                 {"[objectinfo.volume]",
                  formatVolume(float(quantity) * data->volume)},
                 {"[objectinfo.price]",
                  fmt::format("{:.0f} - {:.0f}",
                              data->priceRange.min,
                              data->priceRange.max)}}};
}

bool canResupply(ecs::ClientRegistry& registry, const ecs::EntityId& ship)
{
    auto& reg = registry.getRegistry();
    const auto entity = registry.getEntity(ship, false);
    const auto* hull =
        reg.valid(entity) ? reg.try_get<ecs::Hull>(entity) : nullptr;
    return hull && hull->hp > 0.0f
           && std::ranges::contains(hull->modules,
                                    gobj::ModuleType::Collector,
                                    &ecs::ModuleRef::slotType);
}

bool hasDrones(ecs::ClientRegistry& registry,
               mod::ModManager& modManager,
               const ecs::EntityId& ship,
               def::DroneType type)
{
    auto& reg = registry.getRegistry();
    const auto entity = registry.getEntity(ship, false);
    const auto* hangar = reg.valid(entity) && !ecs::wreck::isWreck(reg, entity)
                             ? reg.try_get<ecs::Hangar>(entity)
                             : nullptr;
    return hangar && mod::hasDrones(modManager, *hangar, type);
}

bool hasTurret(ecs::ClientRegistry& registry,
               mod::ModManager& modManager,
               const ecs::EntityId& ship,
               def::DamageType type)
{
    auto& reg = registry.getRegistry();
    const auto shipEntity = registry.getEntity(ship, false);
    const auto* hull =
        reg.valid(shipEntity) ? reg.try_get<ecs::Hull>(shipEntity) : nullptr;
    return hull && hull->hp > 0.0f
           && std::ranges::any_of(
               hull->modules,
               [&](const ecs::ModuleRef& ref)
               {
                   const auto entity =
                       ref.slotType == gobj::ModuleType::Turret
                           ? registry.getEntity(ref.entityId, false)
                           : game_entity(entt::null);
                   const auto* module = reg.valid(entity)
                                            ? reg.try_get<ecs::Module>(entity)
                                            : nullptr;
                   const auto* data =
                       module ? modManager.getModuleLib().getItem(
                                    gobj::ModuleHandle(module->moduleHandle))
                              : nullptr;
                   const auto* turret =
                       data ? std::get_if<gobj::mdata::Turret>(&data->data)
                            : nullptr;
                   return turret
                          && mod::getDamageType(modManager, *turret) == type;
               });
}

}  // namespace sphyc::objectinfo
