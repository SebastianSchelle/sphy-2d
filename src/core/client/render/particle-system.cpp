#include "particle-system.hpp"
#include <cmath>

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
    // Keeps the order, smoke would flicker otherwise
    size_t num = 0;
    for (size_t i = 0; i < particles.size(); ++i)
    {
        Particle& p = particles[i];
        p.age += dt;
        if (p.age >= p.life)
        {
            continue;
        }
        if (p.drag > 0.0f)
        {
            // Exact solution, does not depend on the frame rate
            const float decay = std::exp(-p.drag * dt);
            p.pos += glm::dvec2(
                p.drift * dt + (p.vel - p.drift) * ((1.0f - decay) / p.drag));
            p.vel = p.drift + (p.vel - p.drift) * decay;
        }
        else
        {
            p.pos += glm::dvec2(p.vel * dt);
        }
        if (p.spin != 0.0f)
        {
            const float s = std::sin(p.spin * dt);
            const float c = std::cos(p.spin * dt);
            p.dir = {c * p.dir.x - s * p.dir.y, s * p.dir.x + c * p.dir.y};
        }
        if (num != i)
        {
            particles[num] = p;
        }
        ++num;
    }
    particles.resize(num);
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
             .shape = {p.length * scale,
                       p.width * scale,
                       age,
                       p.seed + float(p.kind)},
             .color = {channel(0), channel(8), channel(16), p.power}});
    }
    return instances;
}

void EffectParticles::emit(const Particle& particle)
{
    const bool isLight = particle.kind == ParticleKind::Fire
                         || particle.kind == ParticleKind::Spark;
    (isLight ? light : solid).emit(particle);
}

void EffectParticles::update(float dt)
{
    solid.update(dt);
    light.update(dt);
}

void EffectParticles::clear()
{
    solid.clear();
    light.clear();
}

const std::vector<ParticleInstance>&
EffectParticles::createInstances(const glm::dvec2& origin)
{
    instances = solid.createInstances(origin);
    const auto& lights = light.createInstances(origin);
    instances.insert(instances.end(), lights.begin(), lights.end());
    return instances;
}

}  // namespace gfx
