#include "impact-fx.hpp"
#include <algorithm>
#include <cmath>

namespace gfx
{

namespace
{

constexpr float kPi = 3.14159265f;

uint32_t toABGR(const glm::vec3& color)
{
    const auto channel = [](float value)
    { return uint32_t(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return 0xff000000 | channel(color.b) << 16 | channel(color.g) << 8
           | channel(color.r);
}

}  // namespace

float ImpactFx::random(float min, float max)
{
    return std::uniform_real_distribution<float>(min, max)(rng);
}

int ImpactFx::randomCount(float mean)
{
    return int(mean + random(0.0f, 1.0f));
}

glm::vec2 ImpactFx::randomDir(const glm::vec2& normal, float maxAngle)
{
    // Mostly close to the normal
    const float angle =
        0.5f * maxAngle * (random(-1.0f, 1.0f) + random(-1.0f, 1.0f));
    const float s = std::sin(angle);
    const float c = std::cos(angle);
    return {c * normal.x - s * normal.y, s * normal.x + c * normal.y};
}

glm::vec2 ImpactFx::randomDir()
{
    const float angle = random(-kPi, kPi);
    return {std::cos(angle), std::sin(angle)};
}

void ImpactFx::emitSpark(const Hit& hit,
                         float maxAngle,
                         EffectParticles& particles)
{
    Particle p;
    p.kind = ParticleKind::Spark;
    p.dir = randomDir(hit.normal, maxAngle);
    p.pos = hit.pos;
    p.drift = hit.vel;
    p.vel = hit.vel + random(12.0f, 55.0f) * std::sqrt(hit.size) * p.dir;
    p.drag = 3.0f;
    p.width = 0.13f * hit.size * random(0.7f, 1.2f);
    p.length = 0.9f * hit.size * random(0.6f, 1.3f);
    p.growth = 0.25f;
    p.life = random(0.15f, 0.55f);
    p.colorABGR = hit.colorABGR;
    p.power = float(hit.colorABGR >> 24) / 255.0f * random(0.8f, 1.5f);
    p.seed = random(0.0f, 0.99f);
    particles.emit(p);
}

void ImpactFx::emitDebris(const Hit& hit,
                          float maxAngle,
                          EffectParticles& particles)
{
    if (hit.material == Material::Unknown)
    {
        return;
    }
    Particle p;
    p.dir = randomDir();
    p.pos = hit.pos;
    p.vel = hit.vel
            + random(3.0f, 17.0f) * std::sqrt(hit.size)
                  * randomDir(hit.normal, maxAngle);
    p.drift = hit.vel;
    p.drag = 0.4f;
    p.growth = 0.8f;
    p.life = random(0.6f, 1.7f);
    p.power = 1.0f;
    p.seed = random(0.0f, 0.99f);
    if (hit.material == Material::Stone)
    {
        p.kind = ParticleKind::Stone;
        // Many small ones, few large ones
        const float size = random(0.0f, 1.0f);
        p.width = hit.size * (0.12f + 0.25f * size * size);
        p.length = p.width * random(1.0f, 1.3f);
        p.spin = random(-6.0f, 6.0f);
        p.colorABGR =
            toABGR(random(0.28f, 0.55f) * glm::vec3(1.0f, 0.97f, 0.92f));
    }
    else
    {
        p.kind = ParticleKind::Metal;
        p.width = hit.size * random(0.08f, 0.17f);
        p.length = p.width * random(1.4f, 3.0f);
        p.spin = random(-16.0f, 16.0f);
        p.colorABGR =
            toABGR(random(0.45f, 0.8f) * glm::vec3(0.92f, 0.97f, 1.0f));
    }
    particles.emit(p);
}

void ImpactFx::emitSmoke(const Hit& hit,
                         float size,
                         float speed,
                         float life,
                         float opacity,
                         EffectParticles& particles)
{
    Particle p;
    p.kind = ParticleKind::Smoke;
    p.dir = randomDir();
    p.pos = hit.pos;
    p.vel = hit.vel + speed * random(0.5f, 1.3f) * randomDir(hit.normal, 0.9f);
    p.drift = hit.vel;
    p.drag = 1.5f;
    p.width = 0.5f * size * random(0.7f, 1.1f);
    p.length = p.width * random(1.0f, 1.25f);
    p.growth = random(2.2f, 3.2f);
    p.life = life * random(0.7f, 1.3f);
    p.colorABGR = toABGR(random(0.8f, 1.1f)
                         * (hit.material == Material::Metal
                                ? glm::vec3(0.34f, 0.34f, 0.37f)
                                : glm::vec3(0.52f, 0.49f, 0.45f)));
    p.power = opacity * random(0.7f, 1.0f);
    p.seed = random(0.0f, 0.99f);
    particles.emit(p);
}

void ImpactFx::projectile(const Hit& hit,
                          float detail,
                          EffectParticles& particles)
{
    detail = std::clamp(detail, 0.25f, 1.0f);
    const bool metal = hit.material == Material::Metal;

    Particle flash;
    flash.pos = hit.pos;
    flash.dir = hit.normal;
    flash.vel = hit.vel;
    flash.width = 0.9f * hit.size;
    flash.length = 1.1f * hit.size;
    flash.growth = 1.4f;
    flash.life = 0.09f;
    flash.colorABGR = hit.colorABGR;
    flash.power = 1.4f * float(hit.colorABGR >> 24) / 255.0f;
    flash.seed = random(0.0f, 0.99f);
    particles.emit(flash);

    for (int i = randomCount((metal ? 20.0f : 12.0f) * detail); i > 0; --i)
    {
        emitSpark(hit, 1.25f, particles);
    }
    for (int i = randomCount((metal ? 9.0f : 13.0f) * detail); i > 0; --i)
    {
        emitDebris(hit, 1.3f, particles);
    }
    for (int i = randomCount(3.0f * detail); i > 0; --i)
    {
        emitSmoke(hit, 1.3f * hit.size, 3.0f, 0.7f, 0.45f, particles);
    }
}

void ImpactFx::beam(const Hit& hit,
                    float dt,
                    float detail,
                    EffectParticles& particles)
{
    const float rate = std::clamp(detail, 0.25f, 1.0f) * dt;
    for (int i = randomCount(20.0f * rate); i > 0; --i)
    {
        emitSmoke(hit, 2.4f * hit.size, 6.0f, 1.8f, 0.95f, particles);
    }
    for (int i = randomCount(9.0f * rate); i > 0; --i)
    {
        emitDebris(hit, 1.1f, particles);
    }
    for (int i = randomCount(22.0f * rate); i > 0; --i)
    {
        emitSpark(hit, 1.3f, particles);
    }
}

void ImpactFx::explosion(const glm::dvec2& pos,
                         const glm::vec2& vel,
                         float size,
                         EffectParticles& particles)
{
    Hit hit{.pos = pos,
            .normal = {1.0f, 0.0f},
            .vel = vel,
            .material = Material::Metal,
            .size = std::clamp(0.14f * size, 1.0f, 6.0f),
            .colorABGR = 0xff3c96ff};
    const auto randomPos = [&]()
    { return pos + glm::dvec2(random(0.0f, 0.7f) * size * randomDir()); };
    const int num = std::clamp(int(3.0f * size), 30, 150);
    for (int i = 0; i < num; ++i)
    {
        Particle p;
        p.pos = randomPos();
        p.dir = randomDir();
        p.vel = vel + random(0.2f, 1.6f) * size * p.dir;
        p.drift = vel;
        p.drag = 2.5f;
        p.width = size * random(0.15f, 0.5f);
        p.length = p.width * random(1.0f, 1.5f);
        p.growth = 1.8f;
        p.life = random(0.2f, 1.1f);
        p.colorABGR = hit.colorABGR;
        p.power = random(0.2f, 0.5f);
        p.seed = random(0.0f, 0.99f);
        particles.emit(p);

        hit.pos = randomPos();
        hit.normal = randomDir();
        emitSpark(hit, kPi, particles);
        emitDebris(hit, kPi, particles);
        if (i % 2 == 0)
        {
            emitSmoke(hit, 0.5f * size, 0.5f * size, 2.5f, 0.6f, particles);
        }
    }
}

void ImpactFx::breakUp(const std::vector<glm::dvec2>& points,
                       const glm::dvec2& center,
                       const glm::vec2& vel,
                       float radius,
                       EffectParticles& particles)
{
    Hit hit{.pos = center,
            .normal = {1.0f, 0.0f},
            .vel = vel,
            .material = Material::Metal,
            .size = 1.0f,
            .colorABGR = 0xff50a8ff};
    radius = std::max(radius, 1.0f);
    for (const auto& point : points)
    {
        // The outer parts are faster, so the shape of the wreck expands
        const glm::vec2 offset(point - center);
        const glm::vec2 dir = offset / radius;
        Particle p;
        p.kind = ParticleKind::Scrap;
        p.pos = point;
        p.dir = randomDir();
        p.vel =
            vel + random(5.0f, 16.0f) * dir + random(0.5f, 4.0f) * randomDir();
        p.drift = vel;
        p.drag = 0.25f;
        // Many small ones, few large ones
        const float size = random(0.0f, 1.0f);
        p.width = 0.18f + 0.55f * size * size * size;
        p.length = p.width * random(1.1f, 2.2f);
        p.growth = 0.85f;
        p.spin = random(-2.5f, 2.5f);
        p.life = random(1.8f, 4.2f);
        p.colorABGR =
            toABGR(random(0.45f, 0.85f) * glm::vec3(0.93f, 0.97f, 1.0f));
        p.power = 1.0f;
        p.seed = random(0.0f, 0.99f);
        particles.emit(p);

        hit.pos = point;
        hit.normal =
            glm::length(offset) > 1e-3f ? glm::normalize(offset) : randomDir();
        emitSpark(hit, kPi, particles);
        if (random(0.0f, 1.0f) < 0.3f)
        {
            emitSmoke(hit, 2.5f, 4.0f, 1.8f, 0.4f, particles);
        }
    }
}

}  // namespace gfx
