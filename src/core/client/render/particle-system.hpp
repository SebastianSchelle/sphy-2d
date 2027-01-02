#ifndef PARTICLE_SYSTEM_HPP
#define PARTICLE_SYSTEM_HPP

#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

namespace gfx
{

/** Appearance in shader/muzzle, the number is sent to the shader */
enum class ParticleKind : uint8_t
{
    Fire,   // light, power is the amount of it
    Smoke,  // for this and the following kinds power is the opacity
    Spark,  // light
    Stone,
    Metal,
    Scrap,  // larger parts of a wreck, they tumble
};

/** Glowing particle, smoke or debris, it exists until its life is over */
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
    float seed;   // 0..1 (exclusive), for different shapes
    // The speed gets closer to drift, e.g. the gas around a moving ship
    float drag = 0.0f;                       // [1/s]
    glm::vec2 drift = {0.0f, 0.0f};          // [m/s]
    float spin = 0.0f;                       // rotation of dir [rad/s]
    ParticleKind kind = ParticleKind::Fire;  // ignored by shader/particle
};

/** Data for the GPU, see shader/particle */
struct ParticleInstance
{
    glm::vec4 posDir;  // position relative to the origin, direction
    glm::vec4 shape;   // length, width, age (0..1), seed + kind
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

/** Particles of turrets and impacts, all are drawn at once */
struct EffectParticles
{
    ParticleSystem solid{12288};  // smoke and debris
    ParticleSystem light{8192};   // fire and sparks, drawn on top

    void emit(const Particle& particle);
    void update(float dt);
    void clear();
    const std::vector<ParticleInstance>&
    createInstances(const glm::dvec2& origin);

  private:
    std::vector<ParticleInstance> instances;
};

}  // namespace gfx

#endif
