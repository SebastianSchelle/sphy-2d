#include "particle-system.hpp"

namespace gfx
{

ParticleSystem::ParticleSystem(size_t maxParticles) : maxParticles(maxParticles)
{
}

void ParticleSystem::emit(const Particle& particle)
{
    if (particles.size() < maxParticles && particle.age < particle.life)
    {
        particles.push_back(particle);
    }
}

void ParticleSystem::update(float dt)
{
    for (size_t i = 0; i < particles.size();)
    {
        Particle& p = particles[i];
        p.age += dt;
        if (p.age >= p.life)
        {
            // The order does not matter, light is added
            p = particles.back();
            particles.pop_back();
            continue;
        }
        p.pos += glm::dvec2(p.vel * dt);
        ++i;
    }
}

void ParticleSystem::clear()
{
    particles.clear();
}

const std::vector<ParticleInstance>&
ParticleSystem::createInstances(const glm::dvec2& origin)
{
    instances.clear();
    instances.reserve(particles.size());
    for (const Particle& p : particles)
    {
        const float age = p.age / p.life;
        const float scale = glm::mix(1.0f, p.growth, age);
        const auto channel = [&p](int shift)
        { return float((p.colorABGR >> shift) & 0xff) / 255.0f; };
        instances.push_back(
            {.posDir = glm::vec4(glm::vec2(p.pos - origin), p.dir),
             .shape = {p.length * scale, p.width * scale, age, p.seed},
             .color = {channel(0), channel(8), channel(16), p.power}});
    }
    return instances;
}

}  // namespace gfx
