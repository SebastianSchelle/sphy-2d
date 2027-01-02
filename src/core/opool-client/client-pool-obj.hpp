#ifndef CLIENT_POOL_OBJ_HPP
#define CLIENT_POOL_OBJ_HPP

#include "comp-ident.hpp"
#include "comp-phy.hpp"
#include "comp-struct.hpp"
#include "free-vector.hpp"
#include "pool-objects.hpp"
#include "std-inc.hpp"
#include <lib-projectile.hpp>

namespace opool
{

// Larger than for entities, as there are additional samples for the exact
// creation and destruction time. Covers about 500 ms at 30 Hz.
constexpr uint8_t kPoolInterpolDepth = 16;

// An object must not blink when the server or the network is slow, see
// OpoolClient::interpolate
constexpr long kPoolMaxExtrapolation = 250000;  // [us]

struct vec2Mixer
{
    static constexpr long MAX_EXTRAPOLATION = kPoolMaxExtrapolation;
    vec2 pos;

    struct ExtraParam
    {
    };
    vec2Mixer
    mix(const vec2Mixer& other, float alpha, const ExtraParam& extra) const
    {
        const vec2 mixPos = glm::mix(pos, other.pos, alpha);
        return {.pos = mixPos};
    }
};

struct LineMixer
{
    static constexpr long MAX_EXTRAPOLATION = kPoolMaxExtrapolation;
    vec2 pos1;
    vec2 pos2;

    struct ExtraParam
    {
    };
    LineMixer
    mix(const LineMixer& other, float alpha, const ExtraParam& extra) const
    {
        // Late samples: a beam stays where it is
        alpha = std::min(alpha, 1.0f);
        const vec2 mixPos1 = glm::mix(pos1, other.pos1, alpha);
        const vec2 mixPos2 = glm::mix(pos2, other.pos2, alpha);
        return {mixPos1, mixPos2};
    }
};

struct ProjClient
{
    struct Params
    {
        ecs::Transform tr;
        long time;
        gobj::ProjectileHandle proj;
    };
    InterpolData<vec2Mixer, kPoolInterpolDepth> pos;
    float rot;
    gobj::ProjectileHandle proj;
    bool destroyed = false;

    ProjClient() {}
    ProjClient(const Params& p) : rot(p.tr.rot), proj(p.proj)
    {
        pos.addSample({p.tr.pos}, p.time);
    }
    void update(const Params& p)
    {
        pos.addSample({p.tr.pos}, p.time);
    }
    long newestTime() const
    {
        return pos.newestTime();
    }
    const auto& history() const
    {
        return pos;
    }
};
using ProjHandleClient = typename con::FreeVec<ProjClient>::Handle;

struct BeamClient
{
    struct Params
    {
        vec2 p1;
        vec2 p2;
        long time;
        gobj::BeamHandle beam;
    };
    InterpolData<LineMixer, kPoolInterpolDepth> line;
    gobj::BeamHandle beam;
    bool destroyed = false;

    BeamClient() {}
    BeamClient(const Params& p) : beam(p.beam)
    {
        line.addSample({p.p1, p.p2}, p.time);
    }
    void update(const Params& p)
    {
        line.addSample({p.p1, p.p2}, p.time);
    }
    long newestTime() const
    {
        return line.newestTime();
    }
    const auto& history() const
    {
        return line;
    }
};
using BeamHandleClient = typename con::FreeVec<BeamClient>::Handle;

struct ItemClient
{
    struct Params
    {
        ecs::Transform transform;
        gobj::ItemHandle item;
        uint32_t quantity;
        long time;
    };
    InterpolData<vec2Mixer, kPoolInterpolDepth> pos;
    float rot;
    gobj::ItemHandle item;
    uint32_t quantity;
    bool destroyed = false;

    ItemClient() {}
    ItemClient(const Params& p)
        : rot(p.transform.rot), item(p.item), quantity(p.quantity)
    {
        pos.addSample({p.transform.pos}, p.time);
    }
    void update(const Params& p)
    {
        pos.addSample({p.transform.pos}, p.time);
        quantity = p.quantity;
    }
    long newestTime() const
    {
        return pos.newestTime();
    }
    const auto& history() const
    {
        return pos;
    }
};
using ItemHandleClient = typename con::FreeVec<ItemClient>::Handle;

struct DroneMixer
{
    static constexpr long MAX_EXTRAPOLATION = kPoolMaxExtrapolation;
    vec2 pos;
    float rot = 0.0f;
    bool below = false;  // the ships
    bool welds = false;  // its tool touches a hull

    struct ExtraParam
    {
    };
    DroneMixer
    mix(const DroneMixer& other, float alpha, const ExtraParam& extra) const
    {
        return {.pos = glm::mix(pos, other.pos, alpha),
                // The short way around the circle, without extrapolation
                .rot =
                    rot
                    + std::min(alpha, 1.0f) * smath::angleError(other.rot, rot),
                .below = alpha < 1.0f ? below : other.below,
                .welds = alpha < 1.0f ? welds : other.welds};
    }
};

struct DroneClient
{
    struct Params
    {
        ecs::Transform transform;
        bool below;
        bool welds = false;
        gobj::DroneHandle type;
        gobj::RaceHandle race = gobj::RaceHandle::Invalid();
        long time;
    };
    InterpolData<DroneMixer, kPoolInterpolDepth> pos;
    gobj::DroneHandle type = gobj::DroneHandle::Invalid();
    gobj::RaceHandle race = gobj::RaceHandle::Invalid();  // of its ship
    bool destroyed = false;

    DroneClient() {}
    DroneClient(const Params& p) : type(p.type), race(p.race)
    {
        update(p);
    }
    void update(const Params& p)
    {
        pos.addSample({p.transform.pos, p.transform.rot, p.below, p.welds},
                      p.time);
    }
    long newestTime() const
    {
        return pos.newestTime();
    }
    const auto& history() const
    {
        return pos;
    }
};
using DroneHandleClient = typename con::FreeVec<DroneClient>::Handle;


}  // namespace opool

#endif