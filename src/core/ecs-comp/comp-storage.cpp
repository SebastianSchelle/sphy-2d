#include "comp-storage.hpp"
#include "comp-struct.hpp"
#include "lib-item.hpp"
#include "lib-modules.hpp"
#include "mod-manager.hpp"

#ifdef SERVER
#include "registry-mapping.hpp"
#endif

namespace ecs
{

#ifdef SERVER
void Storage::updateStatsFromEntity(entt::entity entity,
                                    entt::registry* reg,
                                    ecs::PtrHandle* ptrHandle)
{
    auto* hull = reg->try_get<Hull>(entity);
    if (hull)
    {
        auto hullData =
            ptrHandle->modManager->getHullLib().getItem(hull->hullHandle);
        if (hullData)
        {
            for (size_t i = 0; i < static_cast<size_t>(
                                   gobj::ItemStorageType::NumStorageTypes);
                 i++)
            {
                cargo[i].capacity =
                    hullData->volume[i] * ptrHandle->volumeMultiplier;
            }
        }
        else
        {
            LG_E("Hull data not found for entity: {}", (uint32_t)entity);
            for (size_t i = 0; i < static_cast<size_t>(
                                   gobj::ItemStorageType::NumStorageTypes);
                 i++)
            {
                cargo[i].capacity = 0.0f;
            }
        }
        for (const auto& module : hull->modules)
        {
            auto slot = ptrHandle->registryMapping->getEntity(module.entityId);
            if (!slot)
            {
                continue;
            }
            if (module.slotType == gobj::ModuleType::Storage)
            {
                auto* moduleComp = reg->try_get<ecs::Module>(slot->entity);
                auto* moduleData =
                    ptrHandle->modManager->getModuleLib().getItem(
                        moduleComp->moduleHandle);
                if (moduleData)
                {
                    auto& storage =
                        std::get<gobj::mdata::Storage>(moduleData->data);
                    for (size_t i = 0;
                         i < static_cast<size_t>(
                             gobj::ItemStorageType::NumStorageTypes);
                         i++)
                    {
                        cargo[i].capacity += storage.volume[i] * ptrHandle->volumeMultiplier;
                    }
                }
            }
        }
    }
}

uint32_t Storage::calcFittingQuantity(const gobj::Item& item) const
{
    if (item.storageType >= gobj::ItemStorageType::NumStorageTypes)
    {
        LG_E("Invalid storage type: {}", item.storageType);
        return 0;
    }
    const auto& volume = cargo[static_cast<size_t>(item.storageType)];
    const float spaceLeft = volume.capacity - volume.used;
    if (spaceLeft <= 0.0f)
    {
        return 0;
    }
    // Also limits items without volume
    constexpr float kMaxQuantity = 1e9f;
    return static_cast<uint32_t>(
        std::min(spaceLeft / std::max(item.volume, 1e-9f), kMaxQuantity));
}

uint32_t Storage::tryAddItem(const gobj::ItemHandle& itemHandle,
                             const gobj::Item& item,
                             uint32_t quantity)
{
    const gobj::ItemStorageType storageType = item.storageType;
    const uint32_t quantityToAdd =
        std::min(calcFittingQuantity(item), quantity);
    if (quantityToAdd <= 0)
    {
        return 0;
    }

    auto it = std::find_if(slots.begin(),
                           slots.end(),
                           [itemHandle](const StorageSlot& slot)
                           {
                               return gobj::ItemHandle(slot.itemHandle).value()
                                      == itemHandle.value();
                           });
    if (it != slots.end())
    {
        it->quantity += quantityToAdd;
    }
    else
    {
        slots.push_back(
            StorageSlot{itemHandle.toGenericHandle(), quantityToAdd});
    }
    cargo[static_cast<size_t>(storageType)].used += quantityToAdd * item.volume;
    return quantityToAdd;
}

uint32_t Storage::removeItem(const gobj::ItemHandle& itemHandle,
                             const gobj::Item& item,
                             uint32_t quantity)
{
    const auto it =
        std::find_if(slots.begin(),
                     slots.end(),
                     [&itemHandle](const StorageSlot& slot)
                     {
                         return gobj::ItemHandle(slot.itemHandle).value()
                                == itemHandle.value();
                     });
    if (it == slots.end()
        || item.storageType >= gobj::ItemStorageType::NumStorageTypes)
    {
        return 0;
    }
    const uint32_t removed = std::min(it->quantity, quantity);
    it->quantity -= removed;
    if (it->quantity == 0)
    {
        slots.erase(it);
    }
    auto& used = cargo[static_cast<size_t>(item.storageType)].used;
    used = std::max(0.0f, used - float(removed) * item.volume);
    return removed;
}
#endif

}  // namespace ecs
