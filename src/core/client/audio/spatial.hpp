#ifndef SPATIAL_HPP
#define SPATIAL_HPP

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>

namespace audio
{

struct SpatialConfig
{
    // Silent from this distance on. The loudness decreases on the whole way,
    // so a smaller value also dampens close sounds more.
    float hearingDistance = 1000.0f;
    // Full loudness up to this distance
    float fullDistance = 50.0f;
    // 1: linear decrease, higher values: faster at the beginning
    float falloff = 3.0f;
    // Height of the camera above the world, relative to half of the visible
    // width. Zooming out therefore makes the sounds quieter.
    float heightFactor = 0.25f;
    // 0: mono, 1: a sound far to the left is not audible on the right
    float panStrength = 0.85f;
};

/** Camera, in world units from the center of the sector (0, 0) */
struct Listener
{
    glm::dvec2 pos{0.0, 0.0};
    float height = 0.0f;
};

struct StereoGain
{
    float left = 0.0f;
    float right = 0.0f;
};

/** Distance to the camera, including its height */
inline float calcDistance(const Listener& listener, const glm::dvec2& pos)
{
    // Double precision, positions may be far away from the world center
    const glm::vec2 d = glm::vec2(pos - listener.pos);
    return std::sqrt(d.x * d.x + d.y * d.y
                     + listener.height * listener.height);
}

/** Loudness of a mono sound on both tracks (constant power panning) */
inline StereoGain calcStereoGain(const Listener& listener,
                                 const glm::dvec2& pos,
                                 const SpatialConfig& cfg)
{
    const float dist = calcDistance(listener, pos);
    if (!(dist < cfg.hearingDistance))
    {
        return {};
    }
    const float full =
        std::clamp(cfg.fullDistance, 0.001f, 0.99f * cfg.hearingDistance);
    const float rel =
        std::max(0.0f, dist - full) / (cfg.hearingDistance - full);
    const float gain = std::pow(1.0f - rel, cfg.falloff);

    // The full distance smooths the change of sides close to the camera
    const float dx = (float)(pos.x - listener.pos.x);
    const float pan = std::clamp(
        cfg.panStrength * dx / std::max(dist, full), -1.0f, 1.0f);
    const float angle = (pan + 1.0f) * 0.25f * (float)M_PI;
    return {gain * std::cos(angle), gain * std::sin(angle)};
}

}  // namespace audio

#endif
