#include "asteroid-mining.hpp"
#include "comp-struct.hpp"
#include "comp-ident.hpp"
#include "entt/entity/fwd.hpp"
#include "logging.hpp"
#include "ptr-handle.hpp"
#include <lib-asteroid.hpp>
#include <lib-item.hpp>
#include <mod-manager.hpp>
#include <random>
#include <sector.hpp>
#ifdef SERVER
#include <objb-recipes.hpp>
#include <comp-phy.hpp>
#endif

namespace ecs
{

#ifdef SERVER

gobj::ItemHandle
pickCompositionItem(const gobj::AsteroidComposition& composition)
{
    float totalWeight = 0.0f;
    for (const auto& [handle, fraction] : composition)
    {
        if (handle.isValid() && fraction > 0.0f)
        {
            totalWeight += fraction;
        }
    }
    if (totalWeight <= 0.0f)
    {
        return gobj::ItemHandle::Invalid();
    }

    thread_local std::mt19937 gen{std::random_device{}()};
    std::uniform_real_distribution<float> dist(0.0f, totalWeight);
    const float pick = dist(gen);

    float cumulative = 0.0f;
    for (const auto& [handle, fraction] : composition)
    {
        if (!handle.isValid() || fraction <= 0.0f)
        {
            continue;
        }
        cumulative += fraction;
        if (pick < cumulative)
        {
            return handle;
        }
    }
    return gobj::ItemHandle::Invalid();
}

void Asteroid::damage(PtrHandle* ptrHandle,
                      float dmg,
                      std::function<void(gobj::ItemHandle handle,
                                         uint32_t quantity)> harvestCallback)
{
    const uint32_t units = mineVolume(volume, harvestProgress, dmg);
    gobj::Asteroid* asteroidData =
        ptrHandle->modManager->getAsteroidLib().getItem(
            gobj::AsteroidHandle(asteroidHandle));
    if (!asteroidData)
    {
        return;
    }
    switch (asteroidData->type)
    {
        case gobj::AsteroidType::Fragment:
        {
            auto& fragment =
                std::get<gobj::AsteroidFragmentdata>(asteroidData->content);
            for (uint32_t i = 0; i < units; ++i)
            {
                const gobj::ItemHandle itemHandle =
                    pickCompositionItem(fragment.composition);
                if (const auto* item =
                        ptrHandle->modManager->getItemLib().getItem(itemHandle))
                {
                    harvestCallback(itemHandle, item->harvestAmount);
                }
            }
            break;
        }
        case gobj::AsteroidType::Parent:
        {
            break;
        }
        default:
            break;
    }
}

#endif

}  // namespace ecs
