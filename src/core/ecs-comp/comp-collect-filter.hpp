#ifndef COMP_COLLECT_FILTER_HPP
#define COMP_COLLECT_FILTER_HPP

#include <algorithm>
#include <std-inc.hpp>

namespace ecs
{

/**
 * Which items a ship collects on its own: when it touches them, with its beams
 * and with its drones. Without this component it collects everything. Orders to
 * collect a certain item ignore the filter.
 */
struct CollectFilter
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "collect-filter";
    static constexpr size_t kMaxBlocked = 1024;

    bool beam = true;
    bool drones = true;             // there are no drones yet
    vector<GenericHandle> blocked;  // types of items, new ones are collected

    bool accepts(const GenericHandle& item) const
    {
        return !std::ranges::contains(blocked, item);
    }
    void set(const GenericHandle& item, bool collect)
    {
        std::erase(blocked, item);
        if (!collect)
        {
            blocked.push_back(item);
        }
    }
    bool operator==(const CollectFilter&) const = default;
};

#define SER_COLLECT_FILTER                                                     \
    S1b(o.beam);                                                               \
    S1b(o.drones);                                                             \
    s.container(o.blocked, CollectFilter::kMaxBlocked);
EXT_SER(CollectFilter, SER_COLLECT_FILTER)
EXT_DES(CollectFilter, SER_COLLECT_FILTER)

}  // namespace ecs

#endif
