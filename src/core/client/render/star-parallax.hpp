#ifndef STAR_PARALLAX_HPP
#define STAR_PARALLAX_HPP

#include <cmath>
#include <glm/glm.hpp>
#include <optional>

namespace gfx
{

/**
 * Position of the star background (shader/distant-stars).
 *
 * The movement of the camera is added up instead of using its position. So the
 * stars are slower than the world by the same factor at each zoom, and they do
 * not move when only the zoom changes.
 */
class StarParallax
{
  public:
    /** The star pattern repeats after this distance (2 * tile in the shader) */
    static constexpr double kPeriod = 2.0 * double(0.85f);

    /** @param speed  of stars at a medium distance, 1: as fast as the world */
    void setSpeed(float speed)
    {
        // A layer at distance s moves by offset / (s * 0.5 * zoom) screen
        // widths, zoom is 0.08 in the shader. Medium distance: s = 0.25
        factor = speed * 0.25 * 0.5 * 0.08;
    }

    /**
     * @param camera       global position [m], continuous at sector borders
     * @param screenWidth  visible width of the world [m]
     */
    void update(const glm::dvec2& camera, double screenWidth)
    {
        if (last && screenWidth > 0.0)
        {
            offset += (camera - *last) * (factor / screenWidth);
            // Keeps the precision in the shader, not visible
            offset -= kPeriod * glm::round(offset / kPeriod);
        }
        last = camera;
    }

    glm::vec2 getOffset() const
    {
        return glm::vec2(offset);
    }

  private:
    double factor = 0.0;
    glm::dvec2 offset = {0.0, 0.0};
    std::optional<glm::dvec2> last;
};

}  // namespace gfx

#endif
