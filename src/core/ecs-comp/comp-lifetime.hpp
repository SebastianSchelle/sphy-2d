#ifndef COMP_LIFETIME_HPP
#define COMP_LIFETIME_HPP

#include <algorithm>
#include <std-inc.hpp>

namespace ecs
{

/** The entity is removed after this time, e.g. a wreck */
struct Lifetime
{
    static const uint16_t VERSION = 2;
    static constexpr string NAME = "lifetime";
    float lifetime = 0.0f;  // remaining [s]
    float duration = 0.0f;  // at the start [s]

    /** 0: new, 1: at the end */
    float getAge() const
    {
        return duration > 0.0f
                   ? std::clamp(1.0f - lifetime / duration, 0.0f, 1.0f)
                   : 1.0f;
    }
};

#define SER_LIFETIME                                                           \
    S4b(o.lifetime);                                                           \
    S4b(o.duration);
EXT_SER(Lifetime, SER_LIFETIME)
EXT_DES(Lifetime, SER_LIFETIME)

}  // namespace ecs

EXT_FMT(ecs::Lifetime, "lifetime: {} of {}", o.lifetime, o.duration);

#endif  // COMP_LIFETIME_HPP
