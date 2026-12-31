#ifndef CAMERA_FOLLOW_HPP
#define CAMERA_FOLLOW_HPP

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <optional>

namespace gfx
{

/**
 * Camera which follows a ship like it is connected with a damped spring.
 *
 * It also takes over the velocity of the ship. So the ship is in the center at
 * any constant speed and only moves away from it while it accelerates. Does
 * not depend on the frame rate. All positions are global [m].
 */
class CameraFollow
{
  public:
    struct Config
    {
        // Higher: softer, 0: the ship is always in the center [s]
        float time = 0.35f;
        // Maximum distance to the ship, relative to half of the screen
        float maxOffset = 0.3f;
    };

    void setConfig(const Config& cfg)
    {
        config = cfg;
    }

    /** The next update() starts exactly at the ship */
    void reset()
    {
        ship.reset();
        vel = offset = offsetVel = glm::dvec2(0.0);
        missingTime = 0.0;
        velKnown = false;
    }

    /**
     * @param shipPos   not set if there is no data for this time
     * @param dt        since the last update, clock of shipPos [s]
     * @param halfView  half of the visible height or width, the smaller one
     * @return position of the camera, not set before the first ship position
     */
    std::optional<glm::dvec2>
    update(const std::optional<glm::dvec2>& shipPos, double dt, double halfView)
    {
        if (shipPos && (!ship || dt > kMaxTimeStep || isJump(*shipPos, dt)))
        {
            reset();
            ship = shipPos;
        }
        else if (ship && dt > 0.0)
        {
            move(shipPos, dt);
        }
        else if (ship && shipPos)
        {
            // The clock was adjusted
            ship = shipPos;
        }
        if (!ship)
        {
            return std::nullopt;
        }
        // Soft limit, the ship does not leave the screen at any zoom
        const double limit = std::max(1e-6, config.maxOffset * halfView);
        const double rel = glm::length(offset) / limit;
        return *ship + offset / std::sqrt(1.0 + rel * rel);
    }

  private:
    static constexpr double kMaxTimeStep = 0.5;       // [s]
    static constexpr double kMaxExtrapolation = 0.5;  // [s]
    static constexpr double kJumpDistance = 100.0;    // [m]
    static constexpr double kJumpSpeed = 5000.0;      // [m/s]

    bool isJump(const glm::dvec2& pos, double dt) const
    {
        const double dist = glm::length(pos - *ship);
        return dist > kJumpDistance
               && dist > kJumpSpeed * (std::max(dt, 0.0) + missingTime);
    }

    void move(const std::optional<glm::dvec2>& shipPos, double dt)
    {
        glm::dvec2 newVel = vel;
        if (shipPos)
        {
            newVel = (*shipPos - *ship) / dt;
            ship = shipPos;
            missingTime = 0.0;
        }
        else
        {
            // Late packets: the ship probably moves on
            missingTime += dt;
            if (missingTime > kMaxExtrapolation)
            {
                newVel = glm::dvec2(0.0);
            }
            *ship += newVel * dt;
        }
        // The camera keeps its own velocity if the one of the ship changes. Not
        // after the start, the ship may already be moving.
        if (velKnown)
        {
            offsetVel += vel - newVel;
        }
        velKnown = velKnown || shipPos.has_value();
        vel = newVel;
        if (config.time < 1e-3f)
        {
            offset = offsetVel = glm::dvec2(0.0);
            return;
        }
        // Exact solution of the critically damped spring
        const double omega = 1.0 / config.time;
        const double decay = std::exp(-omega * dt);
        const glm::dvec2 tmp = (offsetVel + omega * offset) * dt;
        offset = (offset + tmp) * decay;
        offsetVel = (offsetVel - omega * tmp) * decay;
    }

    Config config;
    std::optional<glm::dvec2> ship;
    glm::dvec2 vel = {0.0, 0.0};        // of the ship
    glm::dvec2 offset = {0.0, 0.0};     // of the camera to the ship
    glm::dvec2 offsetVel = {0.0, 0.0};  // relative to the ship
    double missingTime = 0.0;
    bool velKnown = false;
};

}  // namespace gfx

#endif
