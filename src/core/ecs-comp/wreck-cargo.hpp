#ifndef WRECK_CARGO_HPP
#define WRECK_CARGO_HPP

#include <algorithm>
#include <cmath>
#include <comp-storage.hpp>

/**
 * What happens to the cargo of a destroyed ship: a part is lost, a part is
 * spilled at once, the rest stays in the wreck until it is salvaged.
 * All functions get random numbers 0..1, so the result can be tested.
 */
namespace ecs::wreckcargo
{

struct Split
{
    uint32_t lost = 0;
    uint32_t spilled = 0;
    uint32_t kept = 0;
};

/** The mean of the results is the value, also for values below 1 */
inline uint32_t roundRandom(float value, float random)
{
    return (uint32_t)std::max(0.0f, std::floor(value + random));
}

/**
 * @param lostPart     0..1, this is the mean, it varies for each item
 * @param spilledPart  0..1, of the remaining items
 * @param random       returns numbers 0..1 (exclusive)
 */
template <typename F>
Split split(uint32_t quantity, float lostPart, float spilledPart, F&& random)
{
    constexpr float kVariation = 0.25f;
    const float part = std::clamp(
        lostPart * (1.0f + kVariation * (2.0f * random() - 1.0f)), 0.0f, 1.0f);
    Split result;
    result.lost =
        std::min(quantity, roundRandom(float(quantity) * part, random()));
    const uint32_t remaining = quantity - result.lost;
    result.spilled = std::min(
        remaining,
        roundRandom(float(remaining) * std::clamp(spilledPart, 0.0f, 1.0f),
                    random()));
    result.kept = remaining - result.spilled;
    return result;
}

/** Small stacks, but not more than maxStacks. Nothing is lost */
inline void addStacks(vector<StorageSlot>& stacks,
                      const GenericHandle& item,
                      uint32_t quantity,
                      uint32_t maxStacks)
{
    constexpr uint32_t kStackSize = 10;
    const uint32_t num = std::clamp(
        (quantity + kStackSize - 1) / kStackSize, 1u, std::max(1u, maxStacks));
    for (uint32_t i = 0; i < num; ++i)
    {
        const uint32_t part = quantity / num + (i < quantity % num ? 1 : 0);
        if (part > 0)
        {
            stacks.push_back({.itemHandle = item, .quantity = part});
        }
    }
}

}  // namespace ecs::wreckcargo

#endif
