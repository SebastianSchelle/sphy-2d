#ifndef UI_CROSSHAIR_HPP
#define UI_CROSSHAIR_HPP

#include <comp-ident.hpp>
#include <optional>
#include <std-inc.hpp>

namespace ui
{

/**
 * Aim point of the controller. It is moved relative to the ship and snaps to
 * targets close to it. Distances in the config are relative to the smaller half
 * of the view, so it feels the same at each zoom.
 */
class Crosshair
{
  public:
    struct Config
    {
        float speed = 1.2f;  // with the full stick, half views per second
        bool autoAim = true;
        float snapDistance = 0.1f;      // to the border of the target
        float releaseDistance = 0.18f;  // has to be larger than snapDistance
        bool lead = true;               // aim ahead of moving targets
    };
    struct Target
    {
        ecs::EntityId id;
        glm::dvec2 pos;  // global [m]
        vec2 vel;        // [m/s]
        float radius;    // [m]
        bool preferred;  // wins against others, e.g. ships against asteroids
    };
    struct View
    {
        glm::dvec2 center;  // global [m]
        vec2 half;          // half of the size [m]
    };

    void setConfig(const Config& cfg)
    {
        config = cfg;
    }
    const Config& getConfig() const
    {
        return config;
    }
    /** The next update starts in front of the ship */
    void reset();
    /**
     * @param stick  -1..1, x: right, y: down, as the world
     * @param front  unit vector, direction of the ship
     */
    void update(const glm::dvec2& shipPos,
                const vec2& front,
                const vec2& stick,
                const View& view,
                const std::vector<Target>& targets,
                float dt);

    /** False before the first update */
    bool isActive() const
    {
        return active;
    }
    /** Global position */
    const glm::dvec2& getPos() const
    {
        return pos;
    }
    /** Target of the auto aim */
    const std::optional<Target>& getTarget() const
    {
        return target;
    }
    /** 0: free, 1: at a target, changes smoothly */
    float getLock() const
    {
        return lock;
    }

    /** Where to aim so that a projectile hits the moving target */
    static glm::dvec2 calcLead(const glm::dvec2& shooterPos,
                               const vec2& shooterVel,
                               const Target& target,
                               float projectileSpeed);

  private:
    Config config;
    bool active = false;
    glm::dvec2 pos = glm::dvec2(0.0);
    vec2 offset = vec2(0.0f, 0.0f);  // from the ship or the target
    std::optional<Target> target;
    float lock = 0.0f;
};

}  // namespace ui

#endif
