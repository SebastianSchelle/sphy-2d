#ifndef FAST_BODIES_HPP
#define FAST_BODIES_HPP

#include <aabb-tree.hpp>
#include <algorithm>
#include <comp-ident.hpp>
#include <entt/entt.hpp>
#include <std-inc.hpp>

namespace world
{

/** Body which is too fast to be found by the collision avoidance sweep */
struct FastBody
{
    ecs::EntityId id;
    entt::entity entity;  // may be gone in the next frame
    con::AABB aabb;
    con::AABB path;  // covers the movement within the time horizon
    vec2 vel;
};

/** All fast bodies of a sector, only the close ones are visited */
class FastBodies
{
  public:
    void clear()
    {
        bodies.clear();
        reach = 0.0f;
    }

    void add(const FastBody& body, float horizon)
    {
        bodies.push_back(body);
        reach = std::max(reach,
                         body.aabb.upper.x - body.aabb.lower.x
                             + glm::length(body.vel) * horizon);
    }

    /** After the last add() */
    void sort()
    {
        std::ranges::sort(bodies, {}, getX);
    }

    /**
     * Visits at least all bodies which can get into the area within the time
     * horizon, no matter in which direction they fly.
     */
    template <typename F> void visit(const con::AABB& area, F&& function) const
    {
        auto it =
            std::ranges::lower_bound(bodies, area.lower.x - reach, {}, getX);
        for (; it != bodies.end() && getX(*it) <= area.upper.x + reach; ++it)
        {
            function(*it);
        }
    }

  private:
    static float getX(const FastBody& body)
    {
        return body.aabb.lower.x;
    }

    vector<FastBody> bodies;  // sorted by x
    float reach = 0.0f;       // maximum movement + size [m]
};

}  // namespace world

#endif
