#include "debug-stream.hpp"
#include <comp-collavoid.hpp>
#include <comp-phy.hpp>
#include <protocol.hpp>
#include <ptr-handle.hpp>
#include <registry-mapping.hpp>
#include <sector.hpp>
#include <sys-collavoid.hpp>
#include <world.hpp>

namespace sphys
{

using dbgdraw::Kind;
using dbgdraw::Shape;

// 8 byte each, limits a snapshot to about 64 kB
constexpr size_t kMaxShapesPerSnapshot = 8000;
constexpr float kHitMarkerHalfSize = 25.0f;

void DebugStream::sendSnapshot(const def::ClientInfo& client,
                               ecs::PtrHandle* ptrHandle,
                               long frametime,
                               ConcurrentQueue<net::CmdQueueData>& sendQueue)
{
    batches.clear();
    shapes.clear();

    auto& world = *ptrHandle->world;
    const auto& tl = client.clientViewRect.tl;
    const auto& br = client.clientViewRect.br;
    const float halfSize = world.getWorldShape().sectorSize / 2.0f;
    for (uint32_t secX = tl.pos.x; secX <= br.pos.x; ++secX)
    {
        for (uint32_t secY = tl.pos.y; secY <= br.pos.y; ++secY)
        {
            auto* sector = world.getSectorByCoords(secX, secY);
            if (!sector)
            {
                continue;
            }
            const con::AABB view{
                .lower = {secX == tl.pos.x ? tl.sectorPos.x : -halfSize,
                          secY == tl.pos.y ? tl.sectorPos.y : -halfSize},
                .upper = {secX == br.pos.x ? br.sectorPos.x : halfSize,
                          secY == br.pos.y ? br.sectorPos.y : halfSize}};
            // Coordinates are clamped to this area. The margin keeps clamped
            // edges outside of the view, even if the camera moves.
            con::AABB area = view;
            area.fatten(0.25f * view.perimeter());

            if (client.dbgOverlays & dbgdraw::BroadphaseTree)
            {
                collectTree(sector, view, area);
            }
            if (client.dbgOverlays & dbgdraw::SweepBoxes)
            {
                collectSweeps(sector, area);
            }
            if (client.dbgOverlays & dbgdraw::CollPrediction)
            {
                collectPredictions(sector, area, ptrHandle);
            }
        }
    }

    prot::MsgComposer mc(net::SendType::UDP, client.connectData.udpEndpoint);
    const uint8_t flags =
        shapes.size() > kMaxShapesPerSnapshot ? dbgdraw::FLG_TRUNCATED : 0;
    auto startBatch = [&](const Batch& batch)
    {
        const size_t minSize = prot::kCommandHeaderSize
                               + dbgdraw::kBatchHeaderSize
                               + dbgdraw::kPrimitiveSize;
        if (mc.hasData()
            && mc.ser->adapter().currentWritePos() + minSize
                   > prot::kMaxSerializedChunkBytes)
        {
            mc.execute(sendQueue);
            mc.resetData();
        }
        mc.startCommand(prot::cmd::DBG_DRAW, 0);
        mc.ser->value8b(frametime);
        mc.ser->value1b(flags);
        mc.ser->value1b((uint8_t)batch.kind);
        mc.ser->value4b(batch.sectorId);
        mc.ser->object(batch.area);
    };

    if (batches.empty())
    {
        // An empty snapshot is still needed to replace the previous one
        startBatch({.kind = Kind::TreeNode, .sectorId = 0, .area = {}});
    }
    for (const auto& batch : batches)
    {
        const size_t end = std::min(batch.end, kMaxShapesPerSnapshot);
        if (batch.begin >= end)
        {
            break;
        }
        const dbgdraw::Quantizer quant(batch.area);
        startBatch(batch);
        for (size_t i = batch.begin; i < end; ++i)
        {
            if (mc.ser->adapter().currentWritePos() + dbgdraw::kPrimitiveSize
                > prot::kMaxSerializedChunkBytes)
            {
                startBatch(batch);
            }
            const Shape& shape = shapes[i];
            mc.ser->value2b(quant.encX(shape.a.x));
            mc.ser->value2b(quant.encY(shape.a.y));
            mc.ser->value2b(quant.encX(shape.b.x));
            mc.ser->value2b(quant.encY(shape.b.y));
        }
    }
    mc.execute(sendQueue);
}

void DebugStream::addBatch(Kind kind,
                           world::Sector* sector,
                           const con::AABB& area,
                           const vector<Shape>& add)
{
    if (add.empty())
    {
        return;
    }
    const size_t begin = shapes.size();
    shapes.insert(shapes.end(), add.begin(), add.end());
    batches.push_back({.kind = kind,
                       .sectorId = sector->getId(),
                       .area = area,
                       .begin = begin,
                       .end = shapes.size()});
}

void DebugStream::collectTree(world::Sector* sector,
                              const con::AABB& view,
                              const con::AABB& area)
{
    tmp1.clear();
    tmp2.clear();
    sector->visitBroadphaseNodes(
        view,
        [this](const con::AABB& box, bool isLeaf)
        { (isLeaf ? tmp2 : tmp1).push_back({box.lower, box.upper}); });
    addBatch(Kind::TreeLeaf, sector, area, tmp2);
    addBatch(Kind::TreeNode, sector, area, tmp1);
}

void DebugStream::collectSweeps(world::Sector* sector, const con::AABB& area)
{
    tmp1.clear();
    auto* reg = sector->getRegistry()->getRegistry();
    sector->queryBroadphase(
        area,
        [this, reg, &area](const world::BpUserData& data)
        {
            if (data.type != world::BpUserType::Ecs
                || !reg->all_of<ecs::CollAvoid>(data.data.ent))
            {
                return;
            }
            const auto* phy = reg->try_get<ecs::PhysicsBody>(data.data.ent);
            const auto* bp = reg->try_get<ecs::Broadphase>(data.data.ent);
            if (!phy || !bp)
            {
                return;
            }
            const auto sweep = ecs::calculateSweep(
                bp->fatAABB, phy->vel, ecs::getSweepParams());
            for (int i = 0; i < sweep.count; ++i)
            {
                const auto& box = sweep.boxes[i];
                if (box.overlaps(area))
                {
                    tmp1.push_back({box.lower, box.upper});
                }
            }
        });
    addBatch(Kind::SweepBox, sector, area, tmp1);
}

void DebugStream::collectPredictions(world::Sector* sector,
                                     const con::AABB& area,
                                     ecs::PtrHandle* ptrHandle)
{
    if (!sector->isActive())
    {
        return;
    }
    // Position in the coordinate system of sector
    auto findPos = [&](ecs::EntityId id) -> std::optional<vec2>
    {
        const auto* slot = ptrHandle->registryMapping->getEntity(id);
        auto* sec = slot ? ptrHandle->world->getSector(slot->sectorId) : nullptr;
        if (!sec)
        {
            return std::nullopt;
        }
        auto* reg = sec->getRegistry()->getRegistry();
        const auto* tr = reg->try_get<ecs::Transform>(slot->entity);
        if (!tr)
        {
            return std::nullopt;
        }
        return ptrHandle->world->translateCoords(
            tr->pos, sec->getId(), sector->getId());
    };

    tmp1.clear();
    tmp2.clear();
    const vec2 markerSize(kHitMarkerHalfSize, kHitMarkerHalfSize);
    for (const auto& pred : sector->collPredictions)
    {
        if (!area.containsPoint(pred.pos))
        {
            continue;
        }
        tmp2.push_back({pred.pos - markerSize, pred.pos + markerSize});
        for (const auto id : {pred.self, pred.other})
        {
            if (const auto pos = findPos(id))
            {
                tmp1.push_back({*pos, pred.pos});
            }
        }
    }
    addBatch(Kind::PredictionHit, sector, area, tmp2);
    addBatch(Kind::PredictionLine, sector, area, tmp1);

    tmp1.clear();
    sector->getRegistry()
        ->getRegistry()
        ->view<ecs::MoveCtrl, ecs::Transform>()
        .each(
            [&](const ecs::MoveCtrl& move, const ecs::Transform& tr)
            {
                if (move.override && area.containsPoint(tr.pos))
                {
                    const auto& pos = move.override->pos;
                    tmp1.push_back(
                        {tr.pos,
                         ptrHandle->world->translateCoords(
                             pos.sectorPos,
                             ptrHandle->world->sectorCoordsToId(pos.pos),
                             sector->getId())});
                }
            });
    addBatch(Kind::AvoidanceNode, sector, area, tmp1);
}

}  // namespace sphys
