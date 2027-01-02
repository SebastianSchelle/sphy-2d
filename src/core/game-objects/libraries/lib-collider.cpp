#include <lib-collider.hpp>

namespace gobj
{

Collider Collider::fromYaml(const YAML::Node& node,
                            mod::ResourceMap& resourceMap)
{
    Collider collider;
    std::vector<std::vector<vec2>> parts;
    TRY_YAML_DICT(parts, node["parts"], std::vector<std::vector<vec2>>());
    if (parts.empty())
    {
        std::vector<vec2> vertices;
        TRY_YAML_DICT(vertices, node["vertices"], std::vector<vec2>());
        parts.push_back(std::move(vertices));
    }
    std::vector<vec2> all;
    for (auto& part : parts)
    {
        // Collision detection and hit tests only work with convex polygons
        part = sat2d::convexHull(std::move(part));
        if (part.size() >= 3)
        {
            all.insert(all.end(), part.begin(), part.end());
            collider.parts.push_back(std::move(part));
        }
    }
    collider.vertices = sat2d::convexHull(std::move(all));
    TRY_YAML_DICT(collider.restitution, node["restitution"], 0.5f);
    return collider;
}

}  // namespace gobj