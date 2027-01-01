#include "muzzle-fire.hpp"
#include <algorithm>
#include <cmath>

namespace gfx
{

float MuzzleFire::random(float min, float max)
{
    return std::uniform_real_distribution<float>(min, max)(rng);
}

void MuzzleFire::fire(const Shot& shot,
                      float detail,
                      EffectParticles& particles)
{
    detail = std::clamp(detail, 0.25f, 1.0f);
    if (shot.fireLength > 0.0f && shot.fireWidth > 0.0f)
    {
        emitFire(shot, detail, particles);
    }
    if (shot.smokeSize > 0.0f)
    {
        emitSmoke(shot, detail, particles);
    }
}

void MuzzleFire::emitFire(const Shot& shot,
                          float detail,
                          EffectParticles& particles)
{
    const float width = shot.fireWidth;
    const float length = shot.fireLength;
    const glm::vec2 side = {-shot.dir.y, shot.dir.x};
    const float power = float(shot.fireColorABGR >> 24) / 255.0f;

    Particle p;
    p.colorABGR = shot.fireColorABGR;
    p.drift = shot.vel;

    // Flash directly at the exit
    p.pos = shot.pos + glm::dvec2(shot.dir * (0.3f * width));
    p.vel = shot.vel;
    p.dir = shot.dir;
    p.width = 2.2f * width;
    p.length = 2.6f * width;
    p.growth = 1.3f;
    p.life = 0.07f;
    p.power = 1.6f * power;
    p.seed = random(0.0f, 0.99f);
    particles.emit(p);

    // Jet, the particles are fast at first and are slowed down by the gas
    constexpr float drag = 12.0f;
    const int numJet = std::max(4, int(22.0f * detail));
    for (int i = 0; i < numJet; ++i)
    {
        const float offset = random(-0.5f, 0.5f) + random(-0.5f, 0.5f);
        const float border = std::abs(offset);
        const glm::vec2 dir = glm::normalize(shot.dir + 0.22f * offset * side);
        // With this drag it gets as far as reach in total
        const float reach =
            length * (float(i) + random(0.2f, 1.0f)) / float(numJet);
        p.dir = dir;
        p.pos = shot.pos + glm::dvec2(side * (offset * 0.35f * width));
        p.vel = shot.vel + reach * drag * (1.0f - 0.4f * border) * dir;
        p.drag = drag;
        p.width = width * random(0.55f, 0.9f);
        p.length = p.width * random(1.3f, 2.2f);
        p.growth = 1.5f;
        p.life = random(0.1f, 0.24f) * (1.0f - 0.4f * border);
        p.power = power * random(0.6f, 1.0f) / std::sqrt(detail);
        p.seed = random(0.0f, 0.99f);
        particles.emit(p);
    }

    // Two small jets to the sides
    const int numSide = std::max(2, int(6.0f * detail));
    for (int i = 0; i < 2 * numSide; ++i)
    {
        const float sign = i % 2 == 0 ? 1.0f : -1.0f;
        const glm::vec2 dir =
            glm::normalize(sign * side + random(0.25f, 0.65f) * shot.dir);
        p.dir = dir;
        p.pos = shot.pos;
        p.vel = shot.vel + 0.35f * length * random(0.3f, 1.0f) * drag * dir;
        p.drag = drag;
        p.width = 0.5f * width * random(0.6f, 1.0f);
        p.length = 2.0f * p.width;
        p.growth = 1.2f;
        p.life = random(0.06f, 0.13f);
        p.power = 0.7f * power;
        p.seed = random(0.0f, 0.99f);
        particles.emit(p);
    }

    // Glowing sparks fly further than the fire
    const int numSparks = int(7.0f * detail);
    for (int i = 0; i < numSparks; ++i)
    {
        p.dir = glm::normalize(shot.dir + random(-0.3f, 0.3f) * side);
        p.pos = shot.pos;
        p.vel = shot.vel + length * random(4.0f, 9.0f) * p.dir;
        p.drag = 3.0f;
        p.width = 0.12f * width;
        p.length = 0.9f * width;
        p.growth = 0.3f;
        p.life = random(0.15f, 0.4f);
        p.power = 1.2f * power;
        p.seed = random(0.0f, 0.99f);
        particles.emit(p);
    }
}

void MuzzleFire::emitSmoke(const Shot& shot,
                           float detail,
                           EffectParticles& particles)
{
    const float size = shot.smokeSize;
    const glm::vec2 side = {-shot.dir.y, shot.dir.x};
    Particle p;
    p.colorABGR = shot.smokeColorABGR;
    p.drift = shot.vel;
    p.kind = ParticleKind::Smoke;
    p.drag = 4.0f;
    const int num = std::max(3, int(9.0f * detail));
    for (int i = 0; i < num; ++i)
    {
        const float along = (float(i) + random(0.0f, 1.0f)) / float(num);
        const float offset = random(-0.5f, 0.5f);
        const float angle = random(0.0f, 6.2831853f);
        // The clouds have no preferred direction
        p.dir = {std::cos(angle), std::sin(angle)};
        p.pos = shot.pos + glm::dvec2(shot.dir * (0.1f * size));
        p.vel =
            shot.vel
            + size * p.drag * (1.1f * along * shot.dir + 0.35f * offset * side);
        p.width = size * random(0.3f, 0.45f);
        p.length = p.width * random(1.0f, 1.25f);
        p.growth = random(2.0f, 2.8f);
        p.life = random(0.7f, 1.5f) * (1.1f - 0.4f * along);
        p.power =
            float(shot.smokeColorABGR >> 24) / 255.0f * random(0.7f, 1.0f);
        p.seed = random(0.0f, 0.99f);
        particles.emit(p);
    }
}

}  // namespace gfx
