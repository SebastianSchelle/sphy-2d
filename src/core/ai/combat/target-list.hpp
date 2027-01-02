#ifndef TARGET_LIST_HPP
#define TARGET_LIST_HPP

#include <algorithm>
#include <comp-ident.hpp>
#include <limits>
#include <optional>
#include <std-inc.hpp>

namespace ai
{

struct SearchArea
{
    vec2 center;  // in the sector of the ship
    float radius;
};

/**
 * All ships of a sector which can be attacked, for the searches of one tick.
 * With thousands of ships it is too slow if each of them reads the registry.
 */
class TargetList
{
  public:
    struct Target
    {
        vec2 pos;
        ecs::EntityId id;
        GenericHandle faction;
        float strength = 0.0f;  // hull and shield points
    };

    bool isCurrent(uint32_t frame) const
    {
        return builtFrame == frame;
    }

    /** @param fill  adds all targets to the (empty) vector */
    template <typename F> void rebuild(uint32_t frame, F&& fill)
    {
        targets.clear();
        fill(targets);
        // Only a strip has to be searched for an area
        std::ranges::sort(targets, {}, [](const Target& t) { return t.pos.x; });
        builtFrame = frame;
    }

    /**
     * Target of another faction with the smallest distance * factor(id)
     * @return nullptr if there is none
     */
    template <typename F>
    const Target* findClosest(const vec2& pos,
                              const GenericHandle& ownFaction,
                              const std::optional<SearchArea>& area,
                              F&& factor) const
    {
        return findBest(
            ownFaction,
            area,
            [&](const Target& target)
            { return factor(target.id) * glm::distance(target.pos, pos); });
    }

    /** Target of another faction with the smallest score(target) */
    template <typename F>
    const Target* findBest(const GenericHandle& ownFaction,
                           const std::optional<SearchArea>& area,
                           F&& score) const
    {
        const auto getX = [](const Target& t) { return t.pos.x; };
        auto it = targets.begin();
        auto end = targets.end();
        if (area)
        {
            it = std::ranges::lower_bound(
                targets, area->center.x - area->radius, {}, getX);
            end = std::ranges::upper_bound(
                targets, area->center.x + area->radius, {}, getX);
        }
        const Target* best = nullptr;
        float bestScore = std::numeric_limits<float>::max();
        for (; it < end; ++it)
        {
            if (it->faction == ownFaction
                || (area
                    && glm::distance(it->pos, area->center) > area->radius))
            {
                continue;
            }
            const float value = score(*it);
            if (value < bestScore)
            {
                bestScore = value;
                best = &*it;
            }
        }
        return best;
    }

  private:
    vector<Target> targets;  // sorted by x
    std::optional<uint32_t> builtFrame;
};

}  // namespace ai

#endif
