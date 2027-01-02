#ifndef DISTANT_ASTEROIDS_HPP
#define DISTANT_ASTEROIDS_HPP

#include "space-dust.hpp"
#include <array>
#include <glm/glm.hpp>

namespace gfx
{

/**
 * Layers of asteroids in the background (shader/distant-asteroids), from far to
 * near. They are only a picture, nothing can collide with them.
 *
 * As the dust clouds they have a position in the global world and a layer with
 * depth 0.1 moves and zooms with a tenth of the speed of the ships. Each cell
 * of a layer contains one asteroid at most.
 */
class DistantAsteroids
{
  public:
    struct Layer
    {
        float depth;
        float cellSize;  // as it looks at the distance of the ships [m]
        float chance;    // for an asteroid outside of the belts
        float haze;      // 0..1, far ones have less contrast
    };
    static constexpr size_t kNumLayers = 5;
    static constexpr std::array<Layer, kNumLayers> kLayers = {{
        {0.05f, 170.0f, 0.02f, 0.50f},
        {0.08f, 75.0f, 0.006f, 0.40f},
        {0.12f, 36.0f, 0.001f, 0.32f},
        {0.17f, 17.0f, 0.0f, 0.26f},
        {0.23f, 7.5f, 0.0f, 0.20f},
    }};
    /** Visible pixels of the asteroids, as it looks [m] */
    static constexpr float kTexel = 0.35f;
    /** All layers show the same belts, they move with this speed */
    static constexpr double kBeltDepth = 0.12;

    /** Same layout as u_rocks in the shader */
    struct Uniform
    {
        struct LayerData
        {
            glm::vec4 cell;  // of the screen center, see SpaceDust::toCell
            // xy: from the center to the top right in cells, z: chance, w: haze
            glm::vec4 view;
        };
        glm::vec4 belt;  // as LayerData::cell
        // xy: from the center to the top right in belt sizes, z: opacity
        glm::vec4 view;
        // Compared to half of the screen width, x: pixel, y: texel
        glm::vec4 size;
        std::array<LayerData, kNumLayers> layers;
    };
    static constexpr int kNumVec4 = sizeof(Uniform) / sizeof(glm::vec4);

    /**
     * @param camera         global position [m]
     * @param halfView       from the screen center to the top right corner [m]
     * @param metersPerPixel at the distance of the ships
     * @param beltSize       distance between the belts [m]
     */
    static Uniform calc(const glm::dvec2& camera,
                        const glm::vec2& halfView,
                        float metersPerPixel,
                        float strength,
                        double beltSize)
    {
        // Would only be flickering points on the map
        const float zoom = 1.0f / std::max(metersPerPixel, 1e-6f);
        Uniform result{
            .belt = SpaceDust::toCell(camera, beltSize),
            .view = {halfView / float(kBeltDepth * beltSize),
                     strength * glm::smoothstep(0.06f, 0.25f, zoom),
                     0.0f},
            .size = {metersPerPixel / halfView.x, kTexel / halfView.x, 0, 0}};
        for (size_t i = 0; i < kNumLayers; ++i)
        {
            const Layer& layer = kLayers[i];
            const double size = double(layer.cellSize) / layer.depth;
            const glm::dvec2 seed = double(i) * glm::dvec2(53.0, 29.0);
            result.layers[i] = {
                .cell = SpaceDust::toCell(camera + seed * size, size),
                .view = {halfView / layer.cellSize, layer.chance, layer.haze}};
        }
        return result;
    }
};

}  // namespace gfx

#endif
