#include <camera-follow.hpp>
#include <client-pool-obj.hpp>
#include <comp-struct.hpp>
#include <event-queue.hpp>
#include <gtest/gtest.h>
#include <impact-fx.hpp>
#include <muzzle-fire.hpp>
#include <obj-pool-client.hpp>
#include <pool-objects.hpp>
#include <space-dust.hpp>
#include <star-parallax.hpp>
#include <task-path.hpp>
#include <thruster-fire.hpp>
#include <wreck.hpp>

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

struct LateMixer : opool::vec2Mixer
{
    static constexpr long MAX_EXTRAPOLATION = 250;
    LateMixer
    mix(const LateMixer& other, float alpha, const ExtraParam& extra) const
    {
        return {opool::vec2Mixer::mix(other, alpha, extra)};
    }
};

TEST(InterpolData, ContinuesWhenSamplesAreLate)
{
    InterpolData<LateMixer> data;
    LateMixer res;
    data.addSample({at(100.0f)}, 100);
    EXPECT_FALSE(data.interpolate(110, res, {}));  // movement is unknown
    data.addSample({at(130.0f)}, 130);
    for (long t = 100; t <= 380; t += 10)
    {
        ASSERT_TRUE(data.interpolate(t, res, {})) << t;
        EXPECT_NEAR(res.pos.x, (float)t, 0.01f);
    }
    EXPECT_FALSE(data.interpolate(381, res, {}));
    data.addSample({at(400.0f)}, 400);
    ASSERT_TRUE(data.interpolate(265, res, {}));
    EXPECT_NEAR(res.pos.x, 265.0f, 0.01f);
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
                                                  .hitEntity = {5, 6}}});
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
    event::writeEvent(ser,
                      {.time = 10,
                       .sectorId = 9,
                       .data = event::HullState{
                           .entity = {1, 2}, .hp = 3.0f, .shield = 4.0f}});
    event::writeEvent(
        ser,
        {.time = 11,
         .sectorId = 9,
         .data = event::ShipWrecked{.entity = {3, 4}, .duration = 5.0f}});
    const size_t size = ser.adapter().writtenBytesCount();
    bitsery::Deserializer<InputAdapter> des{InputAdapter{buf.begin(), size}};
    event::Event ev;
    ASSERT_TRUE(event::readEvent(des, ev));
    EXPECT_EQ(ev.time, 123456789012);
    EXPECT_EQ(std::get<event::BeamHitStop>(ev.data).hitEntity.index, 5u);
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
    ASSERT_TRUE(event::readEvent(des, ev));
    EXPECT_EQ(std::get<event::HullState>(ev.data).entity, ecs::EntityId(1, 2));
    EXPECT_EQ(std::get<event::HullState>(ev.data).shield, 4.0f);
    ASSERT_TRUE(event::readEvent(des, ev));
    EXPECT_EQ(std::get<event::ShipWrecked>(ev.data).entity,
              ecs::EntityId(3, 4));
    EXPECT_EQ(std::get<event::ShipWrecked>(ev.data).duration, 5.0f);
    EXPECT_EQ(des.adapter().currentReadPos(), size);
}

TEST(TaskPath, Serialisation)
{
    using taskpath::Kind;
    taskpath::Path path{.ship = {3, 4},
                        .pos = {.pos = {1, 2}, .sectorPos = vec2(5.0f, 6.0f)}};
    path.nodes.push_back(
        {.kind = Kind::Goto,
         .pos = {.pos = {7, 8}, .sectorPos = vec2(9.0f, 10.0f)}});
    path.nodes.push_back({.kind = Kind::Attack, .target = {11, 12}});
    taskpath::Path full = path;
    full.nodes.resize(taskpath::kMaxNodes + 5,
                      {.kind = Kind::Follow, .target = {1, 1}});

    std::vector<uint8_t> buf;
    bitsery::Serializer<OutputAdapter> ser{OutputAdapter(buf)};
    taskpath::writePath(ser, path);
    const size_t firstSize = ser.adapter().writtenBytesCount();
    taskpath::writePath(ser, full);
    const size_t size = ser.adapter().writtenBytesCount();
    EXPECT_LE(size - firstSize, taskpath::kMaxPathSize);

    bitsery::Deserializer<InputAdapter> des{InputAdapter{buf.begin(), size}};
    taskpath::Path read;
    ASSERT_TRUE(taskpath::readPath(des, read));
    EXPECT_EQ(read.ship, ecs::EntityId(3, 4));
    EXPECT_EQ(read.pos, path.pos);
    ASSERT_EQ(read.nodes.size(), 2u);
    EXPECT_EQ(read.nodes[0].kind, Kind::Goto);
    EXPECT_EQ(read.nodes[0].target, ecs::EntityId::Invalid());
    EXPECT_EQ(read.nodes[0].pos, path.nodes[0].pos);
    EXPECT_EQ(read.nodes[1].kind, Kind::Attack);
    EXPECT_EQ(read.nodes[1].target, ecs::EntityId(11, 12));
    ASSERT_TRUE(taskpath::readPath(des, read));
    EXPECT_EQ(read.nodes.size(), taskpath::kMaxNodes);
    EXPECT_EQ(des.adapter().currentReadPos(), size);

    // Cut off data must not be accepted
    bitsery::Deserializer<InputAdapter> cut{
        InputAdapter{buf.begin(), firstSize - 4}};
    EXPECT_FALSE(taskpath::readPath(cut, read));
}

TEST(ItemClaim, ReservedForFaction)
{
    const GenericHandle miner(1, 1);
    const GenericHandle other(2, 1);
    const ecs::EntityId ship(3, 1);
    opool::ItemClaim claim;
    EXPECT_TRUE(claim.canCollect(ship, other, 1000));
    claim.reserve(GenericHandle::Invalid(), 1000, 500);  // no faction
    EXPECT_TRUE(claim.canCollect(ship, other, 1000));
    claim.reserve(miner, 1000, 0);  // switched off
    EXPECT_TRUE(claim.canCollect(ship, other, 1000));

    claim.reserve(miner, 1000, 500);
    EXPECT_TRUE(claim.canCollect(ship, miner, 1499));
    EXPECT_FALSE(claim.canCollect(ship, other, 1499));
    EXPECT_FALSE(claim.canCollect(ship, GenericHandle::Invalid(), 1499));
    EXPECT_TRUE(claim.canCollect(ship, other, 1500));
}

TEST(ItemClaim, OnlyForGrabbingShip)
{
    const GenericHandle faction(1, 1);
    const ecs::EntityId ship(3, 1);
    const ecs::EntityId friendly(4, 1);
    opool::ItemClaim claim;
    claim.reserve(faction, 0, 10 * TIM_1S);
    claim.grab(ship, 0);
    EXPECT_TRUE(claim.canCollect(ship, faction, 1));
    EXPECT_FALSE(claim.canCollect(friendly, faction, 1));
    // The beam has lost it
    const long later = opool::ItemClaim::kGrabTime;
    EXPECT_FALSE(claim.isGrabbed(later));
    EXPECT_TRUE(claim.canCollect(friendly, faction, later));
}

TEST(StarParallax, ContinuousAtSectorBorders)
{
    constexpr double sectorSize = 5000.0;
    gfx::StarParallax stars;
    stars.setSpeed(0.03f);
    glm::vec2 lastOffset = {0.0f, 0.0f};
    int sector = 1000;
    float pos = 0.0f;
    // Many sectors at 100 m per frame
    for (int i = 0; i < 5000; ++i)
    {
        pos += 100.0f;
        if (pos > sectorSize / 2.0)
        {
            pos -= sectorSize;
            ++sector;
        }
        stars.update({sector * sectorSize + pos, 0.0}, 2000.0);
        const glm::vec2 offset = stars.getOffset();
        EXPECT_LE(std::abs(offset.x), gfx::StarParallax::kPeriod / 2.0 + 1e-6);
        double step = offset.x - lastOffset.x;
        step -= gfx::StarParallax::kPeriod
                * std::round(step / gfx::StarParallax::kPeriod);
        if (i > 0)
        {
            // 100 m of 2000 m, medium layer
            EXPECT_NEAR(step, 0.05 * 0.03 * 0.01, 3e-7);
        }
        EXPECT_EQ(offset.y, 0.0f);
        lastOffset = offset;
    }
}

TEST(StarParallax, ZoomDoesNotMoveStars)
{
    gfx::StarParallax stars;
    stars.setSpeed(0.03f);
    stars.update({1e6, -1e6}, 100.0);
    EXPECT_EQ(stars.getOffset(), glm::vec2(0.0f, 0.0f));
    stars.update({1e6 + 50.0, -1e6}, 100.0);
    const auto offset = stars.getOffset();
    EXPECT_GT(offset.x, 0.0f);
    stars.update({1e6 + 50.0, -1e6}, 5000.0);
    EXPECT_EQ(stars.getOffset(), offset);
}

constexpr float kCloudSize = 6000.0f;
constexpr double kColorCell = kCloudSize * gfx::SpaceDust::kColorSize;

/** Position of the clouds in the world [m], without the repetition */
static double cloudPos(const gfx::SpaceDust::Uniform& layer)
{
    return (double(layer.color.x) + double(layer.color.z))
           * kColorCell;
}

TEST(SpaceDust, PreciseAndContinuousFarAway)
{
    const auto at = [](double x)
    {
        return gfx::SpaceDust::calcLayer(
            0, {x, -x}, {100.0f, 50.0f}, 0.1f, 0.0, 1.0f, kCloudSize);
    };
    for (const double start : {0.0, 1e7, -1e7})
    {
        for (int i = 0; i < 20000; ++i)
        {
            const double x = start + i * 0.5;
            const auto a = at(x);
            EXPECT_GE(a.color.x, 0.0f);
            EXPECT_LT(a.color.x, gfx::SpaceDust::kPeriod);
            double step = cloudPos(at(x + 0.5)) - cloudPos(a);
            const double period =
                gfx::SpaceDust::kPeriod * kColorCell;
            step -= period * std::round(step / period);
            ASSERT_NEAR(step, 0.5, 0.01) << x;
        }
    }
}

TEST(SpaceDust, NearLayersMoveFasterAndNoneIfTiny)
{
    float lastView = 1e9f;
    for (size_t i = 0; i < gfx::SpaceDust::kLayers.size(); ++i)
    {
        const auto layer = gfx::SpaceDust::calcLayer(
            i, {0.0, 0.0}, {100.0f, 50.0f}, 0.1f, 0.0, 1.0f, kCloudSize);
        // Less of the world is visible: faster on the screen
        EXPECT_LT(layer.view.x, lastView);
        EXPECT_GT(layer.view.z, 0.0f);
        lastView = layer.view.x;
        const bool isFront = i >= gfx::SpaceDust::kNumBack;
        EXPECT_EQ(gfx::SpaceDust::kLayers[i].depth > 1.0f, isFront);
        EXPECT_EQ(gfx::SpaceDust::calcLayer(
                      i, {0.0, 0.0}, {1e7f, 5e6f}, 1e4f, 0.0, 1.0f, kCloudSize)
                      .view.z,
                  0.0f);
    }
}

static gfx::Particle particleAt(glm::dvec2 pos, glm::vec2 vel, float life)
{
    return {.pos = pos,
            .vel = vel,
            .dir = {1.0f, 0.0f},
            .width = 1.0f,
            .length = 2.0f,
            .growth = 0.5f,
            .life = life,
            .colorABGR = 0xff0000ff,
            .power = 1.0f,
            .seed = 0.0f};
}

TEST(Particles, MoveAndDie)
{
    gfx::ParticleSystem particles(2);
    particles.emit(particleAt({1e7, 0.0}, {10.0f, 0.0f}, 1.0f));
    particles.emit(particleAt({0.0, 0.0}, {0.0f, 0.0f}, 0.4f));
    particles.emit(particleAt({0.0, 0.0}, {0.0f, 0.0f}, 1.0f));
    ASSERT_EQ(particles.size(), 2u);  // limit

    particles.update(0.5f);
    ASSERT_EQ(particles.size(), 1u);
    const auto& data = particles.createInstances({1e7, 0.0});
    ASSERT_EQ(data.size(), 1u);
    EXPECT_NEAR(data[0].posDir.x, 5.0f, 1e-4f);  // exact far from the origin
    EXPECT_FLOAT_EQ(data[0].shape.x, 1.5f);
    EXPECT_FLOAT_EQ(data[0].shape.z, 0.5f);
    EXPECT_FLOAT_EQ(data[0].color.x, 1.0f);  // red is the lowest byte
    EXPECT_FLOAT_EQ(data[0].color.z, 0.0f);

    particles.update(0.6f);
    EXPECT_EQ(particles.size(), 0u);
}

TEST(ThrusterFire, OnlyThrustersWhichPushIntoTheDirection)
{
    // Main axis: braking uses the exits at the front of the hull
    EXPECT_FLOAT_EQ(gfx::calcNozzleThrust(50.0f, 100.0f, 1.0f), 0.5f);
    EXPECT_FLOAT_EQ(gfx::calcNozzleThrust(-50.0f, 100.0f, 1.0f), 0.0f);
    // Maneuver axis: one side each
    EXPECT_FLOAT_EQ(gfx::calcNozzleThrust(-50.0f, 100.0f, -1.0f), 0.5f);
    EXPECT_FLOAT_EQ(gfx::calcNozzleThrust(50.0f, 100.0f, -1.0f), 0.0f);
    EXPECT_FLOAT_EQ(gfx::calcNozzleThrust(500.0f, 100.0f, 1.0f), 1.0f);
    EXPECT_FLOAT_EQ(gfx::calcNozzleThrust(50.0f, 0.0f, 1.0f), 0.0f);
    EXPECT_FLOAT_EQ(gfx::calcNozzleThrust(50.0f, 100.0f, 0.0f), 0.0f);
}

/** Particles after one second at a constant speed of the ship */
static gfx::ParticleSystem burn(float thrust, int fps, double speed)
{
    gfx::ParticleSystem particles;
    gfx::ThrusterFire fire;
    const float dt = 1.0f / float(fps);
    for (int i = 0; i <= fps; ++i)
    {
        particles.update(i > 0 ? dt : 0.0f);
        fire.update(1,
                    {.pos = {1e6 + speed * i * dt, 0.0},
                     .dir = {0.0f, -1.0f},
                     .width = 2.0f,
                     .length = 10.0f,
                     .colorABGR = 0xffffffff,
                     .thrust = thrust},
                    i > 0 ? dt : 0.0f,
                    1.0f,
                    particles);
        fire.endFrame();
    }
    return particles;
}

TEST(ThrusterFire, EjectedAwayFromTheMovingShip)
{
    const auto particles = burn(1.0f, 60, 200.0);
    ASSERT_GT(particles.size(), 10u);
    for (const auto& p : particles.getParticles())
    {
        EXPECT_LE(p.pos.y, 0.01);
        EXPECT_GE(p.pos.y, -12.0);
        // Moves along with the ship, does not stay behind
        EXPECT_NEAR(p.pos.x, 1e6 + 200.0, 3.0);
    }
}

TEST(ThrusterFire, DependsOnThrustNotOnFrameRate)
{
    EXPECT_EQ(burn(0.0f, 60, 0.0).size(), 0u);
    const double full = double(burn(1.0f, 60, 0.0).size());
    EXPECT_NEAR(double(burn(1.0f, 240, 0.0).size()), full, 0.3 * full);
    EXPECT_NEAR(double(burn(1.0f, 30, 0.0).size()), full, 0.3 * full);

    const auto reach = [](const gfx::ParticleSystem& particles)
    {
        double y = 0.0;
        for (const auto& p : particles.getParticles())
        {
            y = std::min(y, p.pos.y);
        }
        return -y;
    };
    EXPECT_GT(reach(burn(1.0f, 60, 0.0)), 1.5 * reach(burn(0.1f, 60, 0.0)));
}

/** Ship starts at x = 1e6 with constant acceleration, then constant speed */
static double shipX(double t, double acc, double accTime)
{
    const double ta = std::min(t, accTime);
    return 1e6 + 0.5 * acc * ta * ta + acc * ta * (t - ta);
}

/** Distance of the ship to the center after the time */
static double followLag(double time, int fps, double halfView = 1e9)
{
    gfx::CameraFollow follow;
    double lag = 0.0;
    for (int i = 0; i <= int(time * fps); ++i)
    {
        const glm::dvec2 ship = {shipX(double(i) / fps, 100.0, 2.0), 0.0};
        lag = ship.x - follow.update(ship, 1.0 / fps, halfView)->x;
    }
    return lag;
}

TEST(CameraFollow, CenteredAtConstantSpeed)
{
    // Moves ahead by a * time^2 while it accelerates
    EXPECT_NEAR(followLag(1.95, 60), 100.0 * 0.35 * 0.35, 0.7);
    // 200 m/s, but back in the center
    EXPECT_NEAR(followLag(5.0, 60), 0.0, 0.05);
}

TEST(CameraFollow, DoesNotDependOnFrameRate)
{
    for (const double time : {0.3, 1.0, 2.2, 2.6})
    {
        const double lag = followLag(time, 60);
        EXPECT_NEAR(followLag(time, 240), lag, 0.5) << time;
        EXPECT_NEAR(followLag(time, 30), lag, 0.7) << time;
    }
}

TEST(CameraFollow, ShipStaysOnScreen)
{
    const double lag = followLag(1.9, 60, 5.0);
    EXPECT_GT(lag, 1.0);
    EXPECT_LT(lag, 0.3 * 5.0);
}

TEST(CameraFollow, LatePacketsAreNotVisible)
{
    gfx::CameraFollow follow;
    const double dt = 1.0 / 60.0;
    double last = 0.0;
    for (int i = 0; i < 200; ++i)
    {
        const bool missing = i > 100 && i < 112;
        std::optional<glm::dvec2> ship;
        if (!missing)
        {
            // The ship was a bit slower than expected while it was missing
            ship = {300.0 * i * dt - (i >= 112 ? 3.0 : 0.0), 0.0};
        }
        const double x = follow.update(ship, dt, 1e9)->x;
        if (i > 0)
        {
            EXPECT_NEAR(x - last, 300.0 * dt, 0.4) << i;
        }
        last = x;
    }
}

TEST(CameraFollow, JumpsAndClockChanges)
{
    gfx::CameraFollow follow;
    EXPECT_FALSE(follow.update(std::nullopt, 0.1, 100.0));
    follow.update(glm::dvec2{0.0, 0.0}, 0.016, 100.0);
    EXPECT_EQ(follow.update(glm::dvec2{5000.0, 0.0}, 0.016, 100.0)->x, 5000.0);
    // No time has passed, or it goes back
    EXPECT_EQ(follow.update(glm::dvec2{5001.0, 0.0}, 0.0, 100.0)->x, 5001.0);
    EXPECT_EQ(follow.update(glm::dvec2{5000.0, 0.0}, -0.01, 100.0)->x, 5000.0);
}

static const gfx::MuzzleFire::Shot kShot = {.pos = {1e6, 0.0},
                                            .dir = {0.0f, 1.0f},
                                            .vel = {200.0f, 0.0f},
                                            .fireColorABGR = 0xff3c96ff,
                                            .fireWidth = 1.0f,
                                            .fireLength = 6.0f,
                                            .smokeColorABGR = 0x80a0a0a0,
                                            .smokeSize = 3.0f};

TEST(MuzzleFire, GoesForwardAndMovesWithTheShip)
{
    gfx::MuzzleFire muzzle;
    gfx::EffectParticles effects;
    muzzle.fire(kShot, 1.0f, effects);
    ASSERT_GT(effects.light.size(), 10u);
    ASSERT_GT(effects.solid.size(), 2u);
    for (int i = 0; i < 6; ++i)
    {
        effects.update(0.01f);
    }
    for (const auto& p : effects.solid.getParticles())
    {
        EXPECT_EQ(p.kind, gfx::ParticleKind::Smoke);
        EXPECT_GT(p.pos.y, 0.0);
        EXPECT_NEAR(p.pos.x, 1e6 + 12.0, 3.0);
    }
    for (int i = 0; i < 200; ++i)
    {
        effects.update(0.01f);
    }
    EXPECT_EQ(effects.light.size() + effects.solid.size(), 0u);
}

TEST(MuzzleFire, SizeZeroSwitchesItOff)
{
    gfx::MuzzleFire muzzle;
    gfx::EffectParticles effects;
    auto shot = kShot;
    shot.fireLength = 0.0f;
    shot.smokeSize = 0.0f;
    muzzle.fire(shot, 1.0f, effects);
    EXPECT_TRUE(effects.createInstances({0.0, 0.0}).empty());
}

TEST(ParticleSystem, DragDoesNotDependOnFrameRate)
{
    const auto run = [](int steps)
    {
        gfx::ParticleSystem system;
        gfx::Particle p{};
        p.vel = {100.0f, 0.0f};
        p.drift = {10.0f, 0.0f};
        p.drag = 5.0f;
        p.life = 2.0f;
        system.emit(p);
        for (int i = 0; i < steps; ++i)
        {
            system.update(1.0f / float(steps));
        }
        return system.getParticles().at(0).pos.x;
    };
    EXPECT_NEAR(run(10), run(200), 0.01);
}

static size_t countKind(const gfx::EffectParticles& effects,
                        gfx::ParticleKind kind)
{
    size_t num = 0;
    for (const auto* system : {&effects.solid, &effects.light})
    {
        for (const auto& p : system->getParticles())
        {
            num += p.kind == kind;
        }
    }
    return num;
}

TEST(ImpactFx, DebrisDependsOnTarget)
{
    using Material = gfx::ImpactFx::Material;
    using Kind = gfx::ParticleKind;
    gfx::ImpactFx fx;
    for (const auto material :
         {Material::Unknown, Material::Stone, Material::Metal})
    {
        gfx::EffectParticles effects;
        fx.projectile({.pos = {1e6, 0.0},
                       .normal = {0.0f, 1.0f},
                       .vel = {0.0f, 0.0f},
                       .material = material,
                       .size = 1.0f,
                       .colorABGR = 0xffffffff},
                      1.0f,
                      effects);
        EXPECT_GT(countKind(effects, Kind::Spark), 5u);
        EXPECT_EQ(countKind(effects, Kind::Stone) > 0,
                  material == Material::Stone);
        EXPECT_EQ(countKind(effects, Kind::Metal) > 0,
                  material == Material::Metal);
        effects.update(0.1f);
        for (const auto& p : effects.light.getParticles())
        {
            EXPECT_GT(p.pos.y, -0.5);  // away from the surface
        }
    }
}

TEST(ImpactFx, BeamDoesNotDependOnFrameRate)
{
    const auto run = [](int fps)
    {
        gfx::ImpactFx fx;
        gfx::EffectParticles effects;
        size_t num = 0;
        for (int i = 0; i < 20 * fps; ++i)
        {
            effects.clear();
            fx.beam({.pos = {0.0, 0.0},
                     .normal = {0.0f, 1.0f},
                     .vel = {0.0f, 0.0f},
                     .material = gfx::ImpactFx::Material::Stone,
                     .size = 1.0f,
                     .colorABGR = 0xffffffff},
                    1.0f / float(fps),
                    1.0f,
                    effects);
            num += effects.solid.size() + effects.light.size();
        }
        return float(num);
    };
    EXPECT_NEAR(run(30) / run(240), 1.0f, 0.15f);
}

TEST(Hull, ShieldAbsorbsDamageFirst)
{
    ecs::Hull hull(0, 100.0f, 30.0f, GenericHandle::Invalid());
    EXPECT_TRUE(ecs::applyDamage(hull, 20.0f));
    EXPECT_EQ(hull.shield, 10.0f);
    EXPECT_EQ(hull.hp, 100.0f);
    EXPECT_TRUE(ecs::applyDamage(hull, 20.0f));
    EXPECT_EQ(hull.shield, 0.0f);
    EXPECT_EQ(hull.hp, 90.0f);
    EXPECT_FALSE(ecs::applyDamage(hull, 1000.0f));
    EXPECT_EQ(hull.hp, 0.0f);
}

TEST(Wreck, KeepsOnlyHullAndLook)
{
    entt::registry reg;
    const auto ship = reg.create();
    reg.emplace<ecs::Hull>(ship, 0, 10.0f, 0.0f, GenericHandle::Invalid());
    reg.emplace<ecs::Collider>(ship);
    reg.emplace<ecs::PhysicsBody>(ship);
    reg.emplace<ecs::PhyThrust>(ship);
    reg.emplace<ecs::Storage>(ship);
    reg.emplace<ecs::tag::Selectable>(ship);
    EXPECT_FALSE(ecs::wreck::isWreck(reg, ship));
    ecs::applyDamage(reg.get<ecs::Hull>(ship), 10.0f);
    EXPECT_TRUE(ecs::wreck::isWreck(reg, ship));
    ecs::wreck::stripShip(reg, ship);
    EXPECT_TRUE((reg.all_of<ecs::Hull, ecs::Collider, ecs::PhysicsBody>(ship)));
    EXPECT_FALSE(
        (reg.any_of<ecs::PhyThrust, ecs::Storage, ecs::tag::Selectable>(ship)));
}

TEST(Wreck, CanBeDestroyedOnce)
{
    ecs::Wreck wreck{.hp = 10.0f};
    EXPECT_FALSE(ecs::applyDamage(wreck, 6.0f));
    EXPECT_TRUE(ecs::applyDamage(wreck, 6.0f));
    EXPECT_EQ(wreck.hp, 0.0f);
    EXPECT_FALSE(ecs::applyDamage(wreck, 6.0f));
}

TEST(Wreck, BarrelKeepsDirection)
{
    entt::registry reg;
    const auto module = reg.create();
    reg.emplace<ecs::AnchorFixed>(module, ecs::AnchorFixed{.rot = 1.0f});
    reg.emplace<ecs::Turret>(module).currentAngle = 0.5f;
    ecs::wreck::stripModule(reg, module);
    ecs::wreck::stripModule(reg, module);  // only once
    EXPECT_FLOAT_EQ(reg.get<ecs::AnchorFixed>(module).rot, 1.5f);
    EXPECT_FALSE(reg.all_of<ecs::Turret>(module));
}

TEST(Wreck, Age)
{
    ecs::Lifetime lifetime{.lifetime = 200.0f, .duration = 200.0f};
    EXPECT_FLOAT_EQ(lifetime.getAge(), 0.0f);
    lifetime.lifetime = 50.0f;
    EXPECT_FLOAT_EQ(lifetime.getAge(), 0.75f);
    lifetime.lifetime = -1.0f;
    EXPECT_FLOAT_EQ(lifetime.getAge(), 1.0f);
}
