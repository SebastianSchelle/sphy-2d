#include "engine.hpp"
#include <hangar-tool.hpp>
#include <objb-general.hpp>
#include <objb-recipes.hpp>
#include <objb-ship.hpp>
#include <pool-objects.hpp>
#include <sector.hpp>
#include <subordinates.hpp>
#include <sys-specsys.hpp>
#include <turret-groups.hpp>
#include <turret-tool.hpp>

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
    vector<gobj::RaceHandle> races;
    pickRaces(races);
    for (size_t i = 0; i < worldSetup.factions.size(); ++i)
    {
        const auto& faction = worldSetup.factions[i];
        const auto* race = modManager.getRaceLib().getItem(races[i]);
        const string raceName = race ? race->name : faction.id;
        factions.addItem(
            faction.id,
            dipl::Faction(
                {.name = faction.name.empty() ? raceName : faction.name,
                 .description = faction.description,
                 .race = races[i]}));
        LG_I("Faction {}: {}", faction.id, race ? race->name : "no race");
    }
}

void Engine::pickRaces(vector<gobj::RaceHandle>& races)
{
    auto& lib = modManager.getRaceLib();
    for (const auto& faction : worldSetup.factions)
    {
        auto race = gobj::RaceHandle::Invalid();
        if (!faction.race.empty() && faction.race != FactionSetup::kRandomRace)
        {
            race = lib.getHandle(faction.race);
            if (!race.isValid())
            {
                LG_E("World setup: race {} not found", faction.race);
            }
        }
        races.push_back(race);
    }
    vector<gobj::RaceHandle> withShips;
    for (const auto* recipe : modManager.getShipRecipeLib().getItems())
    {
        if (recipe->race.isValid()
            && !std::ranges::contains(withShips, recipe->race))
        {
            withShips.push_back(recipe->race);
        }
    }
    for (size_t i = 0; i < races.size(); ++i)
    {
        if (worldSetup.factions[i].race != FactionSetup::kRandomRace
            || withShips.empty())
        {
            continue;
        }
        auto unused = withShips;
        std::erase_if(unused,
                      [&](const gobj::RaceHandle& race)
                      { return std::ranges::contains(races, race); });
        const auto& from = unused.empty() ? withShips : unused;
        races[i] = from[randWorldGen.int_range(0, (int)from.size() - 1)];
    }
}

bool Engine::hasRole(const gobj::ShipRecipe& recipe, RandomShipSetup::Role role)
{
    using Role = RandomShipSetup::Role;
    int weapons = 0;
    int others = 0;
    for (const auto& slot : recipe.modSlot)
    {
        const auto* module = modManager.getModuleLib().getItem(slot.modHandle);
        if (!module || module->type == gobj::ModuleType::MainThruster
            || module->type == gobj::ModuleType::ManeuverThruster)
        {
            continue;
        }
        const auto* turret = std::get_if<gobj::mdata::Turret>(&module->data);
        const bool isWeapon = turret
                              && !mod::isMiningTurret(modManager, *turret)
                              && !mod::isSalvageTurret(modManager, *turret);
        ++(isWeapon ? weapons : others);
    }
    return role == Role::Any || (role == Role::Combat && weapons > others);
}

gobj::ShipRecipeHandle Engine::pickRecipe(const ShipSetup& ship,
                                          const string& faction)
{
    auto& recipes = modManager.getShipRecipeLib();
    if (!ship.recipe.empty())
    {
        return recipes.getHandle(ship.recipe);
    }
    const auto* factionData =
        faction.empty() ? nullptr : factions.getItem(getFactionHandle(faction));
    const auto race =
        factionData ? factionData->getInfo().race : gobj::RaceHandle::Invalid();
    // Not every race has ships of every size, then the closest ones are used
    vector<gobj::ShipRecipeHandle> best;
    float bestError = std::numeric_limits<float>::max();
    for (const auto& handle : recipes.getHandles())
    {
        const auto& recipe = *recipes.getItem(handle);
        const auto* hull = modManager.getHullLib().getItem(recipe.hullHandle);
        if (!hull || (race.isValid() && recipe.race != race)
            || !hasRole(recipe, ship.random.role))
        {
            continue;
        }
        const float length = hull->size.y;
        const float error = std::max({ship.random.length.x - length,
                                      length - ship.random.length.y,
                                      0.0f});
        if (error < bestError)
        {
            best.clear();
            bestError = error;
        }
        if (error == bestError)
        {
            best.push_back(handle);
        }
    }
    return best.empty() ? gobj::ShipRecipeHandle::Invalid()
                        : best[randWorldGen.int_range(0, (int)best.size() - 1)];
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
                          pickRecipe(ship, faction),
                          {.pos = ship.place.sector, .sectorPos = pos},
                          rot,
                          ship.place.vel,
                          faction);
}

float Engine::getRecipeSize(gobj::ShipRecipeHandle recipe)
{
    auto& recipes = modManager.getShipRecipeLib();
    const auto* data = recipes.getItem(recipe);
    const auto* hull =
        data ? modManager.getHullLib().getItem(data->hullHandle) : nullptr;
    const auto* collider =
        hull ? ptrHandle->colliderLib->getItem(hull->collider) : nullptr;
    return collider ? collider->getSimpleMaxDist() : 0.0f;
}

void Engine::spawnSubordinates(const ShipSetup& ship,
                               gobj::ShipRecipeHandle recipe,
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
    // Random ships have to be known before, as the biggest one defines the
    // distance between all of them
    struct Sub
    {
        const ShipSetup& setup;
        gobj::ShipRecipeHandle recipe;
    };
    vector<Sub> subs;
    // The others start behind the escorts
    for (const bool escorts : {true, false})
    {
        for (const auto& sub : ship.subordinates)
        {
            if ((sub.occupation == ecs::Occupation::Escort) != escorts)
            {
                continue;
            }
            for (uint32_t i = 0; i < sub.place.count; ++i)
            {
                subs.push_back({sub, pickRecipe(sub, faction)});
                maxSize = std::max(maxSize, getRecipeSize(subs.back().recipe));
            }
        }
    }
    const auto formation = def::Formation::fromSizes(
        ship.formation, getRecipeSize(recipe), maxSize, ship.formationMargin);
    for (size_t slot = 0; slot < subs.size(); ++slot)
    {
        const auto& [sub, subRecipe] = subs[slot];
        const auto id = spawnSetupShip(
            sub,
            subRecipe,
            world.translateOOBCoords(
                {.pos = coords.pos,
                 .sectorPos = def::calcFormationSlot(
                     formation, (uint32_t)slot, coords.sectorPos, rot)}),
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

ecs::EntityId Engine::spawnSetupShip(const ShipSetup& ship,
                                     gobj::ShipRecipeHandle recipe,
                                     const def::SectorCoords& coords,
                                     float rot,
                                     const vec2& vel,
                                     const string& faction)
{
    auto* sector = getSetupSector(coords.pos);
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
    if (ship.fuel)
    {
        objb::ShipHull::setFuel(ptrHandle, reg, slot->entity, *ship.fuel);
    }

    if (ship.drones)
    {
        setDrones(*reg, slot->entity, ship);
    }

    addRandomCargo(entityId, *sector, (int)ship.randomCargo);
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
            const uint32_t added = storage->tryAddItem(handle, *item, quantity);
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
    if (auto* hull = reg->try_get<ecs::Hull>(slot->entity); hull && ship.wreck)
    {
        hull->hp = 0.0f;
        hull->shield = 0.0f;
        ecs::makeOldWreck(ptrHandle, entityId);
        return entityId;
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
        case Task::SectorSalvage:
            setDefaultTask(sector, entityId, ai::taskdata::SectorSalvage{});
            break;
        case Task::SectorResupply:
            setDefaultTask(sector, entityId, ai::taskdata::SectorResupply{});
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
        if (ship.turrets == ShipSetup::Turrets::Off && !ship.player)
        {
            // Else they still shoot at drones
            ai::turretgroups::configure(
                ptrHandle,
                sector,
                slot->entity,
                0,
                ecs::TurretGroup{.behaviour = ecs::TurretBehaviour::Hold});
        }
    }

    if (!ship.subordinates.empty())
    {
        spawnSubordinates(ship, recipe, entityId, coords, rot, vel, faction);
    }
    return entityId;
}

void Engine::setDrones(entt::registry& reg,
                       entt::entity entity,
                       const ShipSetup& ship)
{
    auto* hangar = reg.try_get<ecs::Hangar>(entity);
    if (hangar)
    {
        hangar->stock.clear();
        hangar->charging.clear();
    }
    for (const auto& [name, quantity] : *ship.drones)
    {
        const auto handle = modManager.getDroneLib().getHandle(name);
        if (!handle.isValid())
        {
            LG_E("World setup: drone {} not found", name);
            continue;
        }
        const uint32_t added =
            hangar ? mod::addDrones(modManager, *hangar, handle, quantity) : 0;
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

void Engine::spawnSetupAsteroid(const AsteroidSetup& asteroid, uint32_t idx)
{
    auto* sector = getSetupSector(asteroid.place.sector);
    auto& lib = modManager.getAsteroidLib();
    const auto handle = asteroid.type.empty()
                            ? gobj::pickRandomAsteroid(lib, randWorldGen)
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

void Engine::addRandomCargo(ecs::EntityId ship, world::Sector& sector, int max)
{
    const auto slot = registryMapping.getEntity(ship);
    auto* storage =
        slot ? sector.getRegistry()->getRegistry()->try_get<ecs::Storage>(
                   slot->entity)
             : nullptr;
    if (!storage || max <= 0)
    {
        return;
    }
    auto& itemLib = modManager.getItemLib();
    // Not all of them fit, depending on the storage of the ship
    for (int i = 0; i < 6; ++i)
    {
        const auto handle = itemLib.randomHandle(randWorldGen);
        const auto* item = itemLib.getItem(handle);
        if (item && item->type != gobj::ItemType::Gem
            && item->type != gobj::ItemType::Exotic)
        {
            storage->tryAddItem(
                handle, *item, (uint32_t)randWorldGen.int_range(1, max));
        }
    }
}

ecs::EntityId Engine::populateRandom(bool needPlayerShip,
                                     dipl::FactionHandle playerFaction)
{
    // Worlds with an exact setup only get random objects if requested
    const float def = worldSetup.hasObjects() ? 0.0f : 10.0f;
    const int ships = CFG_INT(saveConfig, def, "populate", "ships");
    const int asteroids = CFG_INT(saveConfig, def, "populate", "asteroids");
    const int maxCargo = CFG_INT(saveConfig, 0.0f, "populate", "cargo");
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
        addRandomCargo(ent, *sector, maxCargo);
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
        objb::AsteroidRecipe rec(gobj::pickRandomAsteroid(
            modManager.getAsteroidLib(), randWorldGen));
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
