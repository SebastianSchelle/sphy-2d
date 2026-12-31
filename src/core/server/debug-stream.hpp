#ifndef DEBUG_STREAM_HPP
#define DEBUG_STREAM_HPP

#include <aabb-tree.hpp>
#include <client-def.hpp>
#include <debug-draw.hpp>
#include <net-shared.hpp>
#include <std-inc.hpp>

namespace ecs
{
struct PtrHandle;
}
namespace world
{
class Sector;
}

namespace sphys
{

/**
 * Streams debug overlays to subscribed clients, see debug-draw.hpp.
 *
 * Reads the live simulation state when a snapshot is due. Systems do not have
 * to record or store anything for the overlays, so they are free if not used.
 */
class DebugStream
{
  public:
    /** Not thread safe, sectors must not be updated in the meantime */
    void sendSnapshot(const def::ClientInfo& client,
                      ecs::PtrHandle* ptrHandle,
                      long frametime,
                      ConcurrentQueue<net::CmdQueueData>& sendQueue);

  private:
    /** Primitives of one kind in one sector */
    struct Batch
    {
        dbgdraw::Kind kind;
        uint32_t sectorId;
        con::AABB area;
        size_t begin;
        size_t end;
    };
    void collectTree(world::Sector* sector,
                     const con::AABB& view,
                     const con::AABB& area);
    void collectSweeps(world::Sector* sector, const con::AABB& area);
    void collectPredictions(world::Sector* sector,
                            const con::AABB& area,
                            ecs::PtrHandle* ptrHandle);
    void addBatch(dbgdraw::Kind kind,
                  world::Sector* sector,
                  const con::AABB& area,
                  const vector<dbgdraw::Shape>& add);

    // Reused to avoid allocations
    vector<Batch> batches;
    vector<dbgdraw::Shape> shapes;
    vector<dbgdraw::Shape> tmp1;
    vector<dbgdraw::Shape> tmp2;
};

}  // namespace sphys

#endif
