#ifndef THRUSTER_FIRE_HPP
#define THRUSTER_FIRE_HPP

#include "particle-system.hpp"
#include <random>
#include <unordered_map>

namespace gfx
{

/** Creates the particles which are ejected from thrusters */
class ThrusterFire
{
  public:
    struct Nozzle
    {
        glm::dvec2 pos;  // global position of the exit [m]
        glm::vec2 dir;   // unit vector, the fire goes there
        float width;     // [m]
        float length;    // of the fire at full thrust [m]
        uint32_t colorABGR;
        float thrust;  // 0..1
    };

    /**
     * Call it for each visible thruster in each frame, also without thrust.
     *
     * @param id      identifies the thruster
     * @param detail  0..1, fewer particles for fire which is small on screen
     */
    void update(uint64_t id,
                const Nozzle& nozzle,
                float dt,
                float detail,
                ParticleSystem& particles);

    /** Forgets thrusters which were not updated since the last call */
    void endFrame();
    void clear();

  private:
    struct State
    {
        glm::dvec2 pos;
        glm::vec2 vel = {0.0f, 0.0f};
        glm::vec2 dir;
        float thrust = 0.0f;  // smoothed
        float pending = 0.0f;  // part of the next particle
        bool velValid = false;
        bool seen = true;
    };

    std::unordered_map<uint64_t, State> states;
    std::minstd_rand rng;
};

/**
 * Part of the maximum thrust (0..1) of a thruster, 0 if it can not push into
 * the direction of the thrust.
 *
 * @param thrust  of the ship along the axis of the thruster, local
 * @param max     maximum thrust of this axis
 * @param push    direction in which the thruster pushes along the axis, -1..1
 */
float calcNozzleThrust(float thrust, float max, float push);

}  // namespace gfx

#endif
