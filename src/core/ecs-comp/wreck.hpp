#ifndef WRECK_HPP
#define WRECK_HPP

#include <comp-ai.hpp>
#include <comp-collavoid.hpp>
#include <comp-ident.hpp>
#include <comp-lifetime.hpp>
#include <comp-phy.hpp>
#include <comp-storage.hpp>
#include <comp-struct.hpp>
#include <comp-tag.hpp>
#include <comp-turret.hpp>

/**
 * A destroyed ship stays as a wreck: an entity with an ecs::Hull without hp and
 * an ecs::Lifetime. It keeps its look, collider and movement, everything else
 * is removed. Used by server and client, so both have the same components.
 */
namespace ecs::wreck
{

template <typename Reg, typename Ent> bool isWreck(Reg& reg, Ent entity)
{
    const auto* hull = reg.template try_get<Hull>(entity);
    return hull && hull->hp <= 0.0f;
}

/** The server has to destroy the task stack of the Ai before */
template <typename Reg, typename Ent> void stripShip(Reg& reg, Ent entity)
{
    reg.template remove<Ai,
                        CollAvoid,
                        MoveCtrl,
                        PhyThrust,
                        Storage,
                        FactionId,
                        tag::Selectable>(entity);
}

/** As stripShip(), for each module of the ship */
template <typename Reg, typename Ent> void stripModule(Reg& reg, Ent entity)
{
    // The barrel keeps its direction
    const auto* turret = reg.template try_get<Turret>(entity);
    auto* anchor = reg.template try_get<AnchorFixed>(entity);
    if (turret && anchor)
    {
        anchor->rot += turret->currentAngle;
    }
    reg.template remove<Ai, Turret, Collector>(entity);
}

}  // namespace ecs::wreck

#endif
