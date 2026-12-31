#include "thruster-fire.hpp"
#include <algorithm>
#include <cmath>

namespace gfx
{

namespace
{

constexpr float kMinThrust = 0.03f;
constexpr float kLife = 0.3f;  // [s]
// Faster movement is a jump, e.g. a new position from the server
constexpr double kMaxSpeed = 3000.0;

}  // namespace

float calcNozzleThrust(float thrust, float max, float push)
{
    // Thrusters at a right angle to the axis do not take part
    if (max <= 0.0f || std::abs(push) < 0.3f || !std::isfinite(thrust))
    {
        return 0.0f;
    }
    return std::clamp((push > 0.0f ? thrust : -thrust) / max, 0.0f, 1.0f);
}

void ThrusterFire::update(uint64_t id,
                          const Nozzle& nozzle,
                          float dt,
                          float detail,
                          ParticleSystem& particles)
{
    const auto [it, isNew] =
        states.try_emplace(id, State{.pos = nozzle.pos, .dir = nozzle.dir});
    State& state = it->second;
    state.seen = true;
    if (isNew || dt <= 0.0f)
    {
        return;
    }

    const glm::dvec2 move = nozzle.pos - state.pos;
    const glm::dvec2 lastPos = state.pos;
    const glm::vec2 lastDir = state.dir;
    state.pos = nozzle.pos;
    state.dir = nozzle.dir;
    if (glm::length(move) > kMaxSpeed * dt)
    {
        state.velValid = false;
        return;
    }
    const glm::vec2 vel = glm::vec2(move / double(dt));
    state.vel = state.velValid ? glm::mix(state.vel, vel, 0.4f) : vel;
    state.velValid = true;

    // The control of the server can switch the thrust in each tick
    const float smoothTime = nozzle.thrust > state.thrust ? 0.05f : 0.1f;
    state.thrust +=
        (nozzle.thrust - state.thrust) * (1.0f - std::exp(-dt / smoothTime));
    if (state.thrust < kMinThrust)
    {
        state.pending = 0.0f;
        return;
    }

    detail = std::clamp(detail, 0.2f, 1.0f);
    std::uniform_real_distribution<float> rnd(0.0f, 1.0f);
    const float level = std::sqrt(state.thrust);
    const float length = nozzle.length * (0.25f + 0.75f * level);
    const float width = nozzle.width * (0.7f + 0.3f * level);
    // Enough overlapping particles for a closed flame
    const float count = std::clamp(9.0f * length / width, 12.0f, 80.0f);
    state.pending += count / kLife * detail * dt;
    const int num = static_cast<int>(state.pending);
    state.pending -= float(num);
    for (int i = 0; i < num; ++i)
    {
        // Evenly spread over the frame
        const float t = (float(i) + rnd(rng)) / float(num);
        const glm::vec2 dir =
            glm::normalize(glm::mix(lastDir, nozzle.dir, t)
                           + glm::vec2(1e-6f, 0.0f));
        const glm::vec2 side = {-dir.y, dir.x};
        // -1..1, mostly in the center
        const float offset = rnd(rng) + rnd(rng) - 1.0f;
        // Particles at the border are slower and live shorter: pointed flame
        const float border = std::abs(offset);
        const float life =
            kLife * (1.0f - 0.55f * border) * (0.65f + 0.5f * rnd(rng));
        const float speed =
            length / kLife * (1.0f - 0.25f * border) * (0.9f + 0.2f * rnd(rng));
        const float spread = (rnd(rng) - 0.5f) * 0.1f - 0.05f * offset;

        Particle p;
        p.dir = dir;
        // The particle keeps the velocity of the ship
        p.vel = state.vel + speed * (dir + spread * side);
        p.age = (1.0f - t) * dt;
        p.pos = lastPos + move * double(t)
                + glm::dvec2(side * (offset * 0.32f * width) + p.vel * p.age);
        p.width = width * (0.6f + 0.25f * rnd(rng));
        p.length = p.width * (1.7f + 0.8f * level);
        p.growth = 0.55f;
        p.life = life;
        p.colorABGR = nozzle.colorABGR;
        p.power = float(nozzle.colorABGR >> 24) / 255.0f
                  * (0.55f + 0.45f * level) / std::sqrt(detail);
        p.seed = rnd(rng);
        particles.emit(p);
    }
}

void ThrusterFire::endFrame()
{
    std::erase_if(states, [](const auto& s) { return !s.second.seen; });
    for (auto& [id, state] : states)
    {
        state.seen = false;
    }
}

void ThrusterFire::clear()
{
    states.clear();
}

}  // namespace gfx
