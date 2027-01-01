#include "debug-overlay.hpp"

namespace sphyc
{

using dbgdraw::Kind;
using dbgdraw::Shape;

// Do not draw outdated snapshots if the server stopped sending
constexpr long kMaxSnapshotAge = 1000000;

struct Style
{
    dbgdraw::Overlays overlay;
    uint32_t color;
    float thickness;  // [px]
    bool isLine;
};

static const Style& getStyle(Kind kind)
{
    static const std::array<Style, (size_t)Kind::Count> styles = {{
        {dbgdraw::BroadphaseTree, 0x18ffffff, 1.0f, false},  // TreeNode
        {dbgdraw::BroadphaseTree, 0x60ffff00, 1.0f, false},  // TreeLeaf
        {dbgdraw::SweepBoxes, 0x3000ffff, 1.0f, false},      // SweepBox
        {dbgdraw::CollPrediction, 0x802222ff, 1.0f, true},   // PredictionLine
        {dbgdraw::CollPrediction, 0x802222ff, 2.0f, false},  // PredictionHit
        {dbgdraw::CollPrediction, 0xff40ff40, 2.0f, true},   // AvoidanceNode
    }};
    return styles[(size_t)kind];
}

DebugOverlay::Snapshot* DebugOverlay::getSnapshot(long time)
{
    Snapshot* oldest = &snapshots[0];
    for (auto& snapshot : snapshots)
    {
        if (snapshot.time == time)
        {
            return &snapshot;
        }
        if (snapshot.time < oldest->time)
        {
            oldest = &snapshot;
        }
    }
    if (time < oldest->time)
    {
        return nullptr;
    }
    oldest->time = time;
    oldest->batches.clear();
    oldest->shapes.clear();
    return oldest;
}

void DebugOverlay::receive(bitsery::Deserializer<InputAdapter>& cmddes,
                           size_t dataEndPos)
{
    long time;
    uint8_t flags;
    uint8_t kind;
    uint32_t sectorId;
    con::AABB area;
    cmddes.value8b(time);
    cmddes.value1b(flags);
    cmddes.value1b(kind);
    cmddes.value4b(sectorId);
    cmddes.object(area);
    if (kind >= (uint8_t)Kind::Count || time <= 0)
    {
        return;
    }
    const bool isTruncated = flags & dbgdraw::FLG_TRUNCATED;
    if (isTruncated && !truncated)
    {
        LG_W("Debug overlay is incomplete, too many shapes. Zoom in.");
    }
    truncated = isTruncated;

    auto* snapshot = getSnapshot(time);
    if (!snapshot)
    {
        return;
    }
    const dbgdraw::Quantizer quant(area);
    const size_t begin = snapshot->shapes.size();
    while (cmddes.adapter().currentReadPos() + dbgdraw::kPrimitiveSize
           <= dataEndPos)
    {
        uint16_t ax, ay, bx, by;
        cmddes.value2b(ax);
        cmddes.value2b(ay);
        cmddes.value2b(bx);
        cmddes.value2b(by);
        snapshot->shapes.push_back({quant.dec(ax, ay), quant.dec(bx, by)});
    }
    snapshot->batches.push_back({.kind = (Kind)kind,
                                 .sectorId = sectorId,
                                 .begin = begin,
                                 .end = snapshot->shapes.size()});
}

void DebugOverlay::draw(gfx::RenderEngine& renderer,
                        const world::World& world,
                        long rendertime,
                        dbgdraw::Overlays enabled)
{
    const Snapshot* current = nullptr;
    for (const auto& snapshot : snapshots)
    {
        if (snapshot.time != 0 && snapshot.time <= rendertime
            && (!current || snapshot.time > current->time))
        {
            current = &snapshot;
        }
    }
    if (!current || rendertime - current->time > kMaxSnapshotAge)
    {
        return;
    }
    const float px = 1.0f / renderer.getWorldZoom();
    for (const auto& batch : current->batches)
    {
        const Style& style = getStyle(batch.kind);
        if (!(style.overlay & enabled))
        {
            continue;
        }
        const vec2 offs =
            world.getWorldPosSectorOffset(batch.sectorId,
                                          renderer.getSectorOffsetX(),
                                          renderer.getSectorOffsetY());
        const float thickness = style.thickness * px;
        for (size_t i = batch.begin; i < batch.end; ++i)
        {
            const Shape& shape = current->shapes[i];
            if (style.isLine)
            {
                renderer.drawLine(offs + shape.a,
                                  offs + shape.b,
                                  style.color,
                                  thickness);
            }
            else
            {
                renderer.drawShapeRectangle(
                    offs + (shape.a + shape.b) * 0.5f,
                    glm::max(shape.b - shape.a, vec2(px, px)),
                    style.color,
                    thickness);
            }
        }
    }
}

void DebugOverlay::clear()
{
    for (auto& snapshot : snapshots)
    {
        snapshot.time = 0;
        snapshot.batches.clear();
        snapshot.shapes.clear();
    }
}

}  // namespace sphyc
