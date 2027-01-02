#ifndef FACTION_LOGO_HPP
#define FACTION_LOGO_HPP

#include <cstddef>
#include <cstdint>
#include <numeric>
#include <random>
#include <utility>
#include <vector>

namespace dipl
{

/**
 * Random logo of a faction, until factions can choose one. It is the same for
 * all clients and after a restart. Two factions only share one if there are
 * more factions than logos.
 *
 * @param factionIdx  index of the faction handle
 * @param logoCnt     has to be larger than 0
 * @return index of the logo
 */
inline size_t pickLogo(uint32_t factionIdx, size_t logoCnt)
{
    std::vector<size_t> order(logoCnt);
    std::iota(order.begin(), order.end(), size_t{0});
    // Not std::shuffle, its result depends on the standard library
    std::mt19937 gen(20270102U);
    for (size_t i = logoCnt - 1; i > 0; --i)
    {
        std::swap(order[i], order[gen() % (i + 1)]);
    }
    return order[factionIdx % logoCnt];
}

}  // namespace dipl

#endif  // FACTION_LOGO_HPP
