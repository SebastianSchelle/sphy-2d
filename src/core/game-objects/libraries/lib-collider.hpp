#ifndef LIB_COLLIDER_HPP
#define LIB_COLLIDER_HPP

#include <item-lib.hpp>
#include <lib-textures.hpp>
#include <magic_enum/magic_enum.hpp>
#include <std-inc.hpp>

namespace gobj
{

/**
 * Shape of an object: one or more convex parts, they can overlap. Shapes with
 * dents are made of several parts.
 */
struct Collider
{
    // Convex hull of all parts. For sizes and bounding boxes, and to sort out
    // most of the collisions before the parts are checked
    vector<vec2> vertices;
    vector<vector<vec2>> parts;
    float restitution = 0.5f;

    static Collider fromYaml(const YAML::Node& node,
                             mod::ResourceMap& resourceMap);

    float getSimpleMaxDist() const
    {
        float max = 0.0f;
        for (auto& vertex : vertices)
        {
            float ax = abs(vertex.x);
            float ay = abs(vertex.y);
            if (ax > max)
                max = ax;
            if (ay > max)
                max = ay;
        }
        return max;
    }
};

using ColliderHandle = typename con::ItemLib<Collider>::Handle;

}  // namespace gobj

EXT_FMT(gobj::Collider,
        "(vertices: {}, restitution: {})",
        o.vertices,
        o.restitution);

#endif  // LIB_COLLIDER_HPP