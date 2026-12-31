#ifndef PARTICLE_SYSTEM_HPP
#define PARTICLE_SYSTEM_HPP

#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

namespace gfx
{

/** Glowing particle. It moves in a straight line until its life is over. */
struct Particle
{
    glm::dvec2 pos;  // global position [m], so sector borders do not matter
    glm::vec2 vel;   // [m/s]
    glm::vec2 dir;   // unit vector, the particle is stretched along it
    float width;     // [m]
    float length;    // [m]
    float growth;    // size at the end of the life, relative to the start
    float life;      // [s]
    float age = 0.0f;
    uint32_t colorABGR;
    float power;  // amount of light
    float seed;   // 0..1, for different shapes
};

/** Data for the GPU, see shader/particle */
struct ParticleInstance
{
    glm::vec4 posDir;  // position relative to the origin, direction
    glm::vec4 shape;   // length, width, age (0..1), seed
    glm::vec4 color;   // rgb, power
};

class ParticleSystem
{
  public:
    explicit ParticleSystem(size_t maxParticles = 16384);

    /** Ignored if there are too many particles */
    void emit(const Particle& particle);
    void update(float dt);
    void clear();
    size_t size() const
    {
        return particles.size();
    }
    const std::vector<Particle>& getParticles() const
    {
        return particles;
    }

    /** @param origin  global position of the origin of the renderer */
    const std::vector<ParticleInstance>&
    createInstances(const glm::dvec2& origin);

  private:
    size_t maxParticles;
    std::vector<Particle> particles;
    std::vector<ParticleInstance> instances;
};

}  // namespace gfx

#endif
