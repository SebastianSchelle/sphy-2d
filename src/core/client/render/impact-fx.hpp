#ifndef IMPACT_FX_HPP
#define IMPACT_FX_HPP

#include "particle-system.hpp"
#include <random>
#include <vector>

namespace gfx
{

/** Sparks, smoke and debris where something is hit */
class ImpactFx
{
  public:
    /** Decides which debris flies off */
    enum class Material
    {
        Unknown,  // no debris
        Stone,    // asteroids
        Metal,    // ships and stations
    };

    struct Hit
    {
        glm::dvec2 pos;    // global position [m]
        glm::vec2 normal;  // unit vector, away from the target
        glm::vec2 vel;     // of the target [m/s], the debris moves with it
        Material material;
        float size;          // 1: small cannon
        uint32_t colorABGR;  // of the sparks
    };

    /** @param detail  0..1, fewer particles for hits which are small on screen
     */
    void projectile(const Hit& hit, float detail, EffectParticles& particles);
    /** Call it in each frame as long as the beam hits something */
    void
    beam(const Hit& hit, float dt, float detail, EffectParticles& particles);
    /** @param size  radius of the ship [m] */
    void explosion(const glm::dvec2& pos,
                   const glm::vec2& vel,
                   float size,
                   EffectParticles& particles);
    /**
     * A wreck falls apart into small metal parts which fly away
     * @param points  where they start, in the shape of the wreck
     * @param radius  of the wreck [m]
     */
    void breakUp(const std::vector<glm::dvec2>& points,
                 const glm::dvec2& center,
                 const glm::vec2& vel,
                 float radius,
                 EffectParticles& particles);

  private:
    float random(float min, float max);
    /** Number of particles in this frame, also for less than one per frame */
    int randomCount(float mean);
    /** Mostly close to the normal */
    glm::vec2 randomDir(const glm::vec2& normal, float maxAngle);
    /** All directions */
    glm::vec2 randomDir();

    void emitSpark(const Hit& hit, float maxAngle, EffectParticles& particles);
    void emitDebris(const Hit& hit, float maxAngle, EffectParticles& particles);
    void emitSmoke(const Hit& hit,
                   float size,
                   float speed,
                   float life,
                   float opacity,
                   EffectParticles& particles);

    std::minstd_rand rng;
};

}  // namespace gfx

#endif
