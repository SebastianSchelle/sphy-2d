#include "crosshair.hpp"
#include <algorithm>
#include <cmath>

namespace ui
{

void Crosshair::reset()
{
    active = false;
    target.reset();
    lock = 0.0f;
}

void Crosshair::update(const glm::dvec2& shipPos,
                       const vec2& front,
                       const vec2& stick,
                       const View& view,
                       const std::vector<Target>& targets,
                       float dt)
{
    const float scale = std::min(view.half.x, view.half.y);
    if (!active)
    {
        active = true;
        offset = 0.45f * scale * front;
    }
    const auto isVisible = [&view](const glm::dvec2& p)
    {
        const glm::dvec2 d = glm::abs(p - view.center);
        return d.x <= view.half.x && d.y <= view.half.y;
    };
    offset += stick * (config.speed * scale * dt);

    if (target)
    {
        const auto it = std::ranges::find(targets, target->id, &Target::id);
        if (!config.autoAim || it == targets.end() || !isVisible(it->pos))
        {
            // Stays where it is
            target.reset();
            offset = vec2(pos - shipPos);
        }
        else
        {
            target = *it;
            if (stick == vec2(0.0f, 0.0f))
            {
                offset *= std::exp(-10.0f * dt);
            }
            if (glm::length(offset)
                > it->radius + config.releaseDistance * scale)
            {
                offset = vec2(it->pos + glm::dvec2(offset) - shipPos);
                target.reset();
            }
        }
    }

    if (!target)
    {
        const glm::dvec2 border = 0.92 * glm::dvec2(view.half);
        pos = glm::clamp(shipPos + glm::dvec2(offset),
                         view.center - border,
                         view.center + border);
        offset = vec2(pos - shipPos);
        float best = config.autoAim ? config.snapDistance * scale : -1.0f;
        bool preferred = false;
        for (const auto& t : targets)
        {
            const float dist =
                std::max(0.0f, float(glm::length(t.pos - pos)) - t.radius);
            if (dist > config.snapDistance * scale || t.preferred < preferred
                || (t.preferred == preferred && dist > best)
                || !isVisible(t.pos) || !config.autoAim)
            {
                continue;
            }
            best = dist;
            preferred = t.preferred;
            target = t;
        }
        if (target)
        {
            offset = vec2(pos - target->pos);
        }
    }
    if (target)
    {
        pos = target->pos;
    }
    const float goal = target ? 1.0f : 0.0f;
    lock = goal + (lock - goal) * std::exp(-14.0f * dt);
}

glm::dvec2 Crosshair::calcLead(const glm::dvec2& shooterPos,
                               const vec2& shooterVel,
                               const Target& target,
                               float projectileSpeed)
{
    if (projectileSpeed <= 0.0f)
    {
        return target.pos;
    }
    // Projectiles also have the velocity of the ship
    const glm::dvec2 relVel(target.vel - shooterVel);
    glm::dvec2 aim = target.pos;
    for (int i = 0; i < 4; ++i)
    {
        const double time = glm::length(aim - shooterPos) / projectileSpeed;
        aim = target.pos + relVel * std::min(time, 5.0);
    }
    return aim;
}

}  // namespace ui
