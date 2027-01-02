#include "comp-collavoid.hpp"
#include "sector.hpp"
#include <asset-factory.hpp>
#include <comp-ai.hpp>
#include <comp-collect-filter.hpp>
#include <comp-combat.hpp>
#include <comp-gfx.hpp>
#include <comp-hangar.hpp>
#include <comp-ident.hpp>
#include <comp-lifetime.hpp>
#include <comp-phy.hpp>
#include <comp-storage.hpp>
#include <comp-struct.hpp>
#include <comp-subordinate.hpp>
#include <comp-tag.hpp>
#include <comp-turret-groups.hpp>
#include <comp-turret.hpp>
#include <wreck.hpp>
#ifdef SERVER
#include <task-system.hpp>
#endif
#include <world.hpp>

namespace ecs
{

void ComponentFactory::registerHelper(const std::string& name,
                                      ComponentHelper func)
{
    componentHelpers[hashConst(name.c_str())] = func;
}

void ComponentFactory::loadComponent(const std::string& name,
                                     entt::registry& registry,
                                     entt::entity e,
                                     const YAML::Node& node,
                                     mod::ResourceMap& resourceMap)
{
    auto it = componentHelpers.find(hashConst(name.c_str()));
    if (it != componentHelpers.end())
    {
        it->second.assetLoader(registry, e, node, resourceMap);
    }
    else
    {
        throw std::runtime_error("Unknown component: " + name);
    }
}

void ComponentFactory::registerAllComponents()
{
    registerComponent<ecs::EntityId>();
    registerComponent<ecs::Transform>();
    registerComponent<ecs::SectorId>();
    registerComponent<ecs::PhysicsBody>();
    registerComponent<ecs::AssetId>();
    registerComponent<ecs::PhyThrust>();
    registerComponent<ecs::MoveCtrl>();
    registerComponent<ecs::Collider>();
#ifdef SERVER
    registerComponent<ecs::Broadphase>(
        [](ecs::PtrHandle* ptrHandle, entt::registry* reg, entt::entity entity, world::Sector* sector)
        {
            auto* broadphase = reg->try_get<ecs::Broadphase>(entity);
            if (broadphase && sector)
            {
                sector->destroyBroadphaseProxy(broadphase);
            }
        });
#else
    registerComponent<ecs::Broadphase>();
#endif
    registerComponent<ecs::TransformCache>();
    registerComponent<ecs::MapIcon>();
    registerComponent<ecs::Textures>();
    registerComponent<ecs::Hull>();
    registerComponent<ecs::AnchorFixed>();
    registerComponent<ecs::tag::Selectable>();
    registerComponent<ecs::tag::obj::Ship>();
    registerComponent<ecs::tag::mod::MainThruster>();
    registerComponent<ecs::tag::mod::ManeuverThruster>();
#ifdef SERVER
    registerComponent<ecs::Ai>(
        [](ecs::PtrHandle* ptrHandle, entt::registry* reg, entt::entity entity, world::Sector* sector)
        {
            auto* ai = reg->try_get<ecs::Ai>(entity);
            if (ai && ai::TaskStackHandle(ai->stackHandle).isValid())
            {
                ai::TaskSystem* taskSystem = ptrHandle->taskSystem;
                if (sector)
                {
                    taskSystem = &sector->getTaskSystem();
                }
                auto stackHandle = ai::TaskStackHandle(ai->stackHandle);
                if (stackHandle.isValid())
                {
                    taskSystem->destroyTaskStack(stackHandle);
                }
            }
        });
#else
    registerComponent<ecs::Ai>();
#endif
    registerComponent<ecs::Station>();
    registerComponent<ecs::StationPart>();
    registerComponent<ecs::Module>();
    registerComponent<ecs::Storage>();
    registerComponent<ecs::Turret>();
    registerComponent<ecs::Projectile>();
    registerComponent<ecs::Asteroid>();
    registerComponent<ecs::Lifetime>();
    registerComponent<ecs::Item>();
    registerComponent<ecs::SimpleTexture>();
    registerComponent<ecs::Collector>();
    registerComponent<ecs::Flags>();
    registerComponent<ecs::CollAvoid>();
    registerComponent<ecs::FactionId>();
    registerComponent<ecs::Subordinates>();
    registerComponent<ecs::Superior>();
    registerComponent<ecs::Wreck>();
    registerComponent<ecs::Combat>();
    registerComponent<ecs::TurretGroups>();
    registerComponent<ecs::CollectFilter>();
    registerComponent<ecs::Hangar>();
}

AssetFactory::AssetFactory() {}

AssetFactory::~AssetFactory() {}

entt::entity AssetFactory::loadAsset(const std::string& path,
                                     mod::ResourceMap& resourceMap)
{
    YAML::Node node = YAML::LoadFile(path);
    entt::entity asset = entt::null;
    if (node.IsSequence())
    {
        asset = registry.create();
        for (auto component : node)
        {
            try
            {
                if (component["type"].as<std::string>() == "asset-id")
                {
                    const std::string name =
                        component["name"].as<std::string>();
                    assetMap[name] = {path, asset};
                    LG_I("Loaded asset '{}' from '{}'", name, path);
                }
                componentFactory.loadComponent(
                    component["type"].as<std::string>(),
                    registry,
                    asset,
                    component,
                    resourceMap);
            }
            catch (const std::runtime_error& e)
            {
                LG_E("Error loading asset component: {}", e.what());
            }
        }
    }
    return asset;
}

void AssetFactory::copyComponentsIntoEntity(entt::registry& registry,
                                            entt::entity entity,
                                            const std::string& assetId) const
{
    auto it = assetMap.find(assetId);
    if (it == assetMap.end())
    {
        return;
    }
    const entt::entity srcEntity = it->second.entity;
    if (!registry.valid(entity) || !this->registry.valid(srcEntity))
    {
        return;
    }
    for (const auto& [hash, helper] : componentFactory.getComponentHelpers())
    {
        if (helper.name == "asset-id")
        {
            continue;
        }
        helper.assetCopier(const_cast<entt::registry&>(this->registry),
                           srcEntity,
                           registry,
                           entity);
    }
}

string AssetFactory::assetList(const string& searchTerm) const
{
    string info = "List of available assets:\n";
    for (const auto& [name, entity] : assetMap)
    {
        if (searchTerm.empty() || searchTerm == "all"
            || name.find(searchTerm) != string::npos)
        {
            info += name + "\n";
        }
    }
    return info;
}

string AssetFactory::assetInfo(const string& assetId) const
{
    auto it = assetMap.find(assetId);
    if (it == assetMap.end())
    {
        return "Failed: Asset not found";
    }
    const AssetMapItem& item = it->second;
    string info = "Asset '" + assetId + "'";
    std::ifstream file(item.path);
    if (file.is_open())
    {
        string line;
        while (getline(file, line))
        {
            info += line + "\n";
        }
        return info;
    }
    else
    {
        return "Failed: Could not find asset info";
    }
}

bool AssetFactory::hasAsset(const std::string& assetId) const
{
    return assetMap.find(assetId) != assetMap.end();
}

}  // namespace ecs
