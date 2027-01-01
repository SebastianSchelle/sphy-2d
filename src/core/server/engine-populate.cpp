#include "engine.hpp"
#include <objb-general.hpp>
#include <objb-recipes.hpp>
#include <pool-objects.hpp>
#include <sector.hpp>
#include <subordinates.hpp>

namespace sphys
{

void Engine::populateFactions()
{
    if (worldSetup.factions.empty())
    {
        worldSetup.factions = {
            {.id = "AsteroidBlasters",
             .name = "Based Asteroid Blasters",
             .description =
                 "Blasting asteroids with nukes like there is no tomorrow"},
            {.id = "SpaceChads",
             .name = "Space Chads",
             .description = "Also nuking everything. But mostly aliens"},
            {.id = "BetaCucks",
             .name = "Beta Cucks",
             .description =
                 "Cucked by the space tucans, their life is miserable."}};
        if (worldSetup.player.faction.empty())
        {
            worldSetup.player.faction = "SpaceChads";
        }
    }
    for (const auto& faction : worldSetup.factions)
    {
        factions.addItem(faction.id,
                         dipl::Faction({.name = faction.name,
                                        .description = faction.description}));
    }
}

dipl::FactionHandle Engine::getFactionHandle(const string& id) const
{
    if (id.empty())
    {
        return dipl::FactionHandle::Invalid();
    }
    const auto handle = factions.getHandle(id);
    if (!handle.isValid())
    {
        LG_E("World setup: faction {} not found", id);
    }
    return handle;
}

world::Sector* Engine::getSetupSector(const def::SectorPos& pos)
{
    const auto& shape = world.getWorldShape();
    if (pos.x >= shape.numSectorX || pos.y >= shape.numSectorY)
    {
        LG_E("World setup: sector {}, {} is outside of the world",
             pos.x,
             pos.y);
        return nullptr;
    }
    return world.getSectorByCoords(pos.x, pos.y);
}

void Engine::setDefaultTask(world::Sector* sector,
                            ecs::EntityId entityId,
                            const ai::taskdata::TaskData& task)
{
    const auto slot = registryMapping.getEntity(entityId);
    if (!slot)
    {
        return;
    }
    auto* ai =
        sector->getRegistry()->getRegistry()->try_get<ecs::Ai>(slot->entity);
    auto* stack =
        ai ? sector->getTaskSystem().getTaskStack(ai->stackHandle) : nullptr;
    if (stack)
    {
        stack->setDefaultTask(task);
    }
}

ecs::EntityId Engine::spawnSetupShip(const ShipSetup& ship, uint32_t idx)
{
    const string& faction = ship.player && ship.faction.empty()
                                ? worldSetup.player.faction
                                : ship.faction;
    const vec2 pos = ship.place.getPos(idx, randWorldGen);
    const float rot = ship.place.getRot(randWorldGen);
    return spawnSetupShip(ship,
                          {.pos = ship.place.sector, .sectorPos = pos},
                          rot,
                          ship.place.vel,
                          faction);
}

float Engine::getRecipeSize(const string& recipe)
{
    auto& recipes = modManager.getShipRecipeLib();
    const auto* data = recipes.getItem(recipes.getHandle(recipe));
    const auto* hull =
        data ? modManager.getHullLib().getItem(data->hullHandle) : nullptr;
    const auto* collider =
        hull ? ptrHandle->colliderLib->getItem(hull->collider) : nullptr;
    return collider ? collider->getSimpleMaxDist() : 0.0f;
}

void Engine::spawnSubordinates(const ShipSetup& ship,
                               ecs::EntityId superior,
                               const def::SectorCoords& coords,
                               float rot,
                               const vec2& vel,
                               const string& faction)
{
    namespace subordinates = ai::subordinates;
    subordinates::setFormation(ptrHandle,
                               superior,
                               ship.formation,
                               ship.formationMargin,
                               ship.formationMaxDist);
    float maxSize = 0.0f;
    for (const auto& sub : ship.subordinates)
    {
        maxSize = std::max(maxSize, getRecipeSize(sub.recipe));
    }
    const auto formation = def::Formation::fromSizes(ship.formation,
                                                     getRecipeSize(ship.recipe),
                                                     maxSize,
                                                     ship.formationMargin);
    uint32_t slot = 0;
    // The others start behind the escorts
    for (const bool escorts : {true, false})
    {
        for (const auto& sub : ship.subordinates)
        {
            if ((sub.occupation == ecs::Occupation::Escort) != escorts)
            {
                continue;
            }
            for (uint32_t i = 0; i < sub.place.count; ++i, ++slot)
            {
                const auto id = spawnSetupShip(
                    sub,
                    world.translateOOBCoords(
                        {.pos = coords.pos,
                         .sectorPos = def::calcFormationSlot(
                             formation, slot, coords.sectorPos, rot)}),
                    rot,
                    vel,
                    faction);
                if (id != ecs::EntityId::Invalid())
                {
                    subordinates::add(ptrHandle,
                                      superior,
                                      {.id = id,
                                       .occupation = sub.occupation,
                                       .behaviour = sub.behaviour});
                }
            }
        }
    }
}

ecs::EntityId Engine::spawnSetupShip(const ShipSetup& ship,
                                     const def::SectorCoords& coords,
                                     float rot,
                                     const vec2& vel,
                                     const string& faction)
{
    auto* sector = getSetupSector(coords.pos);
    auto& recipes = modManager.getShipRecipeLib();
    const auto recipe = ship.recipe.empty() ? recipes.randomHandle(randWorldGen)
                                            : recipes.getHandle(ship.recipe);
    if (!sector || !recipe.isValid())
    {
        LG_E("World setup: could not spawn ship {}", ship.recipe);
        return ecs::EntityId::Invalid();
    }
    const auto entityId =
        objb::ShipRecipe::spawn(recipe,
                                {.ptrHandle = ptrHandle,
                                 .sector = sector,
                                 .pos = coords.sectorPos,
                                 .rot = rot,
                                 .hFaction = getFactionHandle(faction)});
    const auto slot = registryMapping.getEntity(entityId);
    if (!slot)
    {
        return ecs::EntityId::Invalid();
    }
    auto* reg = sector->getRegistry()->getRegistry();
    objb::Physics::velocity(reg, slot->entity, vel);

    if (auto* hull = reg->try_get<ecs::Hull>(slot->entity))
    {
        hull->hp *= ship.hull;
        hull->shield *= ship.shield;
    }

    reg->emplace_or_replace<ecs::Combat>(slot->entity,
                                         ecs::Combat{.tactics = ship.tactics});

    std::vector<ai::taskdata::Waypoint> waypoints;
    for (const auto& wp : ship.waypoints)
    {
        using Arrive = ShipSetup::Waypoint::Arrive;
        using ai::taskdata::ArriveMode;
        waypoints.push_back(
            {.pos = wp.pos,
             .arrive = wp.arrive == Arrive::Flyby   ? ArriveMode::Flyby
                       : wp.arrive == Arrive::Align ? ArriveMode::Align
                                                    : ArriveMode::Halt,
             .rot = wp.rot,
             .allowedPosError = wp.margin});
    }

    using Task = ShipSetup::Task;
    switch (ship.task)
    {
        case Task::Default:
            if (ship.player)
            {
                setDefaultTask(sector, entityId, ai::taskdata::Idle{});
            }
            break;
        case Task::Idle:
            setDefaultTask(sector, entityId, ai::taskdata::Idle{});
            break;
        case Task::SectorPatrol:
            setDefaultTask(sector, entityId, ai::taskdata::SectorPatrol{});
            break;
        case Task::UniversePatrol:
            setDefaultTask(sector, entityId, ai::taskdata::UniversePatrol{});
            break;
        case Task::Hunt:
            setDefaultTask(sector, entityId, ai::taskdata::Hunt{});
            break;
        case Task::SectorMine:
            setDefaultTask(sector, entityId, ai::taskdata::SectorMine{});
            break;
        case Task::SectorCollect:
            setDefaultTask(sector, entityId, ai::taskdata::SectorCollect{});
            break;
        case Task::Patrol:
            setDefaultTask(
                sector,
                entityId,
                ai::taskdata::Patrol{
                    .config = {.wayPoints = waypoints, .loop = true}});
            break;
        case Task::Goto:
            setDefaultTask(sector, entityId, ai::taskdata::Idle{});
            if (const auto* ai = reg->try_get<ecs::Ai>(slot->entity))
            {
                for (const auto& waypoint : waypoints)
                {
                    sector->getTaskSystem().addTaskLast(
                        ai->stackHandle,
                        ai::taskdata::Goto{.config = {.target = waypoint}});
                }
            }
            break;
    }

    if (const auto* hull = reg->try_get<ecs::Hull>(slot->entity);
        hull && ship.turrets != ShipSetup::Turrets::Active)
    {
        ai::taskdata::TaskData task = ai::taskdata::Idle{};
        if (ship.turrets == ShipSetup::Turrets::Player)
        {
            using ai::taskdata::Turret;
            task = Turret{.config = {.mode = Turret::Mode::Player,
                                     .configData = Turret::ConfigPlayer{}}};
        }
        for (const auto& module : hull->modules)
        {
            // Only turrets have an own task
            setDefaultTask(sector, module.entityId, task);
        }
    }

    if (auto* storage = reg->try_get<ecs::Storage>(slot->entity))
    {
        for (const auto& [name, quantity] : ship.cargo)
        {
            auto& itemLib = modManager.getItemLib();
            const auto handle = itemLib.getHandle(name);
            const auto* item = itemLib.getItem(handle);
            if (!item)
            {
                LG_E("World setup: item {} not found", name);
                continue;
            }
            const uint32_t added =
                storage->tryAddItem(handle, *item, quantity);
            if (added < quantity)
            {
                LG_W("World setup: only {} of {} {} fit into {}",
                     added,
                     quantity,
                     name,
                     ship.recipe);
            }
        }
    }
    if (!ship.subordinates.empty())
    {
        spawnSubordinates(ship, entityId, coords, rot, vel, faction);
    }
    return entityId;
}

void Engine::spawnSetupAsteroid(const AsteroidSetup& asteroid, uint32_t idx)
{
    auto* sector = getSetupSector(asteroid.place.sector);
    auto& lib = modManager.getAsteroidLib();
    const auto handle = asteroid.type.empty() ? lib.randomHandle(randWorldGen)
                                              : lib.getHandle(asteroid.type);
    if (!sector || !handle.isValid())
    {
        LG_E("World setup: could not spawn asteroid {}", asteroid.type);
        return;
    }
    objb::AsteroidRecipe recipe(handle);
    const auto entityId =
        recipe.spawn({.ptrHandle = ptrHandle,
                      .sector = sector,
                      .pos = asteroid.place.getPos(idx, randWorldGen),
                      .rot = asteroid.place.getRot(randWorldGen),
                      .naturalRot = asteroid.rotVel});
    if (const auto slot = registryMapping.getEntity(entityId))
    {
        objb::Physics::velocity(sector->getRegistry()->getRegistry(),
                                slot->entity,
                                asteroid.place.vel);
    }
}

void Engine::spawnSetupItem(const ItemSetup& item, uint32_t idx)
{
    auto* sector = getSetupSector(item.place.sector);
    const auto handle = modManager.getItemLib().getHandle(item.item);
    if (!sector || !handle.isValid())
    {
        LG_E("World setup: could not spawn item {}", item.item);
        return;
    }
    sector->spawnOpool<opool::Item>(
        ptrHandle,
        opool::Item{.transform = {item.place.getPos(idx, randWorldGen),
                                  item.place.getRot(randWorldGen)},
                    .item = handle,
                    .quantity = item.quantity,
                    .vel = item.place.vel,
                    .collExcept = ecs::EntityId::Invalid(),
                    .lifetimeMax = ptrHandle->itemLifetime});
}

ecs::EntityId Engine::populateFromSetup()
{
    ecs::EntityId playerShip = ecs::EntityId::Invalid();
    for (const auto& ship : worldSetup.ships)
    {
        for (uint32_t i = 0; i < ship.place.count; ++i)
        {
            const auto entityId = spawnSetupShip(ship, i);
            if (ship.player)
            {
                playerShip = entityId;
            }
        }
    }
    for (const auto& asteroid : worldSetup.asteroids)
    {
        for (uint32_t i = 0; i < asteroid.place.count; ++i)
        {
            spawnSetupAsteroid(asteroid, i);
        }
    }
    for (const auto& item : worldSetup.items)
    {
        for (uint32_t i = 0; i < item.place.count; ++i)
        {
            spawnSetupItem(item, i);
        }
    }
    return playerShip;
}

ecs::EntityId Engine::populateRandom(bool needPlayerShip,
                                     dipl::FactionHandle playerFaction)
{
    // Worlds with an exact setup only get random objects if requested
    const float def = worldSetup.hasObjects() ? 0.0f : 10.0f;
    const int ships = CFG_INT(saveConfig, def, "populate", "ships");
    const int asteroids = CFG_INT(saveConfig, def, "populate", "asteroids");
    ecs::EntityId playerShip = ecs::EntityId::Invalid();

    auto randPos = [this]()
    {
        const float range = world.getHalfSectorSize() * 0.8f;
        const float x = randWorldGen.float_range(-range, range);
        const float y = randWorldGen.float_range(-range, range);
        return vec2{x, y};
    };
    auto randSector = [this]()
    {
        return world.getSector(
            randWorldGen.int_range(0, world.getSectorCount() - 1));
    };

    for (int i = 0; i < ships; ++i)
    {
        const bool isPlayer = needPlayerShip && i == 0;
        const vec2 pos = randPos();
        const float rot = randWorldGen.float_range(0, 2.0f * M_PIf);
        const auto hFaction =
            isPlayer ? playerFaction : factions.randomHandle(randWorldGen);
        auto* sector = randSector();
        const auto ent = objb::ShipRecipe::spawn(
            modManager.getShipRecipeLib().randomHandle(randWorldGen),
            {.ptrHandle = ptrHandle,
             .sector = sector,
             .pos = pos,
             .rot = rot,
             .hFaction = hFaction});
        if (isPlayer)
        {
            playerShip = ent;
        }
    }

    for (int i = 0; i < asteroids; ++i)
    {
        const vec2 pos = randPos();
        const float rot = randWorldGen.float_range(-0.5f, 0.5f);
        auto* sector = randSector();
        objb::AsteroidRecipe rec(
            modManager.getAsteroidLib().randomHandle(randWorldGen));
        rec.spawn({.ptrHandle = ptrHandle,
                   .sector = sector,
                   .pos = pos,
                   .naturalRot = rot});
    }
    return playerShip;
}

void Engine::populateWorld()
{
    populateFactions();
    const auto playerFaction = getFactionHandle(worldSetup.player.faction);
    const auto client = registerClient(
        def::ClientInfo(worldSetup.player.name,
                        net::ConnectDataMenu,
                        def::Dbg::enConsole | def::Dbg::enDebugDraw,
                        playerFaction));

    ecs::EntityId playerShip = populateFromSetup();
    const bool needPlayerShip = playerShip == ecs::EntityId::Invalid();
    const ecs::EntityId randomShip =
        populateRandom(needPlayerShip, playerFaction);
    if (needPlayerShip)
    {
        playerShip = randomShip;
    }
    clientLib.getItem(client)->activeEntity = playerShip;

    /*;
    bool first = true;

    for (int i = 0; i < 10000; ++i)
    {
        vec2 pos = vec2{posDist(gen), posDist(gen)};
        float rot = rotDist(gen);
        uint32_t sectorId = sectorPick(gen);
        auto sector = world.getSector(sectorId);

        auto ent = objb::ShipRecipe::spawn(
            modManager.getShipRecipeLib().randomHandle(randWorldGen),
            {.ptrHandle = ptrHandle, .sector = sector, .pos = pos, .rot = rot});

        if (first)
        {
            first = false;
            auto clientInfo = clientLib.getItem(menuClient);
            clientInfo->activeEntity = ent;
        }
    }
    static constexpr const char* kStationParts[] = {
        "ter-strut-4", "ter-strut-3", "ter-habitat-1"};
    static constexpr const char* kStationParts2[] = {"ter-solar-s",
                                                     "ter-cont-s"};
    static constexpr size_t kStationPartsCount =
        sizeof(kStationParts) / sizeof(kStationParts[0]);
    static constexpr size_t kStationParts2Count =
        sizeof(kStationParts2) / sizeof(kStationParts2[0]);

    for (int i = 0; i < 0; i++)
    {
        vec2 pos = vec2{posDist(gen), posDist(gen)};
        float rot = rotDist(gen);
        uint32_t sectorId = sectorPick(gen);
        ecs::EntityId stationId =
            entitySpawner->spawnStation(sectorId, ecs::Transform{pos, rot});

        const char* partName1 = kStationParts[rand() % kStationPartsCount];
        gobj::StationPartHandle partHandle1 =
            modManager.getStationPartLib().getHandle(partName1);

        gobj::StationPart* part1 =
            modManager.getStationPartLib().getItem(partHandle1);
        if (!part1)
        {
        LG_E("Spawn test station: station part '{}' not in library;
    skip", partName1); continue;
        }
        ecs::EntityId partId =
            entitySpawner->addFirstStationPart(stationId, partHandle1, rot);
        if (partId == ecs::EntityId::Invalid())
        {
            continue;
        }

        for (int j = 0; j < part1->connectors.size(); j++)
        {
            const char* partName2 =
                kStationParts2[rand() % kStationParts2Count];
            gobj::StationPartHandle partHandle2 =
                modManager.getStationPartLib().getHandle(partName2);
            gobj::StationPart* part2 =
                modManager.getStationPartLib().getItem(partHandle2);
            if (!part2 || part2->connectors.empty())
            {
                continue;
            }
            entitySpawner->addStationPart(stationId,
                                          partId,
                                          partHandle2,
                                          j,
                                          rand() %
    part2->connectors.size());
        }

        // ecs::EntityId partId2 =
        //     addStationPart(stationId,
        //                    partId,
        // modManager.getStationPartLib().getHandle("strut-1"),
        //                    0,
        //                    0);
        // ecs::EntityId partId3 =
        //     addStationPart(stationId,
        //                    partId,
        // modManager.getStationPartLib().getHandle("strut-1"),
        //                    1,
        //                    1);
        // ecs::EntityId partId4 =
        //     addStationPart(stationId,
        //                    partId3,
        // modManager.getStationPartLib().getHandle("tank-1"),
        //                    0,
        //                    0);
        // ecs::EntityId partId5 =
        //     addStationPart(stationId,
        //                    partId4,
        // modManager.getStationPartLib().getHandle("strut-1"),
        //                    1,
        //                    0);
    }
    */
}

}  // namespace sphys
