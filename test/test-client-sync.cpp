#include <client-pool-obj.hpp>
#include <event-queue.hpp>
#include <gtest/gtest.h>
#include <obj-pool-client.hpp>

using Interpol = InterpolData<opool::vec2Mixer>;
using ProjPool = opool::OpoolClient<opool::ProjClient>;

static opool::vec2Mixer at(float x)
{
    return {.pos = vec2(x, 0.0f)};
}

static bool getPos(const ProjPool& pool, GenericHandle32 h, long time, float& x)
{
    bool found = false;
    pool.visit(
        [&](const GenericHandle32& handle, const opool::ProjClient& proj)
        {
            opool::vec2Mixer mix;
            if (handle == h && proj.pos.interpolate(time, mix, {}))
            {
                x = mix.pos.x;
                found = true;
            }
            return true;
        });
    return found;
}

static opool::ProjClient::Params sample(float x, long time)
{
    return {.tr = {.pos = vec2(x, 0.0f), .rot = 0.0f},
            .time = time,
            .proj = gobj::ProjectileHandle::Invalid()};
}

TEST(InterpolData, ReorderedAndDuplicateSamples)
{
    Interpol data;
    opool::vec2Mixer res;
    for (long t : {100, 300, 200, 300, 400})
    {
        data.addSample(at((float)t), t);
    }
    for (long t = 100; t <= 400; t += 10)
    {
        ASSERT_TRUE(data.interpolate(t, res, {})) << t;
        EXPECT_NEAR(res.pos.x, (float)t, 0.01f);
    }
    EXPECT_FALSE(data.interpolate(99, res, {}));
    EXPECT_FALSE(data.interpolate(401, res, {}));
}

TEST(InterpolData, ReorderedInFullHistory)
{
    Interpol data;
    opool::vec2Mixer res;
    for (long t : {100, 200, 300, 400, 500, 150, 50})
    {
        data.addSample(at((float)t), t);
    }
    for (long t = 150; t <= 500; t += 10)
    {
        ASSERT_TRUE(data.interpolate(t, res, {})) << t;
        EXPECT_NEAR(res.pos.x, (float)t, 0.01f);
    }
}

TEST(InterpolData, ClockChange)
{
    Interpol data;
    opool::vec2Mixer res;
    data.addSample(at(1.0f), 100000000);
    data.addSample(at(2.0f), 1000);
    data.addSample(at(4.0f), 2000);
    ASSERT_TRUE(data.interpolate(1500, res, {}));
    EXPECT_NEAR(res.pos.x, 3.0f, 0.01f);
}

// A new projectile uses the slot, while the old one is still drawn in the past
TEST(OpoolClient, SlotReuseKeepsOldObject)
{
    ProjPool pool;
    const GenericHandle32 a{.idx = 3, .gen = 1};
    const GenericHandle32 b{.idx = 3, .gen = 2};
    float x;
    pool.updateObject(a, sample(0.0f, 1000));
    // Not drawn yet, must not have an influence
    EXPECT_FALSE(getPos(pool, a, 900, x));
    pool.updateObject(a, sample(100.0f, 2000));
    pool.updateObject(b, sample(500.0f, 2000));
    ASSERT_TRUE(getPos(pool, a, 1000, x));
    EXPECT_NEAR(x, 0.0f, 0.01f);
    ASSERT_TRUE(getPos(pool, a, 1990, x));
    EXPECT_NEAR(x, 99.0f, 0.01f);
    ASSERT_TRUE(getPos(pool, a, 2000, x));
    EXPECT_FALSE(getPos(pool, b, 1990, x));

    pool.updateObject(b, sample(600.0f, 3000));
    pool.deleteOutdated(2500);
    EXPECT_EQ(pool.size(), 1u);
    EXPECT_TRUE(getPos(pool, b, 2500, x));
}

TEST(EventQueue, SortedAndDelayed)
{
    sphyc::EventQueue queue;
    for (uint32_t id = 0; const long t : {300, 100, 200, 100})
    {
        queue.push({.time = t, .sectorId = id++});
    }
    vector<uint32_t> ids;
    auto clb = [&](const event::Event& ev) { ids.push_back(ev.sectorId); };
    queue.popUntil(99, clb);
    EXPECT_TRUE(ids.empty());
    queue.popUntil(200, clb);
    EXPECT_EQ(ids, (vector<uint32_t>{1, 3, 2}));
    queue.popUntil(300, clb);
    EXPECT_EQ(ids.back(), 0u);
    EXPECT_EQ(queue.size(), 0u);
}

TEST(GameEvent, SerializeMultiple)
{
    std::vector<uint8_t> buf;
    bitsery::Serializer<OutputAdapter> ser{OutputAdapter(buf)};
    event::writeEvent(ser,
                      {.time = 123456789012,
                       .sectorId = 7,
                       .data = event::BeamHitStop{.handle = {70000, 2},
                                                  .beam = {3, 4},
                                                  .pos = {1.0f, 2.0f},
                                                  .hitEntity = {5, 6},
                                                  .startTime = 99}});
    event::writeEvent(ser,
                      {.time = 5,
                       .sectorId = 8,
                       .data = event::ProjectileHit{.handle = {1, 2},
                                                    .proj = {3, 4},
                                                    .pos = {5.0f, 6.0f},
                                                    .vel = {7.0f, 8.0f},
                                                    .hitEntity = {9, 10}}});
    event::writeEvent(ser,
                      {.time = 6,
                       .sectorId = 9,
                       .data = event::TurretFire{.turret = {11, 12},
                                                 .pos = {1.0f, 2.0f},
                                                 .dir = {0.0f, 1.0f}}});
    event::writeEvent(ser,
                      {.time = 7,
                       .sectorId = 9,
                       .data = event::BeamStart{.handle = {80000, 3},
                                                .turret = {13, 14},
                                                .pos = {3.0f, 4.0f},
                                                .dir = {1.0f, 0.0f}}});
    event::writeEvent(ser,
                      {.time = 8,
                       .sectorId = 9,
                       .data = event::BeamStop{.handle = {80000, 3},
                                               .turret = {13, 14},
                                               .pos = {3.0f, 4.0f},
                                               .dir = {1.0f, 0.0f},
                                               .startTime = 7}});
    event::writeEvent(ser,
                      {.time = 9,
                       .sectorId = 9,
                       .data = event::Collision{.ent1 = {1, 2},
                                                .ent2 = {3, 4},
                                                .type1 =
                                                    ecs::CollisionLayer::Ship,
                                                .type2 = ecs::CollisionLayer::
                                                    Asteroid,
                                                .pos = {5.0f, 6.0f},
                                                .speed = 7.0f,
                                                .energy = 8.0f}});
    const size_t size = ser.adapter().writtenBytesCount();
    bitsery::Deserializer<InputAdapter> des{InputAdapter{buf.begin(), size}};
    event::Event ev;
    ASSERT_TRUE(event::readEvent(des, ev));
    EXPECT_EQ(ev.time, 123456789012);
    EXPECT_EQ(std::get<event::BeamHitStop>(ev.data).startTime, 99);
    EXPECT_EQ(std::get<event::BeamHitStop>(ev.data).handle.idx, 70000u);
    ASSERT_TRUE(event::readEvent(des, ev));
    EXPECT_EQ(ev.sectorId, 8u);
    EXPECT_EQ(std::get<event::ProjectileHit>(ev.data).hitEntity,
              ecs::EntityId(9, 10));
    ASSERT_TRUE(event::readEvent(des, ev));
    EXPECT_EQ(std::get<event::TurretFire>(ev.data).turret,
              (GenericHandle{11, 12}));
    EXPECT_EQ(std::get<event::TurretFire>(ev.data).dir, vec2(0.0f, 1.0f));
    ASSERT_TRUE(event::readEvent(des, ev));
    EXPECT_EQ(std::get<event::BeamStart>(ev.data).handle.idx, 80000u);
    ASSERT_TRUE(event::readEvent(des, ev));
    EXPECT_EQ(std::get<event::BeamStop>(ev.data).startTime, 7);
    ASSERT_TRUE(event::readEvent(des, ev));
    EXPECT_EQ(std::get<event::Collision>(ev.data).ent2, ecs::EntityId(3, 4));
    EXPECT_EQ(std::get<event::Collision>(ev.data).type2,
              ecs::CollisionLayer::Asteroid);
    EXPECT_EQ(std::get<event::Collision>(ev.data).energy, 8.0f);
    EXPECT_EQ(des.adapter().currentReadPos(), size);
}
