#ifndef MUZZLE_FIRE_HPP
#define MUZZLE_FIRE_HPP

#include "particle-system.hpp"
#include <random>

namespace gfx
{

/** Creates the fire and the smoke when a turret fires */
class MuzzleFire
{
  public:
    struct Shot
    {
        glm::dvec2 pos;           // global position of the barrel exit [m]
        glm::vec2 dir;            // unit vector, direction of the projectile
        glm::vec2 vel;            // of the ship [m/s], the gas moves with it
        uint32_t fireColorABGR;   // alpha is the brightness
        float fireWidth;          // [m]
        float fireLength;         // [m], 0: no fire
        uint32_t smokeColorABGR;  // alpha is the opacity
        float smokeSize;          // diameter of the cloud [m], 0: no smoke
    };

    /** @param detail  0..1, fewer particles for fire which is small on screen
     */
    void fire(const Shot& shot, float detail, EffectParticles& particles);

  private:
    void emitFire(const Shot& shot, float detail, EffectParticles& particles);
    void emitSmoke(const Shot& shot, float detail, EffectParticles& particles);
    float random(float min, float max);

    std::minstd_rand rng;
};

}  // namespace gfx

#endif
