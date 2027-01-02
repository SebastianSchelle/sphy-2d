#include <lib-asteroid.hpp>
#include <logging.hpp>
#include <cmath>

namespace gobj
{

namespace
{

float asteroidVolumeFromCollider(const Collider* collider)
{
    if (collider == nullptr || collider->vertices.empty())
    {
        return 0.0f;
    }
    const vec2 ext = smath::colliderLocalExtents(collider->vertices);
    const float r = 0.25f * (ext.x + ext.y);
    return (4.0f / 3.0f) * static_cast<float>(M_PI) * r * r * r;
}

void loadCompositionFromYaml(
    const YAML::Node& compositionNode,
    const con::ItemLib<gobj::Item>& itemLib,
    AsteroidComposition& composition)
{
    composition.clear();
    if (!compositionNode || !compositionNode.IsMap())
    {
        return;
    }
    for (const auto& entry : compositionNode)
    {
        if (!entry.first.IsScalar())
        {
            continue;
        }
        const string itemName = entry.first.as<string>();
        float fraction = 0.0f;
        TRY_YAML_DICT(fraction, entry.second, fraction);
        const ItemHandle itemHandle = itemLib.getHandle(itemName);
        if (!itemHandle.isValid())
        {
            LG_W("Item not found for asteroid composition: {}", itemName);
            continue;
        }
        composition.emplace_back(itemHandle, fraction);
    }
}

}  // namespace

void Asteroid::loadChildrenFromYaml(
    Asteroid& asteroid,
    const YAML::Node& node,
    const con::ItemLib<Asteroid>& asteroidLib)
{
    if (asteroid.type != AsteroidType::Parent)
    {
        return;
    }
    auto* parent =
        std::get_if<AsteroidParentdata>(&asteroid.content);
    if (parent == nullptr)
    {
        return;
    }
    parent->children.clear();
    const YAML::Node childrenNode = node["children"];
    if (!childrenNode || !childrenNode.IsMap())
    {
        return;
    }
    for (const auto& entry : childrenNode)
    {
        if (!entry.first.IsScalar())
        {
            continue;
        }
        const string asteroidName = entry.first.as<string>();
        float count = 0.0f;
        TRY_YAML_DICT(count, entry.second, count);
        count = std::min(count, 255.0f);
        if (!(count > 0.0f))
        {
            continue;
        }
        const AsteroidHandle childHandle = asteroidLib.getHandle(asteroidName);
        if (!childHandle.isValid())
        {
            LG_W("Asteroid not found for child: {}", asteroidName);
            continue;
        }
        parent->children.emplace_back(childHandle, count);
    }
}

Asteroid Asteroid::fromYaml(const YAML::Node& node,
                            const con::ItemLib<gobj::Item>& itemLib,
                            const con::ItemLib<gobj::Textures>& texturesLib,
                            con::ItemLib<gobj::Collider>& colliderLib)
{
    Asteroid asteroid;
    TRY_YAML_DICT(asteroid.name, node["name"], asteroid.name);
    TRY_YAML_DICT(
        asteroid.description, node["description"], asteroid.description);
    string texturesName = "";
    TRY_YAML_DICT(texturesName, node["textures"], "");
    if (texturesName != "")
    {
        asteroid.textures = texturesLib.getHandle(texturesName);
    }
    string colliderName = "";
    TRY_YAML_DICT(colliderName, node["collider"], "");
    if (colliderName != "")
    {
        asteroid.collider = colliderLib.getHandle(colliderName);
    }

    string typeStr = string(magic_enum::enum_name(asteroid.type));
    TRY_YAML_DICT(typeStr, node["type"], typeStr);
    asteroid.type =
        magic_enum::enum_cast<AsteroidType>(typeStr)
            .value_or(AsteroidType::Fragment);

    if (asteroid.type == AsteroidType::Parent)
    {
        asteroid.content = AsteroidParentdata{};
    }
    else
    {
        AsteroidFragmentdata fragment{};
        loadCompositionFromYaml(node["composition"], itemLib, fragment.composition);
        asteroid.content = std::move(fragment);
    }

    const Collider* colliderData =
        asteroid.collider.isValid() ? colliderLib.getItem(asteroid.collider)
                                    : nullptr;
    asteroid.volume = asteroidVolumeFromCollider(colliderData);
    TRY_YAML_DICT(asteroid.volume, node["volume"], asteroid.volume);
    TRY_YAML_DICT(
        asteroid.spawnWeight, node["spawn-weight"], asteroid.spawnWeight);

    return asteroid;
}

AsteroidHandle pickRandomAsteroid(con::ItemLib<Asteroid>& lib,
                                  misc::RandGen& gen)
{
    const auto handles = lib.getHandles();
    const auto getWeight = [&lib](const AsteroidHandle& handle)
    {
        const auto* asteroid = lib.getItem(handle);
        return asteroid ? std::max(asteroid->spawnWeight, 0.0f) : 0.0f;
    };
    float total = 0.0f;
    for (const auto& handle : handles)
    {
        total += getWeight(handle);
    }
    auto picked = AsteroidHandle::Invalid();
    if (total <= 0.0f)
    {
        return picked;
    }
    float value = gen.float_range(0.0f, total);
    for (const auto& handle : handles)
    {
        const float weight = getWeight(handle);
        if (weight <= 0.0f)
        {
            continue;
        }
        picked = handle;
        value -= weight;
        if (value < 0.0f)
        {
            break;
        }
    }
    return picked;
}

}  // namespace gobj
