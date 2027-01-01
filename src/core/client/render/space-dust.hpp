#ifndef SPACE_DUST_HPP
#define SPACE_DUST_HPP

#include <array>
#include <cmath>
#include <glm/glm.hpp>
#include <span>

namespace gfx
{

/**
 * Layers of the dust clouds (shader/space-dust), from far to near.
 *
 * Clouds have a position in the global world. A layer with depth 0.5 moves and
 * zooms half as fast as the ships, layers above 1 are in front of them.
 */
class SpaceDust
{
  public:
    struct Layer
    {
        float depth;
        float opacity;
        glm::dvec2 wind;  // [m/s]
    };
    static constexpr size_t kNumBack = 3;
    static constexpr size_t kNumFront = 2;
    static constexpr std::array<Layer, kNumBack + kNumFront> kLayers = {{
        {0.2f, 0.3f, {20.0, 8.0}},
        {0.4f, 0.26f, {-16.0, 12.0}},
        {0.7f, 0.2f, {12.0, -16.0}},
        {1.3f, 0.09f, {-20.0, -8.0}},
        {1.9f, 0.07f, {24.0, 16.0}},
    }};

    /** Compared to the size of a cloud, see the shader */
    static constexpr double kWarpSize = 1.8;
    static constexpr double kRegionSize = 1.5;
    static constexpr double kColorSize = 2.5;
    /** The noise repeats after this number of cells */
    static constexpr double kPeriod = 1024.0;

    /** Same layout as u_dust in the shader */
    struct Uniform
    {
        // Position of the screen center: cell (xy) and position inside (zw).
        // Separate, so it is precise everywhere in the world.
        glm::vec4 cloud;
        glm::vec4 warp;
        glm::vec4 region;
        glm::vec4 color;
        // In cloud sizes, xy: center to top right, z: opacity, w: pixel
        glm::vec4 view;
    };
    static constexpr int kVec4PerLayer = sizeof(Uniform) / sizeof(glm::vec4);

    static glm::vec4 toCell(const glm::dvec2& pos, double cellSize)
    {
        const glm::dvec2 p = pos / cellSize;
        const glm::dvec2 cell = glm::floor(p);
        return {glm::vec2(cell - kPeriod * glm::floor(cell / kPeriod)),
                glm::vec2(p - cell)};
    }

    /**
     * @param camera         global position [m]
     * @param halfView       from the screen center to the top right corner [m]
     * @param metersPerPixel at the distance of the ships
     * @param time           [s]
     * @param cloudSize      [m]
     */
    static Uniform calcLayer(size_t idx,
                             const glm::dvec2& camera,
                             const glm::vec2& halfView,
                             float metersPerPixel,
                             double time,
                             float strength,
                             float cloudSize)
    {
        const Layer& layer = kLayers[idx];
        const double size = cloudSize;
        // Layers are not copies of each other
        const glm::dvec2 seed = double(idx) * glm::dvec2(37.0, 91.0);
        const float pixel = std::max(metersPerPixel, 1e-6f) / cloudSize;
        // Small clouds look like scratches on the map
        const float fade = glm::smoothstep(150.0f, 500.0f, 1.0f / pixel);
        return {
            .cloud = toCell(camera - layer.wind * time + seed * size, size),
            // Another wind, so the clouds change their shape
            .warp = toCell(camera + 1.5 * layer.wind * time
                               + seed * size * kWarpSize,
                           size * kWarpSize),
            .region = toCell(camera, size * kRegionSize),
            .color = toCell(camera, size * kColorSize),
            .view = {halfView / (layer.depth * cloudSize),
                     layer.opacity * strength * fade,
                     pixel / layer.depth},
        };
    }
};

}  // namespace gfx

#endif
