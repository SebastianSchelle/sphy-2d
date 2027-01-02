#include <faction-logo.hpp>
#include <gtest/gtest.h>
#include <laser-charge.hpp>
#include <set>
#include <world-setup.hpp>

using sphys::Placement;
using sphys::ShipSetup;
using sphys::WorldSetup;

static WorldSetup parse(const char* yaml)
{
    return WorldSetup::fromYaml(YAML::Load(yaml));
}

TEST(FactionLogo, DifferentUntilAllAreUsed)
{
    std::set<size_t> used;
    for (uint32_t faction = 0; faction < 12; ++faction)
    {
        const size_t logo = dipl::pickLogo(faction, 12);
        EXPECT_LT(logo, 12u);
        EXPECT_TRUE(used.insert(logo).second);
        // Same for each client
        EXPECT_EQ(logo, dipl::pickLogo(faction, 12));
    }
    EXPECT_EQ(dipl::pickLogo(12, 12), dipl::pickLogo(0, 12));
    EXPECT_EQ(dipl::pickLogo(7, 1), 0u);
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
      drones: {Mining Drone: 4}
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
    ASSERT_TRUE(player.drones);
    ASSERT_EQ(player.drones->size(), 1);
    EXPECT_EQ(player.drones->front().first, "Mining Drone");
    EXPECT_EQ(player.drones->front().second, 4);
    EXPECT_FALSE(setup.ships[1].drones);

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
             "{spawn: {ships: [{recipe: Bee, role: combat}]}}",
             "{spawn: {ships: [{role: dance}]}}",
             "{spawn: {ships: [{length: [50, 20]}]}}",
             "{spawn: {ships: [{recipe: Bee, subordinates: {ships: [{}]}}]}}",
         })
    {
        EXPECT_THROW(parse(yaml), std::runtime_error) << yaml;
    }
}

TEST(WorldSetup, RandomShipsOfARace)
{
    const auto setup = parse(R"(
seed: {world-gen: random}
factions:
  - {id: Left, race: random}
  - {id: Right, race: Takar, name: Red Fleet}
  - {id: Chads}
spawn:
  ships:
    - role: combat
      length: [20, 50]
      cargo: 30
      subordinates: {ships: [{role: combat, count: 3}]}
)");
    EXPECT_TRUE(setup.randomSeed);
    EXPECT_FALSE(parse("{seed: {world-gen: 5}}").randomSeed);
    EXPECT_EQ(setup.factions[0].race, sphys::FactionSetup::kRandomRace);
    EXPECT_EQ(setup.factions[0].name, "");  // the one of the race
    EXPECT_EQ(setup.factions[1].name, "Red Fleet");
    EXPECT_EQ(setup.factions[2].name, "Chads");
    const auto& ship = setup.ships[0];
    EXPECT_TRUE(ship.recipe.empty());
    EXPECT_EQ(ship.random.role, sphys::RandomShipSetup::Role::Combat);
    EXPECT_EQ(ship.random.length, vec2(20.0f, 50.0f));
    EXPECT_EQ(ship.randomCargo, 30u);
    EXPECT_EQ(ship.subordinates[0].place.count, 3u);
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

TEST(WorldSetup, SectorTasks)
{
    const auto setup = parse(
        "{spawn: {ships: [{task: sector-mine},"
        "{task: sector-collect}, {task: sector-salvage}]}}");
    EXPECT_EQ(setup.ships[0].task, ShipSetup::Task::SectorMine);
    EXPECT_EQ(setup.ships[1].task, ShipSetup::Task::SectorCollect);
    EXPECT_EQ(setup.ships[2].task, ShipSetup::Task::SectorSalvage);
    const auto support = parse("{spawn: {ships: [{task: sector-resupply}]}}");
    EXPECT_EQ(support.ships[0].task, ShipSetup::Task::SectorResupply);
}

TEST(WorldSetup, Wrecks)
{
    const auto setup = parse("{spawn: {ships: [{wreck: true}, {}]}}");
    EXPECT_TRUE(setup.ships[0].wreck);
    EXPECT_FALSE(setup.ships[1].wreck);
    EXPECT_THROW(parse("{spawn: {ships: [{wreck: true, task: idle}]}}"),
                 std::runtime_error);
}

TEST(WorldSetup, Subordinates)
{
    const auto setup = parse(R"(
spawn:
  ships:
    - recipe: War Caterpillar
      subordinates:
        formation: column
        margin: 40
        max-dist: 1200
        ships:
          - {recipe: Escort Bee, count: 4, behaviour: intercept, tactics: strafe}
          - {recipe: Mining Bee, occupation: sector-mine}
          - recipe: War Bumblebee
            subordinates: {ships: [{recipe: Escort Bee, count: 2}]}
)");
    const auto& ship = setup.ships[0];
    EXPECT_EQ(ship.formation, def::FormationType::Column);
    EXPECT_EQ(ship.formationMargin, 40.0f);
    EXPECT_EQ(ship.formationMaxDist, 1200.0f);
    ASSERT_EQ(ship.subordinates.size(), 3);
    EXPECT_EQ(ship.subordinates[0].place.count, 4);
    EXPECT_EQ(ship.subordinates[0].occupation, ecs::Occupation::Escort);
    EXPECT_EQ(ship.subordinates[0].behaviour, ecs::EscortBehaviour::Intercept);
    EXPECT_EQ(ship.subordinates[0].tactics, ecs::AttackTactics::Strafe);
    EXPECT_EQ(ship.tactics, ecs::AttackTactics::HitAndRun);
    EXPECT_EQ(ship.subordinates[1].occupation, ecs::Occupation::SectorMine);
    EXPECT_EQ(ship.subordinates[2].subordinates.size(), 1);
    EXPECT_EQ(ship.subordinates[2].formationMaxDist, 2000.0f);

    for (const char* yaml : {
             "{ships: []}",
             "{formation: circle, ships: [{recipe: Bee}]}",
             "{margin: -1, ships: [{recipe: Bee}]}",
             "{max-dist: 0, ships: [{recipe: Bee}]}",
             "{ships: [{count: 2}]}",
             "{ships: [{recipe: Bee, pos: [1, 2]}]}",
             "{ships: [{recipe: Bee, task: idle}]}",
             "{ships: [{recipe: Bee, player: true}]}",
             "{ships: [{recipe: Bee, occupation: dance}]}",
             "{ships: [{recipe: Bee, behaviour: dance}]}",
             "{ships: [{recipe: Bee, tactics: dance}]}",
             "{ships: [{recipe: Bee, occupation: idle, behaviour: hold}]}",
         })
    {
        const string setup =
            string("{spawn: {ships: [{subordinates: ") + yaml + "}]}}";
        EXPECT_THROW(parse(setup.c_str()), std::runtime_error) << yaml;
    }
}

TEST(LaserCharge, RegeneratesAsSoonAsReleased)
{
    constexpr float dt = 0.01f;
    ecs::LaserCharge laser;
    // Returns the time it fires
    const auto run = [&laser](bool trigger, float duration)
    {
        float sum = 0.0f;
        for (int i = 0; i < int(duration / dt + 0.5f); ++i)
        {
            sum += laser.update(trigger, 2.0f, 4.0f, dt) ? dt : 0.0f;
        }
        return sum;
    };
    // Short shots directly after each other
    EXPECT_NEAR(run(true, 0.5f), 0.5f, 0.03f);
    run(false, 0.02f);
    EXPECT_NEAR(run(true, 0.5f), 0.5f, 0.03f);
    // Half of the charge was used, this takes 2 s
    run(false, 2.1f);
    EXPECT_NEAR(run(true, 3.0f), 2.0f, 0.03f);
    // Empty, continues with the full charge if the trigger is held
    EXPECT_NEAR(run(true, 2.9f), 0.0f, 0.03f);
    EXPECT_NEAR(run(true, 2.5f), 2.0f, 0.15f);
    // or with a part of it if it is pressed again
    run(false, 1.0f);
    EXPECT_NEAR(run(true, 1.0f), 0.5f, 0.3f);
}

TEST(LaserCharge, FiresForeverWithoutOffTime)
{
    ecs::LaserCharge laser;
    for (int i = 0; i < 100; ++i)
    {
        EXPECT_TRUE(laser.update(true, 1.0f, 0.0f, 0.1f));
    }
    EXPECT_FALSE(laser.update(false, 1.0f, 0.0f, 0.1f));
}

TEST(Subordinates, OnlyEscortsTakeSlots)
{
    const ecs::EntityId a(1, 1), b(2, 1), c(3, 1);
    ecs::Subordinates subs;
    subs.list = {{.id = a},
                 {.id = b, .occupation = ecs::Occupation::SectorMine},
                 {.id = c}};
    EXPECT_EQ(subs.getSlot(a), 0);
    EXPECT_FALSE(subs.getSlot(b));
    EXPECT_EQ(subs.getSlot(c), 1);
    // The gap is closed
    subs.list.erase(subs.list.begin());
    EXPECT_EQ(subs.getSlot(c), 0);
    EXPECT_FALSE(subs.getSlot(a));
}

TEST(WorldSetup, Turrets)
{
    const auto setup = parse(R"(
spawn:
  ships:
    - {recipe: War Mosquito}
    - {recipe: War Mosquito, turrets: player, hull: 0.5, shield: 0, fuel: 0}
)");
    ASSERT_EQ(setup.ships.size(), 2);
    EXPECT_EQ(setup.ships[0].turrets, ShipSetup::Turrets::Active);
    EXPECT_EQ(setup.ships[1].turrets, ShipSetup::Turrets::Player);
    EXPECT_EQ(setup.ships[0].hull, 1.0f);
    EXPECT_EQ(setup.ships[1].hull, 0.5f);
    EXPECT_EQ(setup.ships[1].shield, 0.0f);
    EXPECT_FALSE(setup.ships[0].fuel);
    EXPECT_EQ(setup.ships[1].fuel, 0.0f);
    EXPECT_ANY_THROW(
        parse("{spawn: {ships: [{recipe: War Mosquito, fuel: 2}]}}"));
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
