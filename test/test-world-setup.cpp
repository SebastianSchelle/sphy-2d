#include <gtest/gtest.h>
#include <world-setup.hpp>

using sphys::Placement;
using sphys::ShipSetup;
using sphys::WorldSetup;

static WorldSetup parse(const char* yaml)
{
    return WorldSetup::fromYaml(YAML::Load(yaml));
}

TEST(WorldSetup, WithoutSetup)
{
    const auto setup = parse("{type: Test, populate: {ships: 10}}");
    EXPECT_FALSE(setup.hasObjects());
    EXPECT_TRUE(setup.factions.empty());
}

TEST(WorldSetup, AllObjectTypes)
{
    const auto setup = parse(R"(
factions:
  - {id: Chads, name: Space Chads}
player: {name: Pilot, faction: Chads}
spawn:
  ships:
    - recipe: Mining Bee
      player: true
      pos: [1, -2]
      rot: 90
      turrets: off
      cargo: {Iron Ore: 100}
    - recipe: War Mosquito
      sector: [1, 0]
      task: patrol
      waypoints: [[3, 4], {sector: [0, 1], pos: [5, 6]}]
  asteroids:
    - {type: Small Asteroid 1, count: 3, vel: [7, 8], rot-vel: 180}
  items:
    - {item: Iron Ore, quantity: 5, rot: random}
)");
    EXPECT_EQ(setup.player.faction, "Chads");
    ASSERT_EQ(setup.factions.size(), 1);
    EXPECT_EQ(setup.factions[0].name, "Space Chads");

    ASSERT_EQ(setup.ships.size(), 2);
    const auto& player = setup.ships[0];
    EXPECT_TRUE(player.player);
    EXPECT_EQ(player.turrets, ShipSetup::Turrets::Off);
    EXPECT_EQ(player.place.pos, vec2(1.0f, -2.0f));
    EXPECT_NEAR(player.place.rot, M_PI_2, 1e-5);
    ASSERT_EQ(player.cargo.size(), 1);
    EXPECT_EQ(player.cargo[0].first, "Iron Ore");
    EXPECT_EQ(player.cargo[0].second, 100);

    const auto& patrol = setup.ships[1];
    EXPECT_EQ(patrol.task, ShipSetup::Task::Patrol);
    ASSERT_EQ(patrol.waypoints.size(), 2);
    // The short form uses the sector of the ship
    EXPECT_EQ(patrol.waypoints[0].pos.pos.x, 1);
    EXPECT_EQ(patrol.waypoints[0].pos.sectorPos, vec2(3.0f, 4.0f));
    EXPECT_EQ(patrol.waypoints[1].pos.pos.y, 1);

    ASSERT_EQ(setup.asteroids.size(), 1);
    EXPECT_EQ(setup.asteroids[0].place.count, 3);
    EXPECT_NEAR(setup.asteroids[0].rotVel, M_PI, 1e-5);
    ASSERT_EQ(setup.items.size(), 1);
    EXPECT_TRUE(setup.items[0].place.randomRot);
}

TEST(WorldSetup, RejectsInvalidSetups)
{
    for (const char* yaml : {
             "{spawn: {ship: []}}",
             "{spawn: {ships: [{recipie: Bee}]}}",
             "{spawn: {ships: [{pos: [1]}]}}",
             "{spawn: {ships: [{pos: [a, b]}]}}",
             "{spawn: {ships: [{count: many}]}}",
             "{spawn: {ships: [{task: dance}]}}",
             "{spawn: {ships: [{task: patrol}]}}",
             "{spawn: {ships: [{waypoints: [[1, 2]]}]}}",
             "{spawn: {ships: [{task: goto}]}}",
             "{spawn: {ships: [{task: goto, waypoints: [{arrive: jump}]}]}}",
             "{spawn: {ships: [{task: goto, waypoints: [{arrive: align}]}]}}",
             "{spawn: {ships: [{task: goto, waypoints: [{rot: 90}]}]}}",
             "{spawn: {ships: [{task: goto, waypoints: [{margin: 0}]}]}}",
             "{spawn: {ships: [{player: true}, {player: true}]}}",
             "{spawn: {ships: [{player: true, count: 2}]}}",
             "{spawn: {items: [{quantity: 2}]}}",
             "{factions: [{name: Chads}]}",
         })
    {
        EXPECT_THROW(parse(yaml), std::runtime_error) << yaml;
    }
}

TEST(WorldSetup, ArriveModes)
{
    using Arrive = ShipSetup::Waypoint::Arrive;
    const auto setup = parse("{spawn: {ships: [{task: goto, waypoints: ["
                             "[1, 2],"
                             "{pos: [3, 4], arrive: flyby, margin: 25},"
                             "{pos: [5, 6], arrive: align, rot: 90}]}]}}");
    EXPECT_EQ(setup.ships[0].task, ShipSetup::Task::Goto);
    const auto& wp = setup.ships[0].waypoints;
    ASSERT_EQ(wp.size(), 3);
    EXPECT_EQ(wp[0].arrive, Arrive::Halt);
    EXPECT_EQ(wp[1].arrive, Arrive::Flyby);
    EXPECT_EQ(wp[1].margin, 25.0f);
    EXPECT_EQ(wp[2].arrive, Arrive::Align);
    EXPECT_NEAR(wp[2].rot, M_PI_2, 1e-5);
}

TEST(WorldSetup, Hunt)
{
    const auto setup =
        parse("{spawn: {ships: [{task: hunt, faction: Chads}]}}");
    EXPECT_EQ(setup.ships[0].task, ShipSetup::Task::Hunt);
    EXPECT_EQ(setup.ships[0].faction, "Chads");
}

TEST(WorldSetup, Turrets)
{
    const auto setup = parse(R"(
spawn:
  ships:
    - {recipe: War Mosquito}
    - {recipe: War Mosquito, turrets: player, hull: 0.5, shield: 0}
)");
    ASSERT_EQ(setup.ships.size(), 2);
    EXPECT_EQ(setup.ships[0].turrets, ShipSetup::Turrets::Active);
    EXPECT_EQ(setup.ships[1].turrets, ShipSetup::Turrets::Player);
    EXPECT_EQ(setup.ships[0].hull, 1.0f);
    EXPECT_EQ(setup.ships[1].hull, 0.5f);
    EXPECT_EQ(setup.ships[1].shield, 0.0f);
    EXPECT_ANY_THROW(
        parse("{spawn: {ships: [{recipe: War Mosquito, hull: 0}]}}"));
    EXPECT_ANY_THROW(
        parse("{spawn: {ships: [{recipe: War Mosquito, turrets: on}]}}"));
}

TEST(WorldSetup, Placement)
{
    misc::RandGen rand(1);
    const Placement line{.pos = {10.0f, 0.0f}, .count = 3, .step = {5.0f, 1.0f}};
    EXPECT_EQ(line.getPos(2, rand), vec2(20.0f, 2.0f));

    const Placement ring{.pos = {10.0f, 0.0f}, .count = 4, .ring = 50.0f};
    const Placement spread{.pos = {10.0f, 0.0f}, .count = 4, .spread = 50.0f};
    for (uint32_t i = 0; i < 4; ++i)
    {
        EXPECT_NEAR(glm::distance(ring.getPos(i, rand), ring.pos), 50, 1e-3);
        EXPECT_LE(glm::distance(spread.getPos(i, rand), spread.pos), 50.01f);
    }
    EXPECT_GT(glm::distance(ring.getPos(0, rand), ring.getPos(1, rand)), 70);
}
