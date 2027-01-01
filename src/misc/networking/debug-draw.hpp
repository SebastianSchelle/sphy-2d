#ifndef DEBUG_DRAW_HPP
#define DEBUG_DRAW_HPP

#include <aabb-tree.hpp>
#include <algorithm>
#include <cmath>
#include <std-inc.hpp>

/**
 * Debug overlays, shared between server and client.
 *
 * Clients subscribe to overlays (DBG_SUBSCRIBE). For subscribed clients only,
 * the server periodically builds a snapshot of the visible area from its live
 * state and streams it unreliably (DBG_DRAW). A snapshot is identified by its
 * server time and may consist of multiple batches:
 *
 *   i64 snapshot time | u8 flags | u8 kind | u32 sector id | AABB area
 *   | n * 4 * u16 (primitives, quantized relative to area)
 *
 * Every snapshot replaces the previous one, so there is no object lifetime to
 * track and a lost packet only affects a single snapshot.
 */
namespace dbgdraw
{

typedef uint16_t Overlays;
constexpr Overlays NoOverlays = 0;  // "None" is a macro in X11 headers
constexpr Overlays BroadphaseTree = 0x0001;
constexpr Overlays SweepBoxes = 0x0002;
constexpr Overlays CollPrediction = 0x0004;
/** Drawn from data the client already has, never requested from the server */
constexpr Overlays Colliders = 0x0008;
constexpr Overlays TurretAngles = 0x0010;
constexpr Overlays ServerOverlays =
    BroadphaseTree | SweepBoxes | CollPrediction;

enum class Kind : uint8_t
{
    TreeNode,        // rect
    TreeLeaf,        // rect
    SweepBox,        // rect
    PredictionLine,  // line
    PredictionHit,   // rect
    AvoidanceNode,   // line, from the ship to its temporary target
    Count,
};

constexpr uint8_t FLG_TRUNCATED = 0x01;  // not all primitives were sent

/** Corners of a rectangle or start and end of a line */
struct Shape
{
    vec2 a;
    vec2 b;
};

constexpr size_t kBatchHeaderSize = 8 + 1 + 1 + 4 + 16;
constexpr size_t kPrimitiveSize = 4 * 2;

/** Maps coordinates inside of area to 16 bit. Outside is clamped. */
class Quantizer
{
  public:
    Quantizer(const con::AABB& area)
        : lower(area.lower),
          size(glm::max(area.upper - area.lower, vec2(1e-3f, 1e-3f)))
    {
    }
    uint16_t encX(float x) const
    {
        return enc((x - lower.x) / size.x);
    }
    uint16_t encY(float y) const
    {
        return enc((y - lower.y) / size.y);
    }
    vec2 dec(uint16_t x, uint16_t y) const
    {
        return lower + size * vec2(x / 65535.0f, y / 65535.0f);
    }

  private:
    static uint16_t enc(float rel)
    {
        return (uint16_t)std::lround(std::clamp(rel, 0.0f, 1.0f) * 65535.0f);
    }
    vec2 lower;
    vec2 size;
};

}  // namespace dbgdraw

#endif
