#include <lib-collider.hpp>

namespace gobj
{

Collider Collider::fromYaml(const YAML::Node& node,
                            mod::ResourceMap& resourceMap)
{
    Collider collider;
    TRY_YAML_DICT(collider.vertices, node["vertices"], std::vector<vec2>());
    // Collision detection and hit tests only work with convex polygons
    collider.vertices = sat2d::convexHull(std::move(collider.vertices));
    TRY_YAML_DICT(collider.restitution, node["restitution"], 0.5f);
    return collider;
}

}  // namespace gobj