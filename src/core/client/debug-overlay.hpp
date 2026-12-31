#ifndef DEBUG_OVERLAY_HPP
#define DEBUG_OVERLAY_HPP

#include <array>
#include <debug-draw.hpp>
#include <render-engine.hpp>
#include <std-inc.hpp>
#include <world.hpp>

namespace sphyc
{

/**
 * Receives and draws debug snapshots streamed by the server, see
 * debug-draw.hpp.
 *
 * Snapshots are kept until their server time is rendered, so the overlay
 * matches the interpolated positions of the objects.
 */
class DebugOverlay
{
  public:
    void receive(bitsery::Deserializer<InputAdapter>& cmddes,
                 size_t dataEndPos);
    void draw(gfx::RenderEngine& renderer,
              const world::World& world,
              long rendertime,
              dbgdraw::Overlays enabled);
    void clear();

  private:
    struct Batch
    {
        dbgdraw::Kind kind;
        uint32_t sectorId;
        size_t begin;
        size_t end;
    };
    struct Snapshot
    {
        long time = 0;  // 0: unused
        vector<Batch> batches;
        vector<dbgdraw::Shape> shapes;
    };
    Snapshot* getSnapshot(long time);

    // Has to cover the render delay
    std::array<Snapshot, 16> snapshots;
    bool truncated = false;
};

}  // namespace sphyc

#endif
