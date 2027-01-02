#include "engine.hpp"
#include "aabb-tree.hpp"
#include "bitsery/serializer.h"
#include "client-def.hpp"
#include "comp-ai.hpp"
#include "config-manager.hpp"
#include "entt/entity/fwd.hpp"
#include "faction.hpp"
#include "free-vector.hpp"
#include "lib-projectile.hpp"
#include "logging.hpp"
#include "magic_enum/magic_enum.hpp"
#include "mod-manager.hpp"
#include "rand-gen.hpp"
#include "sector-registry.hpp"
#include "sector.hpp"
#include "std-inc.hpp"
#include "sys-specsys.hpp"
#include "task-basic.hpp"
#include "task-system.hpp"
#include <cmath>
#include <comp-gfx.hpp>
#include <comp-ident.hpp>
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <comp-tag.hpp>
#include <comp-turret.hpp>
#include <debug-draw.hpp>
#include <engine-impl.hpp>
#include <net-shared.hpp>
#include <objb-asteroid.hpp>
#include <objb-module.hpp>
#include <objb-recipes.hpp>
#include <objb-ship.hpp>
#include <pool-objects.hpp>
#include <protocol.hpp>
#include <random>
#include <server.hpp>
#include <sys-ai.hpp>
#include <sys-collavoid.hpp>
#include <sys-drone.hpp>
#include <sys-lifetime.hpp>
#include <sys-phy.hpp>
#include <sys-safety.hpp>
#include <sys-shield.hpp>
#include <sys-turret.hpp>
#include <task-details.hpp>
#include <task-nodes.hpp>
#include <thread>
#include <turret-groups.hpp>
#include <version.hpp>
#include <work-distributor.hpp>
#include <work-sequencer.hpp>
#include <wreck.hpp>

namespace sphys
{

Engine::Engine(const sphy::CmdLinOptionsServer& options,
               cfg::ConfigManager& config)
    : options(options), config(config), state(EngineState::Init), saveConfig(),
      commandManager(), randWorldGen(0), randTest(0),
      modManager(config, options)
{
    ptrHandle = new ecs::PtrHandle();
    ptrHandle->engine = this;
    ptrHandle->componentFactory = &componentFactory;
    ptrHandle->registryMapping = &registryMapping;
    ptrHandle->systems = &systems;
    ptrHandle->taskSystem = &taskSystem;
    ptrHandle->world = &world;
    ptrHandle->engine = this;
    ptrHandle->workDistributor = &workDistributor;
    ptrHandle->colliderLib = &modManager.getColliderLib();
    ptrHandle->modManager = &modManager;
    ptrHandle->frameCnt = 0;
    ptrHandle->collisionLayerMat = &collisionLayerMat;
    ptrHandle->kpThrust =
        CFG_FLOAT(config, 25.0f, "engine", "physics", "kp-thrust");
    ptrHandle->kpTurn =
        CFG_FLOAT(config, 25.0f, "engine", "physics", "kp-turn");
    ptrHandle->angDrag =
        CFG_FLOAT(config, 0.1f, "engine", "physics", "ang-drag");
    ptrHandle->linDrag =
        CFG_FLOAT(config, 0.1f, "engine", "physics", "lin-drag");
    ptrHandle->minFaceTargetDist =
        CFG_FLOAT(config, 1.0f, "engine", "physics", "min-face-target-dist");
    intMap =
        1000 * CFG_UINT(config, 1000.0f, "engine", "net", "dump-int", "map");
    intRealtime =
        1000
        * CFG_UINT(config, 100.0f, "engine", "net", "dump-int", "realtime");
    intGeneral =
        1000 * CFG_UINT(config, 200.0f, "engine", "net", "dump-int", "general");
    intDebug =
        1000 * CFG_UINT(config, 100.0f, "engine", "net", "dump-int", "debug");
    intTaskPaths =
        1000
        * CFG_UINT(config, 500.0f, "engine", "net", "dump-int", "task-paths");
    intShipDetails =
        1000
        * CFG_UINT(config, 500.0f, "engine", "net", "dump-int", "ship-details");
    ptrHandle->miningRate =
        CFG_FLOAT(config, 0.01f, "engine", "mining", "mining-rate");
    ptrHandle->itemLifetime =
        CFG_FLOAT(config, 600.0f, "engine", "items", "item-lifetime");
    ptrHandle->itemReservation =
        (long)(CFG_FLOAT(config, 120.0f, "engine", "items", "reservation")
               * 1000000.0f);
    ptrHandle->ejectReservation =
        (long)(CFG_FLOAT(config, 30.0f, "engine", "items", "eject-reservation")
               * 1000000.0f);
    ptrHandle->ejectSpeed =
        CFG_FLOAT(config, 4.0f, "engine", "items", "eject-speed");
    ptrHandle->wreckLifetime =
        CFG_FLOAT(config, 180.0f, "engine", "wrecks", "lifetime");
    ptrHandle->wreckHealth =
        CFG_FLOAT(config, 0.5f, "engine", "wrecks", "health");
    ptrHandle->wreckScrap =
        CFG_FLOAT(config, 1.0f, "engine", "wrecks", "scrap");
    ptrHandle->wreckScrapItem =
        CFG_STRING(config, "Metal Scrap", "engine", "wrecks", "scrap-item");
    ptrHandle->salvageRate =
        CFG_FLOAT(config, 1.0f, "engine", "wrecks", "salvage-rate");
    ptrHandle->salvageScrap =
        CFG_FLOAT(config, 3.0f, "engine", "wrecks", "salvage-scrap");
    const auto readWeights = [&config](const string& key)
    {
        std::vector<std::pair<string, float>> weights;
        config.iterateThroughChildren(
            {"engine", "wrecks", key},
            [&weights](const cfg::ConfigNode& node)
            {
                std::vector<string> path;
                if (const auto value = node.get(path);
                    std::holds_alternative<float>(value))
                {
                    weights.emplace_back(node.getName(),
                                         std::get<float>(value));
                }
            });
        return weights;
    };
    ptrHandle->salvageItems = readWeights("salvage-items");
    ptrHandle->cargoLost =
        CFG_FLOAT(config, 0.6f, "engine", "wrecks", "cargo-lost");
    ptrHandle->cargoSpilled =
        CFG_FLOAT(config, 0.3f, "engine", "wrecks", "cargo-spilled");
    ptrHandle->cargoScrap =
        CFG_FLOAT(config, 0.25f, "engine", "wrecks", "cargo-scrap");
    ptrHandle->cargoScrapItems = readWeights("cargo-scrap-items");
    ptrHandle->volumeMultiplier =
        CFG_FLOAT(config, 1.0f, "engine", "modules", "volume-multiplier");
    ptrHandle->fuelItem =
        CFG_STRING(config, "Deuterium", "engine", "fuel", "item");
    ptrHandle->fuelConsumption = std::max(
        0.0f, CFG_FLOAT(config, 0.005f, "engine", "fuel", "consumption"));
    ptrHandle->fuelInitial =
        CFG_FLOAT(config, 0.8f, "engine", "fuel", "initial");
    for (const auto& [type, name] : magic_enum::enum_entries<def::DamageType>())
    {
        if (type == def::DamageType::NumDamageTypes)
        {
            continue;
        }
        string key(name);
        std::ranges::transform(
            key, key.begin(), [](unsigned char c) { return std::tolower(c); });
        auto& factor = ptrHandle->damageFactors.at(type);
        factor.shield = std::max(
            0.0f,
            CFG_FLOAT(
                config, factor.shield, "engine", "damage", key, "shield"));
        factor.hull = std::max(
            0.0f,
            CFG_FLOAT(config, factor.hull, "engine", "damage", key, "hull"));
    }
    ptrHandle->shieldRecharge =
        CFG_FLOAT(config, 0.02f, "engine", "shield", "recharge");
    ptrHandle->shieldDelay =
        (long)(CFG_FLOAT(config, 8.0f, "engine", "shield", "recharge-delay")
               * 1000000.0f);
    ptrHandle->supplyStack = (uint32_t)std::max(
        1.0f, CFG_FLOAT(config, 10.0f, "engine", "resupply", "stack-size"));
    ptrHandle->refuelBelow =
        CFG_FLOAT(config, 0.5f, "engine", "resupply", "refuel-below");
    ptrHandle->refuelTo =
        CFG_FLOAT(config, 1.0f, "engine", "resupply", "refuel-to");
    ptrHandle->supplyReserve =
        CFG_FLOAT(config, 0.5f, "engine", "resupply", "reserve");
    ptrHandle->droneRange =
        std::max(0.0f, CFG_FLOAT(config, 400.0f, "engine", "drones", "range"));
    ptrHandle->taskTimeout =
        (long)(CFG_FLOAT(config, 60.0f, "engine", "ai", "task-timeout")
               * 1000000.0f);
    int updThreads = CFG_UINT(config, 2.0f, "engine", "proc", "threads");
    maxFps = CFG_FLOAT(config, 600.0f, "engine", "proc", "max-fps");
    intAutosave = (long)(CFG_FLOAT(config, 10.0f, "engine", "autosave") * 60.0f
                         * 1000000.0f);
    realtimeZoomThr = CFG_FLOAT(config, 0.05f, "realtime-zoom-thr");
    ptrHandle->events = &eventDispatcher;
    eventDispatcher.config = {
        .projectileHitRadius = CFG_FLOAT(
            config, 1000.0f, "engine", "events", "radius", "projectile-hit"),
        .beamHitRadius = CFG_FLOAT(
            config, 1000.0f, "engine", "events", "radius", "beam-hit"),
        .turretFireRadius = CFG_FLOAT(
            config, 1000.0f, "engine", "events", "radius", "turret-fire"),
        .thrusterRadius = CFG_FLOAT(
            config, 1000.0f, "engine", "events", "radius", "thruster"),
        .collisionRadius = CFG_FLOAT(
            config, 1000.0f, "engine", "events", "radius", "collision"),
        .realtimeZoomThr = realtimeZoomThr,
    };

    ecs::initCollAvoid(config);
    ecs::initSafety(config);
    ecs::initCollisions(config);

    updThreads = std::clamp(updThreads, 1, 16);
    workDistributor.init(updThreads);
}

Engine::~Engine()
{
    delete ptrHandle;
}

void Engine::run()
{
    componentFactory.registerAllComponents();

    int i = 0;
    systems.registerSystem(ecs::sysLifetime, i += 10);
    systems.registerSystem(ecs::sysCollAvoid, i += 10);
    systems.registerSystem(ecs::sysSafety, i += 10);
    systems.registerSystem(ecs::sysMoveCtrl, i += 10);
    systems.registerSystem(ecs::sysPhyThrust, i += 10);
    systems.registerSystem(ecs::sysPhysics, i += 10);
    systems.registerSystem(ecs::sysItemPhysics, i += 10);
    systems.registerSystem(ecs::sysCollisionDetection, i += 10);
    systems.registerSystem(ecs::sysAnchorFixed, i += 10);
    systems.registerSystem(ecs::sysAi, i += 10);
    systems.registerSystem(ecs::sysTurret, i += 10);
    systems.registerSystem(ecs::sysDrone, i += 10);
    systems.registerSystem(ecs::sysProjPhysics, i += 10);
    systems.registerSystem(ecs::sysBeamPhysics, i += 10);
    systems.registerSystem(ecs::sysCollector, i += 10);
    systems.registerSystem(ecs::sysShield, i += 10);

    loadCollisionMatrix();
    registerConsoleCommands();

    registerSlowDumpComponent<ecs::Transform>();
    registerActiveSectorDumpComponent<ecs::Transform>();
    registerActiveSectorDumpComponent<ecs::Turret>();
    engineLoop();
}

void Engine::stop()
{
    stopRequested = true;
}

void Engine::engineLoop()
{
    using Clock = std::chrono::steady_clock;
    long lastSaveTime = tim::nowU();
    long lastUpdateTime = tim::nowU();
    long lastFpsUpdate = tim::nowU();

    const auto frameDuration =
        std::chrono::microseconds((uint32_t)(1000000 / maxFps));
    auto lastFrame = Clock::now();
    auto nextFrame = lastFrame + frameDuration;

    std::this_thread::sleep_for(std::chrono::milliseconds(10));

    while (!stopRequested)
    {
        std::this_thread::sleep_until(nextFrame);
        const auto now = Clock::now();
        const auto nowU = tim::nowU();
        const float dt = std::chrono::duration<float>(now - lastFrame).count();
        lastFrame = now;
        nextFrame += frameDuration;
        if (nextFrame < now)
            nextFrame = now;
        filteredFps = 0.9f * filteredFps + 0.1f * (1.0f / dt);

        DO_PERIODIC_U_EXTNOW(lastFpsUpdate,
                             5000000,
                             nowU,
                             [this]() { LG_I("FPS: {}", filteredFps); });

        switch (state)
        {
            case EngineState::Init:
                state = EngineState::LoadMods;
                break;
            case EngineState::LoadMods:
                if (loadMods())
                {
                    initPost();
                    startFromFolder();
                }
                else
                {
                    state = EngineState::Error;
                }
                break;
            case EngineState::LoadWorld:
                if (loadFromFolder())
                {
                    state = EngineState::Running;
                }
                else
                {
                    state = EngineState::Error;
                }
                break;
            case EngineState::CreateWorld:
                if (createFromConfig())
                {
                    state = EngineState::Running;
                }
                else
                {
                    state = EngineState::Error;
                }
                break;
            case EngineState::Running:
            {
                ptrHandle->simTime = nowU;
                update(dt);
                runConnectedClientWorkSequencers();
                clientUpd(nowU);
                if (intAutosave != 0)
                {
                    DO_PERIODIC_U_EXTNOW(
                        lastSaveTime, intAutosave, nowU, saveGame)
                }
            }
            break;
            case EngineState::Paused:
                break;
            case EngineState::Stopped:
                break;
            case EngineState::Error:
                LG_E("Engine error");
                stopRequested = true;
                break;
        }


        net::CmdQueueData recQueueData;
        while (receiveQueue.try_dequeue(recQueueData))
        {
            parseCommandData(recQueueData);
        }
    }

    if (state == EngineState::Running || state == EngineState::Paused)
    {
        LG_I("Shutdown requested, saving game...");
        saveGame();
    }
}

void Engine::initPost() {}

bool Engine::isShipAlive(ecs::EntityId entityId)
{
    const auto* slot = registryMapping.getEntity(entityId);
    auto* sector = slot ? world.getSector(slot->sectorId) : nullptr;
    return sector
           && !ecs::wreck::isWreck(*sector->getRegistry()->getRegistry(),
                                   slot->entity);
}

void Engine::update(float dt)
{
    ptrHandle->frameCnt++;
    // Update third person controlled vehicles
    for (auto handle : connectedClientHandles)
    {
        def::ClientInfo* clientInfo = clientLib.getItem(handle);
        auto& thrdCtrl = clientInfo->thirdPersonControl;
        if (clientInfo->activeEntity != ecs::EntityId::Invalid()
            && !isShipAlive(clientInfo->activeEntity))
        {
            LG_I("Ship of client {} was destroyed", clientInfo->name);
            clientInfo->activeEntity = ecs::EntityId::Invalid();
            thrdCtrl = {};
            prot::MsgComposer mcomp(net::SendType::TCP,
                                    clientInfo->connectData.connection);
            mcomp.startCommand(prot::cmd::ACTIVE_ENTITY_SWITCHED, 0);
            mcomp.ser->object(clientInfo->activeEntity);
            mcomp.execute(sendQueue);
        }
        if (clientInfo->activeEntity == ecs::EntityId::Invalid())
        {
            continue;
        }
        if (clientInfo->playerTurretEntity != clientInfo->activeEntity)
        {
            clientInfo->playerTurretEntity = clientInfo->activeEntity;
            setPlayerTurrets(clientInfo->activeEntity);
        }
        if (thrdCtrl.flags
            & (def::ThirdPersonControl::FLG_DRIVE_MANUAL
               | def::ThirdPersonControl::FLG_TURN_MANUAL
               | def::ThirdPersonControl::FLG_FIRE_WEAPONS))
        {
            ecs::EntityId entityId = clientInfo->activeEntity;
            auto slot = registryMapping.getEntity(entityId);
            if (!slot)
            {
                LG_W("Active entity not found for client {}", clientInfo->name);
                continue;
            }
            auto sector = world.getSector(slot->sectorId);
            if (!sector)
            {
                LG_W("Active entities sector could not be found for client {}",
                     clientInfo->name);
                continue;
            }
            auto* reg = sector->getRegistry()->getRegistry();
            auto* transform = reg->try_get<ecs::Transform>(slot->entity);
            auto* phyThrust = reg->try_get<ecs::PhyThrust>(slot->entity);
            auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(slot->entity);
            if (phyThrust && transform && moveCtrl)
            {
                if (thrdCtrl.thrust == vec2(0.0f, 0.0f))
                {
                    moveCtrl->moveMode = ecs::MoveCtrl::MoveMode::Brake;
                }
                else
                {
                    if (thrdCtrl.thrust.x == 0.0f)
                    {
                        moveCtrl->moveMode =
                            ecs::MoveCtrl::MoveMode::BrakeManeuver;
                    }
                    else if (thrdCtrl.thrust.y == 0.0f)
                    {
                        moveCtrl->moveMode = ecs::MoveCtrl::MoveMode::BrakeMain;
                    }
                    else
                    {
                        moveCtrl->moveMode = ecs::MoveCtrl::MoveMode::None;
                    }
                    // Local x = maneuver (strafe), y = main (forward); use
                    // Transform::rot — TransformCache may lag when rotVel is
                    // small.
                    phyThrust->setThrustLocal(
                        thrdCtrl.thrust
                            * vec2(phyThrust->thrustManeuverMax,
                                   phyThrust->thrustMainMax),
                        *transform);
                }
                const bool useRate =
                    thrdCtrl.flags & def::ThirdPersonControl::FLG_TURN_RATE;
                const auto* body = reg->try_get<ecs::PhysicsBody>(slot->entity);
                if ((useRate ? thrdCtrl.turnRate : thrdCtrl.torque) == 0.0f)
                {
                    moveCtrl->turnMode = ecs::MoveCtrl::TurnMode::Brake;
                }
                else if (useRate && body)
                {
                    constexpr float reactionTime = 0.15f;  // [s]
                    const float rate = std::clamp(thrdCtrl.turnRate,
                                                  -phyThrust->maxRotVel,
                                                  phyThrust->maxRotVel);
                    moveCtrl->turnMode = ecs::MoveCtrl::TurnMode::None;
                    phyThrust->setTorque(body->inertia
                                         * ((rate - body->rotVel) / reactionTime
                                            + ptrHandle->angDrag * rate));
                }
                else
                {
                    moveCtrl->turnMode = ecs::MoveCtrl::TurnMode::None;
                    phyThrust->setTorque(thrdCtrl.torque
                                         * phyThrust->maxTorque);
                }
            }
            else
            {
                LG_W(
                    "PhyThrust, Transform, or MoveCtrl not found for client {}",
                    clientInfo->name);
                continue;
            }
        }
    }
    world.update(dt, ptrHandle);
    markPlayerSectors();
}

void Engine::runConnectedClientWorkSequencers()
{
    for (auto handle : connectedClientHandles)
    {
        clientLib.getItem(handle)->executeWorkSequencer();
    }
}

void Engine::startFromFolder()
{
    std::string saveFld = options.savedir + "/save-data";
    if (options.worldconf.empty() && fs::exists(saveFld))
    {
        state = EngineState::LoadWorld;
    }
    else
    {
        state = EngineState::CreateWorld;
    }
}

bool Engine::loadFromFolder()
{
    // if (!world.createFromSave(saveConfig, options.savedir, ptrHandle))
    // {
    //     LG_E("Failed to load world from save");
    //     return false;
    // }
    // todo: replace when save/load is implemented
    createFromConfig();
    return true;
}

bool Engine::createFromConfig()
{
    const std::string configPath = options.worldconf.empty()
                                       ? options.savedir + "/config.yaml"
                                       : options.worldconf;
    if (fs::exists(configPath))
    {
        try
        {
            saveConfig.clear();
            saveConfig.addDefs(configPath);
            worldSetup = WorldSetup::fromYaml(YAML::LoadFile(configPath));
            saveType = magic_enum::enum_cast<SaveType>(
                           CFG_STRING(saveConfig, string("Normal"), "type"))
                           .value_or(SaveType::Normal);
        }
        catch (const std::exception& e)
        {
            LG_E("Invalid world config {}: {}", configPath, e.what());
            return false;
        }

        const uint32_t seedWorldGen =
            worldSetup.randomSeed
                ? std::random_device{}()
                : CFG_UINT(saveConfig, 0.0f, "seed", "world-gen");
        LG_E("Seed: {}", seedWorldGen);
        randWorldGen = misc::RandGen(seedWorldGen);

        if (!world.createFromConfig(saveConfig, ptrHandle))
        {
            LG_E("Failed to create world from config");
            return false;
        }
        populateWorld();
    }
    else
    {
        LG_E("Config file not found: {}", configPath);
        return false;
    }
    LG_I("Creating from config: {}", configPath);
    return true;
}

bool Engine::loadMods()
{
    LG_I("Loading mods");
    std::string modListPath = options.moddir + "/modlist.txt";

    std::vector<std::string> modList;
    if (!modManager.parseModList(modListPath, modList))
    {
        LG_E("Failed to parse mod list");
        return false;
    }
    if (!modManager.checkDependencies(modList, options.moddir))
    {
        LG_E("Failed to check dependencies");
        return false;
    }
    mod::PtrHandles ptrHandles;
    if (!modManager.loadMods(ptrHandles))
    {
        LG_E("Failed to load mods");
    }
    if (ptrHandle->fuelConsumption > 0.0f
        && !modManager.getItemLib().getHandle(ptrHandle->fuelItem).isValid())
    {
        LG_E("Fuel {} not found, ships can not move", ptrHandle->fuelItem);
    }
    return true;
}

void Engine::saveGame()
{
    if (saveType != SaveType::Menu && saveType != SaveType::Scenario)
    {
        world.saveWorld(options.savedir);
    }
}

def::ClientInfoHandle Engine::registerClient(const def::ClientInfo& clientInfo)
{
    return clientLib.addItem(clientInfo.connectData.token, clientInfo);
}

void Engine::parseCommandData(const net::CmdQueueData& cmdData)
{
    if (cmdData.sendType == net::SendType::TCP && cmdData.tcpDisconnected)
    {
        handleTcpDisconnect(
            cmdData.tcpConnection,
            def::ClientInfoHandle(cmdData.tcpDisconnectedHandleValue));
        return;
    }

    try
    {
        std::string token;
        const udp::endpoint* udpEndpoint;
        net::TcpConnection* tcpConnection = nullptr;
        def::ClientInfoHandle clientInfoHandle =
            def::ClientInfoHandle::Invalid();
        def::ClientInfo* clientInfo = nullptr;

        const std::vector<uint8_t>& data = cmdData.data;
        bitsery::Deserializer<InputAdapter> cmddes(
            InputAdapter{data.begin(), data.size()});

        if (cmdData.sendType == net::SendType::UDP)
        {
            cmddes.text1b(token, 16);
            if (token.length() != 16)
            {
                LG_W("Invalid token length received from ip {}",
                     cmdData.udpEndpoint.address().to_string());
                return;
            }
            def::ClientInfoHandle handle = clientLib.getHandle(token);
            if (!handle.isValid())
            {
                LG_W("Invalid token received from ip {}",
                     cmdData.udpEndpoint.address().to_string());
                return;
            }
            clientInfo = clientLib.getItem(handle);
            udpEndpoint = &cmdData.udpEndpoint;
        }
        else if (cmdData.sendType == net::SendType::TCP)
        {
            tcpConnection = cmdData.tcpConnection;
            clientInfoHandle = *(
                (def::ClientInfoHandle*)&tcpConnection->getClientInfoHandle());
            if (clientInfoHandle.isValid())
            {
                clientInfo = clientLib.getItem(clientInfoHandle);
            }
        }

        while (cmddes.adapter().currentReadPos()
               <= data.size() - prot::kCommandHeaderSize)
        {
            uint16_t cmd;
            uint8_t flags;
            uint32_t len;
            cmddes.value2b(cmd);
            cmddes.value1b(flags);
            cmddes.value4b(len);
            size_t dataStartPos = cmddes.adapter().currentReadPos();

            if (len > prot::kMaxCommandPayloadBytes)
            {
                LG_E("Command payload length too large: cmd={}, len={}",
                     cmd,
                     len);
                break;
            }
            if (dataStartPos + len > data.size())
            {
                LG_W("Command data too short cmd={}, len={}", cmd, len);
                break;
            }
            parseCommand(cmddes,
                         token,
                         udpEndpoint,
                         tcpConnection,
                         clientInfoHandle,
                         clientInfo,
                         cmdData.sendType,
                         cmd,
                         flags,
                         dataStartPos + len);
            if (cmddes.adapter().error() != bitsery::ReaderError::NoError)
            {
                // The position can not be changed anymore, would never end
                LG_W("Invalid data of command {}, ignore the rest", cmd);
                break;
            }
            size_t readPos = cmddes.adapter().currentReadPos();
            if (readPos - dataStartPos != len)
            {
                LG_W(
                    "Command data length mismatch: Cmd: {}, Flags: {}, "
                    "Expected: {}, Read: {}",
                    cmd,
                    flags,
                    len,
                    cmddes.adapter().currentReadPos() - dataStartPos);
            }
            cmddes.adapter().currentReadPos(dataStartPos + len);
        }
    }
    catch (const std::exception& e)
    {
        LG_E("Error parsing command message: {}", e.what());
    }
}

void Engine::parseCommand(bitsery::Deserializer<InputAdapter>& cmddes,
                          std::string& uuid,
                          const udp::endpoint* udpEndpoint,
                          net::TcpConnection* tcpConnection,
                          def::ClientInfoHandle clientInfoHandle,
                          def::ClientInfo* clientInfo,
                          net::SendType sendType,
                          uint16_t cmd,
                          uint8_t flags,
                          size_t dataEndPos)
{
    switch (cmd)
    {
        case prot::cmd::LOG:
        {
            if (sendType == net::SendType::UDP && (flags & CMD_FLAG_RESP) == 0)
            {
                std::string str;
                cmddes.text1b(str, 256);
                if (sendType == net::SendType::UDP)
                {
                    LG_I("UDP Log from {}: {}", clientInfo->name, str);
                }
                else if (sendType == net::SendType::TCP)
                {
                    LG_I("TCP Log from {}: {}", clientInfo->name, str);
                }
            }
            break;
        }
        case prot::cmd::TIME_SYNC:
        {
            if (sendType == net::SendType::UDP && (flags & CMD_FLAG_RESP) == 0)
            {
                long d = tim::nowU();
                prot::MsgComposer mcomp(net::SendType::UDP, *udpEndpoint);
                mcomp.startCommand(prot::cmd::TIME_SYNC, CMD_FLAG_RESP);
                mcomp.ser->value8b(d);
                mcomp.execute(sendQueue);
            }
            break;
        }
        case prot::cmd::VERSION_CHECK:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                uint16_t major;
                uint16_t minor;
                uint16_t patch;
                cmddes.value2b(major);
                cmddes.value2b(minor);
                cmddes.value2b(patch);
                prot::MsgComposer mcomp(net::SendType::TCP, tcpConnection);
                mcomp.startCommand(prot::cmd::VERSION_CHECK, CMD_FLAG_RESP);
                mcomp.ser->value2b(version::MAJOR);
                mcomp.ser->value2b(version::MINOR);
                mcomp.ser->value2b(version::PATCH);
                mcomp.execute(sendQueue);
            }
            break;
        }
        case prot::cmd::AUTHENTICATE:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                LG_I("Authentication request from tcp");
                std::string token;
                uint16_t portUdp;
                uint16_t major;
                uint16_t minor;
                uint16_t patch;
                cmddes.value2b(major);
                cmddes.value2b(minor);
                cmddes.value2b(patch);
                cmddes.text1b(token, 16);
                cmddes.value2b(portUdp);
                if (token.length() == 16 && major == version::MAJOR)
                {
                    def::ClientInfoHandle handle = clientLib.getHandle(token);
                    if (handle.isValid())
                    {
                        def::ClientInfo* clientInfo = clientLib.getItem(handle);
                        if (clientInfo->connectData.connection != nullptr
                            && clientInfo->connectData.connection
                                   != tcpConnection)
                        {
                            clientInfo->connectData.connection->close();
                        }
                        clientInfo->clearWorkSequencer();
                        auto address =
                            tcpConnection->socket().remote_endpoint().address();
                        clientInfo->connectData.udpPortCli = portUdp;
                        clientInfo->connectData.address = address;
                        clientInfo->connectData.udpEndpoint =
                            udp::endpoint(address, portUdp);
                        clientInfo->connectData.connection = tcpConnection;
                        clientInfo->connectData.connection->setClientInfoHandle(
                            *((net::TcpClientInfoHandle*)&handle));
                        bool alreadyConnected = false;
                        for (const auto& connected : connectedClientHandles)
                        {
                            if (connected.value() == handle.value())
                            {
                                alreadyConnected = true;
                                break;
                            }
                        }
                        if (!alreadyConnected)
                        {
                            connectedClientHandles.push_back(handle);
                        }
                        LG_I(
                            "Client authenticated. ip={}, udp port={}, "
                            "token={}",
                            address.to_string(),
                            portUdp,
                            token);
                        prot::MsgComposer mcomp(net::SendType::TCP,
                                                tcpConnection);
                        mcomp.startCommand(prot::cmd::AUTHENTICATE,
                                           CMD_FLAG_RESP);
                        mcomp.startCommand(prot::cmd::ACTIVE_ENTITY_SWITCHED,
                                           0);
                        mcomp.ser->object(clientInfo->activeEntity);
                        mcomp.execute(sendQueue);
                        return;
                    }
                }
                tcpConnection->close();
                LG_E("Client not authenticated. Close connection. {}", token);
            }
            break;
        }
        case prot::cmd::WORLD_INFO:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                LG_I("Sending world info");
                prot::MsgComposer mcomp(net::SendType::TCP, tcpConnection);
                mcomp.startCommand(prot::cmd::WORLD_INFO, CMD_FLAG_RESP);
                auto worldShape = world.getWorldShape();
                mcomp.ser->object(worldShape);
                mcomp.ser->value4b(realtimeZoomThr);
                mcomp.execute(sendQueue);
            }
            break;
        }
        case prot::cmd::CLIENT_INFO:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                LG_I("Sending client info");
                prot::MsgComposer mcomp(net::SendType::TCP, tcpConnection);
                mcomp.startCommand(prot::cmd::CLIENT_INFO, CMD_FLAG_RESP);
                mcomp.ser->object(*clientInfo);
                mcomp.execute(sendQueue);
            }
            break;
        }
        case prot::cmd::NOTIFY_CLIENT_READY:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                LG_I("Server accepted client readyness of {}",
                     clientInfo->name);
                activeClientHandles.push_back(clientInfoHandle);
                prot::MsgComposer mcomp(net::SendType::TCP, tcpConnection);
                mcomp.startCommand(prot::cmd::NOTIFY_CLIENT_READY,
                                   CMD_FLAG_RESP);
                mcomp.execute(sendQueue);
            }
            break;
        }
        case prot::cmd::CONSOLE_CMD:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                string data;
                string response;
                cmddes.text1b(data,
                              dataEndPos - cmddes.adapter().currentReadPos());
                if (clientInfo)
                {
                    if (clientInfo->dbgFlags & def::Dbg::enConsole)
                    {
                        try
                        {
                            response = commandManager.executeCommand(data);
                        }
                        catch (const std::exception& e)
                        {
                            response = "Failed: " + std::string(e.what());
                        }
                    }
                    else
                    {
                        response = "Failed: Client " + clientInfo->name
                                   + " is not a console";
                    }
                }
                else
                {
                    response = "Failed: Client info not found";
                }
                prot::MsgComposer mcomp(net::SendType::TCP, tcpConnection);
                mcomp.startCommand(prot::cmd::CONSOLE_CMD, CMD_FLAG_RESP);
                mcomp.ser->text1b(response, response.size());
                mcomp.execute(sendQueue);
            }
            break;
        }
        case prot::cmd::REQ_ALL_COMPONENTS:
        {
            if ((flags & CMD_FLAG_RESP) == 0)
            {
                ecs::EntityId entityId;
                cmddes.value4b(entityId.index);
                cmddes.value2b(entityId.generation);
                sendAllComponents(entityId, tcpConnection);
            }
            break;
        }
        case prot::cmd::ACK_WORKSEQUENCER:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP))
            {
                // todo: thread safety??
                clientInfo->ackWorkSequencer();
            }
            break;
        }
        case prot::cmd::SEL_CMD_MOVETO:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                ecs::EntityId entityId;
                def::SectorCoords sectorCoords;
                prot::cmd::MoveToFlags moveToFlags;
                cmddes.object(entityId);
                cmddes.object(sectorCoords);
                cmddes.value1b(*((uint8_t*)&moveToFlags));
                addShipTask(entityId,
                            ai::taskdata::Goto{
                                .config = {.target = {.pos = sectorCoords}}},
                            moveToFlags.queue);
            }
            break;
        }
        case prot::cmd::SEL_CMD_COLLECT:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                ecs::EntityId entityId;
                uint32_t sectorId;
                GenericHandle32 itemHandle;
                prot::cmd::MoveToFlags moveToFlags;
                cmddes.object(entityId);
                cmddes.value4b(sectorId);
                cmddes.object(itemHandle);
                cmddes.value1b(*((uint8_t*)&moveToFlags));
                auto* sector = world.getSector(sectorId);
                const auto* item = sector ? sector->itemPool.getObject(
                                                opool::ItemHandle(itemHandle))
                                          : nullptr;
                if (!item)
                {
                    LG_D("Item to collect does not exist anymore");
                    break;
                }
                addShipTask(
                    entityId,
                    ai::taskdata::CollectItem{
                        .config = {.sectorId = sectorId,
                                   .item = itemHandle,
                                   .pos = {.pos = sector->getCoords(),
                                           .sectorPos = item->transform.pos}}},
                    moveToFlags.queue);
            }
            break;
        }
        case prot::cmd::SEL_CMD_FOLLOW:
        case prot::cmd::SEL_CMD_ATTACK:
        case prot::cmd::SEL_CMD_MINE:
        case prot::cmd::SEL_CMD_SALVAGE:
        case prot::cmd::SEL_CMD_RESUPPLY:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                ecs::EntityId entityId;
                ecs::EntityId target;
                prot::cmd::MoveToFlags moveToFlags;
                cmddes.object(entityId);
                cmddes.object(target);
                cmddes.value1b(*((uint8_t*)&moveToFlags));
                if (entityId == target || !registryMapping.getEntity(target))
                {
                    LG_D("Entity {} is no valid target", target);
                    break;
                }
                ai::taskdata::TaskData task;
                if (cmd == prot::cmd::SEL_CMD_ATTACK)
                {
                    task = ai::taskdata::Attack{.config = {.target = target}};
                }
                else if (cmd == prot::cmd::SEL_CMD_MINE)
                {
                    task = ai::taskdata::Mine{.config = {.asteroid = target}};
                }
                else if (cmd == prot::cmd::SEL_CMD_SALVAGE)
                {
                    task = ai::taskdata::Salvage{.config = {.wreck = target}};
                }
                else if (cmd == prot::cmd::SEL_CMD_RESUPPLY)
                {
                    task = ai::taskdata::Resupply{.config = {.target = target}};
                }
                else
                {
                    task = ai::taskdata::Follow{.config = {.target = target}};
                }
                addShipTask(entityId, task, moveToFlags.queue);
            }
            break;
        }
        case prot::cmd::ALL_ENTT_COMPONENTS:
        {
            if ((flags & CMD_FLAG_RESP) == 0)
            {
                LG_D("Sending all entt components to client {}",
                     clientInfo->name);
                sendAllEnttComponents(clientInfo, tcpConnection);
            }
            break;
        }
        case prot::cmd::THIRD_PERSON_CTRL:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                def::ThirdPersonControl& thirdPersonControl =
                    clientInfo->thirdPersonControl;
                cmddes.object(thirdPersonControl);
                if (thirdPersonControl.releaseId
                    != clientInfo->controlReleaseId)
                {
                    thirdPersonControl.release(clientInfo->controlReleaseId);
                }
                handleThirdPersonControl(clientInfo, tcpConnection);
            }
            break;
        }
        case prot::cmd::CLIENT_VIEW_RECT:
        {
            cmddes.object(clientInfo->clientViewRect);
            break;
        }
        case prot::cmd::SUB_TASK_PATHS:
        {
            uint16_t num = 0;
            cmddes.value2b(num);
            if (!clientInfo || num > taskpath::kMaxShips)
            {
                break;
            }
            clientInfo->taskPathShips.resize(num);
            for (auto& ship : clientInfo->taskPathShips)
            {
                cmddes.object(ship);
            }
            clientInfo->lastClientUpdTaskPaths = 0;
            break;
        }
        case prot::cmd::SUB_SHIP_DETAILS:
        {
            if (clientInfo)
            {
                cmddes.object(clientInfo->shipDetailsShip);
                clientInfo->lastClientUpdShipDetails = 0;
            }
            break;
        }
        case prot::cmd::SEL_CMD_EJECT:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                ecs::EntityId entityId;
                GenericHandle itemHandle;
                uint32_t quantity = 0;
                cmddes.object(entityId);
                cmddes.object(itemHandle);
                cmddes.value4b(quantity);
                ejectCargo(clientInfo,
                           entityId,
                           gobj::ItemHandle(itemHandle),
                           quantity);
            }
            break;
        }
        case prot::cmd::SEL_CMD_DEFAULT_TASK:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                ecs::EntityId entityId;
                shipdetails::TaskSettings settings;
                cmddes.object(entityId);
                cmddes.object(settings);
                setShipDefaultTask(clientInfo, entityId, settings);
            }
            break;
        }
        case prot::cmd::SEL_CMD_TURRET_ASSIGN:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                ecs::EntityId entityId;
                uint8_t module = 0;
                uint8_t group = 0;
                cmddes.object(entityId);
                cmddes.value1b(module);
                cmddes.value1b(group);
                entt::entity ship = entt::null;
                auto* sector = findCommandedShip(clientInfo, entityId, ship);
                if (sector
                    && ai::turretgroups::assign(
                        ptrHandle, sector, ship, module, group))
                {
                    updateShipInfos();
                }
            }
            break;
        }
        case prot::cmd::SEL_CMD_TURRET_GROUP:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                ecs::EntityId entityId;
                uint8_t group = 0;
                ecs::TurretGroup settings;
                cmddes.object(entityId);
                cmddes.value1b(group);
                cmddes.object(settings);
                entt::entity ship = entt::null;
                auto* sector = findCommandedShip(clientInfo, entityId, ship);
                if (sector
                    && ai::turretgroups::configure(
                        ptrHandle, sector, ship, group, settings))
                {
                    updateShipInfos();
                }
            }
            break;
        }
        case prot::cmd::SEL_CMD_COMBAT:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                ecs::EntityId entityId;
                ecs::Combat combat;
                cmddes.object(entityId);
                cmddes.object(combat);
                entt::entity ship = entt::null;
                auto* sector =
                    combat.isValid()
                        ? findCommandedShip(clientInfo, entityId, ship)
                        : nullptr;
                if (sector)
                {
                    sector->getRegistry()
                        ->getRegistry()
                        ->emplace_or_replace<ecs::Combat>(ship, combat);
                    updateShipInfos();
                }
            }
            break;
        }
        case prot::cmd::SEL_CMD_DRONES:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                ecs::EntityId entityId;
                uint8_t type = 0;
                uint8_t behaviour = 0;
                cmddes.object(entityId);
                cmddes.value1b(type);
                cmddes.value1b(behaviour);
                entt::entity ship = entt::null;
                auto* sector = findCommandedShip(clientInfo, entityId, ship);
                auto* hangar = sector ? sector->getRegistry()
                                            ->getRegistry()
                                            ->try_get<ecs::Hangar>(ship)
                                      : nullptr;
                if (hangar && type < hangar->behaviour.size()
                    && behaviour < (uint8_t)def::DroneBehaviour::Count)
                {
                    hangar->behaviour[type] = (def::DroneBehaviour)behaviour;
                }
            }
            break;
        }
        case prot::cmd::SEL_CMD_COLLECT_FILTER:
        {
            if (sendType == net::SendType::TCP && (flags & CMD_FLAG_RESP) == 0)
            {
                ecs::EntityId entityId;
                ecs::CollectFilter filter;
                cmddes.object(entityId);
                cmddes.object(filter);
                entt::entity ship = entt::null;
                auto* sector = findCommandedShip(clientInfo, entityId, ship);
                if (sector
                    && cmddes.adapter().error()
                           == bitsery::ReaderError::NoError)
                {
                    std::erase_if(filter.blocked,
                                  [this](const GenericHandle& item)
                                  {
                                      return !modManager.getItemLib().getItem(
                                          gobj::ItemHandle(item));
                                  });
                    sector->getRegistry()
                        ->getRegistry()
                        ->emplace_or_replace<ecs::CollectFilter>(
                            ship, std::move(filter));
                    updateShipInfos();
                }
            }
            break;
        }
        case prot::cmd::DBG_SUBSCRIBE:
        {
            uint16_t overlays;
            cmddes.value2b(overlays);
            if (clientInfo)
            {
                const bool allowed =
                    clientInfo->dbgFlags & def::Dbg::enDebugDraw;
                clientInfo->dbgOverlays =
                    allowed ? overlays & dbgdraw::ServerOverlays
                            : dbgdraw::NoOverlays;
            }
            break;
        }
        case prot::cmd::SHUTDOWN:
            stop();
            break;
        default:
            break;
    }
}

void Engine::postWorldSetup() {}

void Engine::registerConsoleCommands()
{
    commandManager.registerCommand(
        {"ping"},
        [this](const cmd::CommandArgs&) { return "Ok: Pong"; },
        "Reply with a pong message");

    commandManager.registerCommand({"log", "warn"},
                                   [this](const cmd::CommandArgs& a)
                                   {
                                       LG_W("{}", a.flags.at("-m"));
                                       return "Ok";
                                   },
                                   "Log a warning on the server",
                                   {{"-m", "Message text", true}});

    commandManager.registerCommand({"log"},
                                   [this](const cmd::CommandArgs& a)
                                   {
                                       LG_I("{}", a.flags.at("-m"));
                                       return "Ok";
                                   },
                                   "Log an info message on the server",
                                   {{"-m", "Message text", true}});

    commandManager.registerCommand(
        {"help"},
        [this](const cmd::CommandArgs& a)
        {
            if (a.positionals.empty())
            {
                return commandManager.help("");
            }
            string path = a.positionals[0];
            for (size_t i = 1; i < a.positionals.size(); ++i)
            {
                path += "." + a.positionals[i];
            }
            return commandManager.help(path);
        },
        "List all commands, or: help <cmd> [subcmd ...] (e.g. help asset "
        "list)");
    /*
    commandManager.registerCommand(
        {"asset", "list"},
        [this](const cmd::CommandArgs& a)
        {
            string cat = "all";
            const auto it = a.flags.find("-c");
            if (it != a.flags.end() && !it->second.empty())
            {
                cat = it->second;
            }
            else if (!a.positionals.empty())
            {
                cat = a.positionals[0];
            }
            return assetFactory.assetList(cat);
        },
        "List assets, optionally filtered by category",
        {{"-c", "Category filter (default: all)", false}});

    commandManager.registerCommand(
        {"asset", "info"},
        [this](const cmd::CommandArgs& a)
        { return assetFactory.assetInfo(a.flags.at("-a")); },
        "Print information for one asset",
        {{"-a", "Asset id", true}});
    commandManager.registerCommand(
        {"phy", "set"},
        [this](const cmd::CommandArgs& a) -> std::string
        {
            try
            {
                const uint32_t idx = std::stoul(a.flags.at("-e"));
                ecs::EntityId entityId = ecs.getEntityIdFromIdx(idx);
                entt::entity ent = ecs.getEntity(entityId);
                if (ent == entt::null)
                {
                    return "Failed: Entity not found";
                }
                auto* pb = ecs.getRegistry().try_get<ecs::PhysicsBody>(ent);
                if (!pb)
                {
                    return "Failed: PhysicsBody component not found";
                }
                const auto mIt = a.flags.find("-m");
                const auto iIt = a.flags.find("-i");
                const bool hasMass =
                    mIt != a.flags.end() && !mIt->second.empty();
                const bool hasInertia =
                    iIt != a.flags.end() && !iIt->second.empty();
                if (!hasMass && !hasInertia)
                {
                    return "Failed: Provide -m and/or -i";
                }
                if (hasMass)
                {
                    const float mass = std::stof(mIt->second);
                    if (!(mass > 0.0f))
                    {
                        return "Failed: mass must be > 0";
                    }
                    pb->mass = mass;
                }
                if (hasInertia)
                {
                    const float inertia = std::stof(iIt->second);
                    if (!(inertia > 0.0f))
                    {
                        return "Failed: inertia must be > 0";
                    }
                    pb->inertia = inertia;
                }
                return "Ok";
            }
            catch (const std::exception& e)
            {
                return std::string("Failed: ") + e.what();
            }
        },
        "Set physics body mass/inertia for one entity",
        {{"-e", "Entity id", true},
         {"-m", "Mass (>0)", false},
         {"-i", "Inertia (>0)", false}});
    */
    commandManager.registerCommand(
        {"phy", "setk"},
        [this](const cmd::CommandArgs& a) -> std::string
        {
            try
            {
                const auto ktIt = a.flags.find("-kt");
                const auto krIt = a.flags.find("-kr");
                const bool hasKt =
                    ktIt != a.flags.end() && !ktIt->second.empty();
                const bool hasKr =
                    krIt != a.flags.end() && !krIt->second.empty();
                if (!hasKt && !hasKr)
                {
                    return "Failed: Provide -kt and/or -kr";
                }
                if (hasKt)
                {
                    const float kpThrust = std::stof(ktIt->second);
                    if (!(kpThrust >= 0.0f))
                    {
                        return "Failed: kp-thrust must be >= 0";
                    }
                    ptrHandle->kpThrust = kpThrust;
                }
                if (hasKr)
                {
                    const float kpTurn = std::stof(krIt->second);
                    if (!(kpTurn >= 0.0f))
                    {
                        return "Failed: kp-turn must be >= 0";
                    }
                    ptrHandle->kpTurn = kpTurn;
                }
                return "Ok";
            }
            catch (const std::exception& e)
            {
                return std::string("Failed: ") + e.what();
            }
        },
        "Set global physics controller gains (thrust/turn)",
        {{"-kt", "Thrust velocity P gain (>=0)", false},
         {"-kr", "Turn velocity P gain (>=0)", false}});
}

void Engine::clientUpd(long frametime)
{
    eventDispatcher.dispatch(
        activeClientHandles, clientLib, ptrHandle, sendQueue);
    forActiveClients(
        [this, frametime](def::ClientInfo* clientInfo)
        {
            const auto& vr = clientInfo->clientViewRect;
            bool isRealtime = vr.viewMode == gfx::GameViewMode::ThirdPerson
                              || (vr.viewMode == gfx::GameViewMode::Map
                                  && vr.zoom > realtimeZoomThr);
            if (isRealtime)
            {
                // Realtime update ============================================
                if (lastClientViewRect != clientInfo->clientViewRect)
                {
                    lastClientViewRect = clientInfo->clientViewRect;
                }
                clientUpdRealtimeChangedOpoolObjs(clientInfo, frametime);
                DO_PERIODIC_U_EXTNOW(
                    clientInfo->lastClientUpdRealtime,
                    intRealtime,
                    frametime,
                    [&]()
                    {
                        clientUpdRealtime(clientInfo, frametime);
                        clientUpdBeams(clientInfo, frametime, true);
                        clientUpdAudibleShips(clientInfo, frametime);
                    });
                if (clientInfo->dbgOverlays != dbgdraw::NoOverlays)
                {
                    DO_PERIODIC_U_EXTNOW(
                        clientInfo->lastClientUpdDebug,
                        intDebug,
                        frametime,
                        [&]()
                        {
                            debugStream.sendSnapshot(
                                *clientInfo, ptrHandle, frametime, sendQueue);
                        });
                }
            }
            else if (vr.viewMode == gfx::GameViewMode::Map)
            {
                // Map update =================================================
                if (lastClientViewRect != clientInfo->clientViewRect)
                {
                    // todo: calculate area newRect without oldRect and only
                    // send entities in this unknown area to reduce bandwidth
                    DO_PERIODIC_U_EXTNOW(
                        clientInfo->lastClientUpdMap,
                        intRealtime,
                        frametime,
                        [&]()
                        {
                            LG_D("Instant map update");
                            clientUpdMap(clientInfo, frametime);
                            lastClientViewRect = clientInfo->clientViewRect;
                        });
                }
                else
                {
                    DO_PERIODIC_U_EXTNOW(
                        clientInfo->lastClientUpdMap,
                        intMap,
                        frametime,
                        [&]() { clientUpdMap(clientInfo, frametime); });
                }
            }
            else
            {
                // Menu and such
            }

            if (vr.viewMode == gfx::GameViewMode::Map
                && !clientInfo->taskPathShips.empty())
            {
                DO_PERIODIC_U_EXTNOW(
                    clientInfo->lastClientUpdTaskPaths,
                    intTaskPaths,
                    frametime,
                    [&]() { clientUpdTaskPaths(clientInfo, frametime); });
            }

            if (vr.viewMode == gfx::GameViewMode::Map
                && clientInfo->shipDetailsShip != ecs::EntityId::Invalid())
            {
                DO_PERIODIC_U_EXTNOW(clientInfo->lastClientUpdShipDetails,
                                     intShipDetails,
                                     frametime,
                                     [&]()
                                     { clientUpdShipDetails(clientInfo); });
            }

            if (isRealtime || vr.viewMode == gfx::GameViewMode::Map)
            {
                DO_PERIODIC_U_EXTNOW(
                    clientInfo->lastClientUpdGeneral,
                    intGeneral,
                    frametime,
                    [&]() { clientUpdGeneral(clientInfo, frametime); });
            }
        });
}

// void Engine::clientUpdRealtimeOpool(def::ClientInfo* clientInfo, long
// frametime)
// {

//     sendOpoolData<opool::Projectile>(
//         clientInfo,
//         prot::cmd::SEND_BEGIN_PROJ,
//         6 + 16,
//         [](bitsery::Serializer<OutputAdapter>& ser,
//            opool::Projectile& item,
//            opool::ProjectileHandle handle)
//         {
//             ser.object(handle.toGenericHandle());
//             ser.object(item.transform);
//             ser.object(item.proj.toGenericHandle());
//         });
// }

static void writeProjectile(const con::AABB& aabb,
                            bitsery::Serializer<OutputAdapter>& ser,
                            const opool::Projectile& proj,
                            opool::ProjectileHandle handle)
{
    if (aabb.containsPoint(proj.transform.pos))
    {
        ser.object(handle.toGenericHandle());
        ser.object(proj.transform);
        ser.object(proj.proj.toGenericHandle());
    }
}

static void writeBeam(const con::AABB& aabb,
                      bitsery::Serializer<OutputAdapter>& ser,
                      const opool::Beam& beam,
                      opool::BeamHandle handle)
{
    const con::AABB aabbBeam = {
        .lower = glm::min(beam.origin.pos, beam.point2),
        .upper = glm::max(beam.origin.pos, beam.point2)};
    if (aabb.overlaps(aabbBeam))
    {
        ser.object(handle.toGenericHandle());
        ser.object(beam.origin.pos);
        ser.object(beam.point2);
        ser.object(beam.beam.toGenericHandle());
    }
}

static void writeDrone(const con::AABB& aabb,
                       bitsery::Serializer<OutputAdapter>& ser,
                       const opool::Drone& drone,
                       opool::DroneHandle handle)
{
    if (aabb.containsPoint(drone.transform.pos))
    {
        ser.object(handle.toGenericHandle());
        ser.object(drone.transform);
        uint8_t flags = drone.below ? prot::cmd::DRONE_FLAG_BELOW : 0;
        flags |= drone.contactTime > 0.0f ? prot::cmd::DRONE_FLAG_WELDS : 0;
        ser.value1b(flags);
        ser.object(drone.type.toGenericHandle());
        ser.object(drone.race.toGenericHandle());
    }
}

void Engine::clientUpdRealtimeChangedOpoolObjs(def::ClientInfo* clientInfo,
                                               long frametime)
{
    const auto& tl = clientInfo->clientViewRect.tl;
    const auto& br = clientInfo->clientViewRect.br;
    // Also at sector borders, objects are destroyed right behind them
    constexpr float margin = 100.0f;
    const float halfSize = world.getWorldShape().sectorSize / 2.0f;
    for (uint32_t secX = tl.pos.x; secX <= br.pos.x; ++secX)
    {
        for (uint32_t secY = tl.pos.y; secY <= br.pos.y; ++secY)
        {
            auto sector = world.getSectorByCoords(secX, secY);
            if (!sector)
            {
                continue;
            }
            const vec2 lower((secX == tl.pos.x) ? tl.sectorPos.x : -halfSize,
                             (secY == tl.pos.y) ? tl.sectorPos.y : -halfSize);
            const vec2 upper((secX == br.pos.x) ? br.sectorPos.x : halfSize,
                             (secY == br.pos.y) ? br.sectorPos.y : halfSize);
            const con::AABB aabb{.lower = lower - vec2(margin, margin),
                                 .upper = upper + vec2(margin, margin)};
            sendOpoolChanges<opool::Projectile>(
                clientInfo,
                sector,
                sector->projectilePool,
                frametime,
                prot::cmd::SEND_DATA_PROJ,
                6 + 16,
                [&aabb](auto& ser, const auto& proj, auto handle)
                { writeProjectile(aabb, ser, proj, handle); });
            sendOpoolChanges<opool::Drone>(
                clientInfo,
                sector,
                sector->dronePool,
                frametime,
                prot::cmd::SEND_DATA_DRONE,
                6 + 17,
                [&aabb](auto& ser, const auto& drone, auto handle)
                { writeDrone(aabb, ser, drone, handle); });
        }
    }

    clientUpdBeams(clientInfo, frametime, false);
}

void Engine::clientUpdBeams(def::ClientInfo* clientInfo,
                            long frametime,
                            bool snapshot)
{
    constexpr float margin = 100.0f;
    const auto& tl = clientInfo->clientViewRect.tl;
    const auto& br = clientInfo->clientViewRect.br;
    // Beams are also audible outside of the visible area and in neighbour
    // sectors, same distance as for the related events
    const auto& ws = world.getWorldShape();
    const float radius =
        std::max(margin, eventDispatcher.config.turretFireRadius);
    const int64_t n = (int64_t)std::ceil(radius / ws.sectorSize);
    const uint32_t firstX = std::max<int64_t>(0, (int64_t)tl.pos.x - n);
    const uint32_t firstY = std::max<int64_t>(0, (int64_t)tl.pos.y - n);
    const uint32_t lastX =
        std::min<int64_t>((int64_t)ws.numSectorX - 1, (int64_t)br.pos.x + n);
    const uint32_t lastY =
        std::min<int64_t>((int64_t)ws.numSectorY - 1, (int64_t)br.pos.y + n);
    const uint32_t tlSector = world.sectorCoordsToId(tl.pos);
    const uint32_t brSector = world.sectorCoordsToId(br.pos);
    for (uint32_t secX = firstX; secX <= lastX; ++secX)
    {
        for (uint32_t secY = firstY; secY <= lastY; ++secY)
        {
            auto sector = world.getSectorByCoords(secX, secY);
            if (!sector)
            {
                continue;
            }
            const vec2 p1 = world.translateCoords(
                tl.sectorPos, tlSector, sector->getId());
            const vec2 p2 = world.translateCoords(
                br.sectorPos, brSector, sector->getId());
            const con::AABB aabb{
                .lower = glm::min(p1, p2) - vec2(radius, radius),
                .upper = glm::max(p1, p2) + vec2(radius, radius)};
            if (snapshot)
            {
                sendOpoolData<opool::Beam>(
                    clientInfo,
                    sector,
                    frametime,
                    prot::cmd::SEND_DATA_BEAM,
                    6 + 20,
                    [&aabb](auto& ser, const auto& beam, auto handle)
                    { writeBeam(aabb, ser, beam, handle); });
                continue;
            }
            sendOpoolChanges<opool::Beam>(
                clientInfo,
                sector,
                sector->beamPool,
                frametime,
                prot::cmd::SEND_DATA_BEAM,
                6 + 20,
                [&aabb](auto& ser, const auto& beam, auto handle)
                { writeBeam(aabb, ser, beam, handle); });
        }
    }
}

void Engine::clientUpdRealtimeAddObjectdata(prot::MsgComposer& mc,
                                            entt::registry* reg,
                                            world::Sector* sector,
                                            long frametime,
                                            entt::entity entity,
                                            ecs::EntityId entityId,
                                            bool isAttachment)
{
    ecs::Transform* transform = nullptr;
    if (!isAttachment)
    {
        transform = &reg->get<ecs::Transform>(entity);
    }
    auto turret = reg->try_get<ecs::Turret>(entity);
    auto thrust = reg->try_get<ecs::PhyThrust>(entity);
    namespace Rtf = prot::cmd::Rtf;
    const Rtf::Flags flags = (transform ? Rtf::HasTransform : Rtf::None)
                             | (thrust ? Rtf::HasThrust : Rtf::None)
                             | (turret ? Rtf::HasTurret : Rtf::None);
    if (flags == Rtf::None)
    {
        return;
    }
    const size_t entDataLen = sizeof(ecs::EntityId) + sizeof(Rtf::Flags)
                              + (transform ? sizeof(ecs::Transform) : 0)
                              + (thrust ? sizeof(vec2) : 0)
                              + (turret ? sizeof(float) : 0);
    if (mc.ser->adapter().currentWritePos()
        >= prot::kMaxSerializedChunkBytes - entDataLen)
    {
        mc.execute(sendQueue);
        mc.resetData();
        mc.startCommand(prot::cmd::UPD_ECS_REALTIME, 0);
        mc.ser->value4b(sector->getId());
        mc.ser->value8b(frametime);
    }

    mc.ser->object(entityId);
    mc.ser->value2b(flags);
    if (transform)
    {
        mc.ser->object(*transform);
    }
    if (thrust)
    {
        mc.ser->object(thrust->thrustApplied);
    }
    if (turret)
    {
        mc.ser->value4b(turret->currentAngle);
    }
}

void Engine::clientUpdRealtime(def::ClientInfo* clientInfo, long frametime)
{
    const auto& tl = clientInfo->clientViewRect.tl;
    const auto& br = clientInfo->clientViewRect.br;
    const float halfSize = world.getWorldShape().sectorSize / 2.0f;

    bool activeEntitySent = false;

    for (uint32_t secX = tl.pos.x; secX <= br.pos.x; ++secX)
    {
        for (uint32_t secY = tl.pos.y; secY <= br.pos.y; ++secY)
        {
            auto sector = world.getSectorByCoords(secX, secY);
            if (sector)
            {
                const vec2 lower(
                    (secX == tl.pos.x) ? tl.sectorPos.x - 100.0f : -halfSize,
                    (secY == tl.pos.y) ? tl.sectorPos.y - 100.0f : -halfSize);
                const vec2 upper(
                    (secX == br.pos.x) ? br.sectorPos.x + 100.0f : halfSize,
                    (secY == br.pos.y) ? br.sectorPos.y + 100.0f : halfSize);
                const con::AABB aabb{.lower = lower, .upper = upper};
                const auto& udpEnd = clientInfo->connectData.udpEndpoint;

                sendOpoolData<opool::Projectile>(
                    clientInfo,
                    sector,
                    frametime,
                    prot::cmd::SEND_DATA_PROJ,
                    6 + 16,
                    [aabb](auto& ser, const auto& proj, auto handle)
                    { writeProjectile(aabb, ser, proj, handle); });
                sendOpoolData<opool::Drone>(
                    clientInfo,
                    sector,
                    frametime,
                    prot::cmd::SEND_DATA_DRONE,
                    6 + 17,
                    [aabb](auto& ser, const auto& drone, auto handle)
                    { writeDrone(aabb, ser, drone, handle); });

                prot::MsgComposer mcItem(net::SendType::UDP, udpEnd);
                prot::MsgComposer mcEcs(net::SendType::UDP, udpEnd);
                mcItem.startCommand(prot::cmd::SEND_DATA_ITEM,
                                    CMD_FLAG_SNAPSHOT);
                mcItem.ser->value4b(sector->getId());
                mcItem.ser->value8b(frametime);
                // send ecs begin
                mcEcs.startCommand(prot::cmd::UPD_ECS_REALTIME, 0);
                mcEcs.ser->value4b(sector->getId());
                mcEcs.ser->value8b(frametime);
                auto reg = sector->getRegistry()->getRegistry();

                // check if active entity will be sent
                if (!activeEntitySent)
                {
                    auto slot =
                        registryMapping.getEntity(clientInfo->activeEntity);
                    if (slot && slot->sectorId == sector->getId())
                    {
                        auto broadphase =
                            reg->try_get<ecs::Broadphase>(slot->entity);
                        if (broadphase)
                        {
                            if (aabb.overlaps(broadphase->fatAABB))
                            {
                                activeEntitySent = true;
                            }
                        }
                    }
                }

                sector->queryBroadphase(
                    aabb,
                    [this, &mcItem, &mcEcs, sector, reg, frametime, clientInfo](
                        const world::BpUserData& data)
                    {
                        if (data.type == world::BpUserType::Item)
                        {
                            auto handle = data.data.itemHandle;
                            auto* item = sector->itemPool.getObject(handle);
                            if (!item)
                            {
                                return;
                            }
                            mcItem.ser->object(handle.toGenericHandle());
                            mcItem.ser->object(item->transform);
                            mcItem.ser->object(item->item.toGenericHandle());
                            mcItem.ser->value4b(item->quantity);
                            // time + items
                            if (mcItem.ser->adapter().currentWritePos() + 20
                                > prot::kMaxSerializedChunkBytes)
                            {
                                mcItem.execute(sendQueue);
                                mcItem.resetData();
                                mcItem.startCommand(prot::cmd::SEND_DATA_ITEM,
                                                    CMD_FLAG_SNAPSHOT);
                                mcItem.ser->value4b(sector->getId());
                                mcItem.ser->value8b(frametime);
                            }
                        }
                        else if (data.type == world::BpUserType::Ecs)
                        {
                            // time + required components e.g. transform,
                            // thrust
                            auto entity = data.data.ent;
                            auto entityId = reg->get<ecs::EntityId>(entity);
                            clientUpdRealtimeAddObjectdata(mcEcs,
                                                           reg,
                                                           sector,
                                                           frametime,
                                                           entity,
                                                           entityId);
                            // Get sub entities like turrets or station
                            // parts
                            auto hull = reg->try_get<ecs::Hull>(entity);
                            if (hull)
                            {
                                for (auto& mod : hull->modules)
                                {
                                    auto entId = mod.entityId;
                                    auto slot =
                                        registryMapping.getEntity(entId);
                                    if (slot
                                        && slot->sectorId == sector->getId())
                                    {
                                        clientUpdRealtimeAddObjectdata(
                                            mcEcs,
                                            reg,
                                            sector,
                                            frametime,
                                            slot->entity,
                                            entId,
                                            true);
                                    }
                                }
                            }
                        }
                    });

                if (!activeEntitySent && secX == br.pos.x && secY == br.pos.y)
                {
                    auto slot =
                        registryMapping.getEntity(clientInfo->activeEntity);
                    if (slot)
                    {
                        auto actSector = world.getSector(slot->sectorId);
                        if (actSector)
                        {
                            mcEcs.finishCommand();
                            mcEcs.startCommand(prot::cmd::UPD_ECS_REALTIME, 0);
                            mcEcs.ser->value4b(actSector->getId());
                            mcEcs.ser->value8b(frametime);
                            clientUpdRealtimeAddObjectdata(
                                mcEcs,
                                actSector->getRegistry()->getRegistry(),
                                actSector,
                                frametime,
                                slot->entity,
                                clientInfo->activeEntity);
                        }
                    }
                }

                // Flush unfinished packets
                // Also without items, so the client knows that there are none
                mcItem.execute(sendQueue);
                if (mcEcs.ser->adapter().currentWritePos()
                    > prot::MsgComposer::HeaderSize + 12)
                {
                    mcEcs.execute(sendQueue);
                }
            }
        }
    }
}

void Engine::clientUpdAudibleShips(def::ClientInfo* clientInfo, long frametime)
{
    const auto& tl = clientInfo->clientViewRect.tl;
    const auto& br = clientInfo->clientViewRect.br;
    const auto& ws = world.getWorldShape();
    // clientUpdRealtime() has already sent the ships in this area
    constexpr float margin = 100.0f;
    const float radius = eventDispatcher.config.thrusterRadius;
    if (radius <= margin)
    {
        return;
    }
    const int64_t n = (int64_t)std::ceil(radius / ws.sectorSize);
    const uint32_t firstX = std::max<int64_t>(0, (int64_t)tl.pos.x - n);
    const uint32_t firstY = std::max<int64_t>(0, (int64_t)tl.pos.y - n);
    const uint32_t lastX =
        std::min<int64_t>((int64_t)ws.numSectorX - 1, (int64_t)br.pos.x + n);
    const uint32_t lastY =
        std::min<int64_t>((int64_t)ws.numSectorY - 1, (int64_t)br.pos.y + n);
    const uint32_t tlSector = world.sectorCoordsToId(tl.pos);
    const uint32_t brSector = world.sectorCoordsToId(br.pos);
    for (uint32_t secX = firstX; secX <= lastX; ++secX)
    {
        for (uint32_t secY = firstY; secY <= lastY; ++secY)
        {
            auto* sector = world.getSectorByCoords(secX, secY);
            if (!sector)
            {
                continue;
            }
            const vec2 p1 = world.translateCoords(
                tl.sectorPos, tlSector, sector->getId());
            const vec2 p2 = world.translateCoords(
                br.sectorPos, brSector, sector->getId());
            const vec2 lower = glm::min(p1, p2);
            const vec2 upper = glm::max(p1, p2);
            const con::AABB sent{.lower = lower - margin,
                                 .upper = upper + margin};
            const bool sectorSent = secX >= tl.pos.x && secX <= br.pos.x
                                    && secY >= tl.pos.y && secY <= br.pos.y;
            auto* reg = sector->getRegistry()->getRegistry();

            prot::MsgComposer mc(net::SendType::UDP,
                                 clientInfo->connectData.udpEndpoint);
            mc.startCommand(prot::cmd::UPD_ECS_REALTIME, 0);
            mc.ser->value4b(sector->getId());
            mc.ser->value8b(frametime);
            sector->queryBroadphase(
                {.lower = lower - radius, .upper = upper + radius},
                [&](const world::BpUserData& data)
                {
                    if (data.type != world::BpUserType::Ecs)
                    {
                        return;
                    }
                    const auto entity = data.data.ent;
                    const auto* thrust = reg->try_get<ecs::PhyThrust>(entity);
                    if (!thrust || thrust->thrustApplied == vec2(0.0f))
                    {
                        return;
                    }
                    const auto* bp = reg->try_get<ecs::Broadphase>(entity);
                    if (sectorSent && bp && sent.overlaps(bp->fatAABB))
                    {
                        return;
                    }
                    clientUpdRealtimeAddObjectdata(
                        mc,
                        reg,
                        sector,
                        frametime,
                        entity,
                        reg->get<ecs::EntityId>(entity));
                });
            if (mc.ser->adapter().currentWritePos()
                > prot::MsgComposer::HeaderSize + 12)
            {
                mc.execute(sendQueue);
            }
        }
    }
}

void Engine::clientUpdMapAddObjectdata(prot::MsgComposer& mc,
                                       entt::registry* reg,
                                       world::Sector* sector,
                                       long frametime,
                                       entt::entity entity,
                                       ecs::EntityId entityId)
{
    auto& transform = reg->get<ecs::Transform>(entity);
    const size_t entDataLen = sizeof(ecs::EntityId) + sizeof(ecs::Transform);
    if (mc.ser->adapter().currentWritePos()
        >= prot::kMaxSerializedChunkBytes - entDataLen)
    {
        mc.execute(sendQueue);
        mc.resetData();
        mc.startCommand(prot::cmd::UPD_ECS_MAP, 0);
        mc.ser->value4b(sector->getId());
        mc.ser->value8b(frametime);
    }
    mc.ser->object(entityId);
    mc.ser->object(transform);
}

void Engine::clientUpdGeneral(def::ClientInfo* clientInfo, long frametime)
{
    prot::MsgComposer mc(net::SendType::UDP,
                         clientInfo->connectData.udpEndpoint);
    mc.startCommand(prot::cmd::UPD_GEN_INFO, 0);
    uint16_t actCnt = playerSectors.size();
    mc.ser->value2b(actCnt);
    for (auto sec : playerSectors)
    {
        mc.ser->value4b(sec);
    }
    mc.execute(sendQueue);
}

void Engine::clientUpdTaskPaths(def::ClientInfo* clientInfo, long frametime)
{
    const auto findPos =
        [this](const ecs::EntityId& id) -> std::optional<def::SectorCoords>
    {
        const auto slot = registryMapping.getEntity(id);
        auto* sector = slot ? world.getSector(slot->sectorId) : nullptr;
        const auto* tr =
            sector
                ? sector->getRegistry()->getRegistry()->try_get<ecs::Transform>(
                      slot->entity)
                : nullptr;
        if (!tr)
        {
            return std::nullopt;
        }
        return def::SectorCoords{.pos = sector->getCoords(),
                                 .sectorPos = tr->pos};
    };

    prot::MsgComposer mc(net::SendType::UDP,
                         clientInfo->connectData.udpEndpoint);
    for (const auto& ship : clientInfo->taskPathShips)
    {
        const auto pos = findPos(ship);
        if (!pos)
        {
            continue;
        }
        taskpath::Path path{.ship = ship, .pos = *pos};
        const auto slot = registryMapping.getEntity(ship);
        auto* sector = world.getSector(slot->sectorId);
        const auto* ai = sector->getRegistry()->getRegistry()->try_get<ecs::Ai>(
            slot->entity);
        const auto* stack = ai && ai->active
                                ? sector->getTaskSystem().getTaskStack(
                                      ai::TaskStackHandle(ai->stackHandle))
                                : nullptr;
        if (stack)
        {
            path.nodes = ai::collectTaskNodes(*stack, pos->pos);
            std::erase_if(path.nodes,
                          [&findPos](taskpath::Node& node)
                          {
                              if (node.target == ecs::EntityId::Invalid())
                              {
                                  return false;
                              }
                              const auto target = findPos(node.target);
                              node.pos = target.value_or(node.pos);
                              return !target;  // does not exist anymore
                          });
        }
        // Also without nodes, this removes the old ones from the map
        if (mc.hasData()
            && mc.ser->adapter().currentWritePos() + taskpath::kMaxPathSize
                   > prot::kMaxSerializedChunkBytes)
        {
            mc.execute(sendQueue);
            mc.resetData();
        }
        if (!mc.hasData())
        {
            mc.startCommand(prot::cmd::UPD_TASK_PATHS, 0);
            mc.ser->value8b(frametime);
        }
        taskpath::writePath(*mc.ser, path);
    }
    if (mc.hasData())
    {
        mc.execute(sendQueue);
    }
}

void Engine::clientUpdShipDetails(def::ClientInfo* clientInfo)
{
    const ecs::EntityId shipId = clientInfo->shipDetailsShip;
    const auto slot = registryMapping.getEntity(shipId);
    auto* sector = slot ? world.getSector(slot->sectorId) : nullptr;
    if (!sector)
    {
        return;
    }
    const auto& reg = *sector->getRegistry()->getRegistry();
    shipdetails::Details details{.ship = shipId};
    if (const auto* faction = factions.getItem(
            dipl::FactionHandle(ecs::getFaction(reg, slot->entity))))
    {
        details.faction = faction->getInfo().name;
    }
    const auto* ai = reg.try_get<ecs::Ai>(slot->entity);
    const auto* stack = ai ? sector->getTaskSystem().getTaskStack(
                                 ai::TaskStackHandle(ai->stackHandle))
                           : nullptr;
    if (stack)
    {
        const auto& coords = sector->getCoords();
        details.autopilot = ai->active;
        details.defaultTask = ai::describeTask(stack->getDefaultTask(), coords);
        details.defaultSettings = ai::describeSettings(stack->getDefaultTask());
        const auto& tasks = stack->getTasks();
        for (auto it = tasks.rbegin(); it != tasks.rend(); ++it)
        {
            details.tasks.push_back(ai::describeTask(*it, coords));
        }
    }
    if (const auto* combat = reg.try_get<ecs::Combat>(slot->entity))
    {
        details.defaultSettings.tactics = combat->tactics;
        details.combat = *combat;
    }
    if (const auto* groups = reg.try_get<ecs::TurretGroups>(slot->entity))
    {
        details.groups = groups->groups;
        for (const auto& turret : groups->slots)
        {
            details.turretGroups.push_back(turret.group);
        }
    }
    if (const auto* filter = reg.try_get<ecs::CollectFilter>(slot->entity))
    {
        details.collectFilter = *filter;
    }
    prot::MsgComposer mc(net::SendType::UDP,
                         clientInfo->connectData.udpEndpoint);
    mc.startCommand(prot::cmd::UPD_SHIP_DETAILS, 0);
    shipdetails::write(*mc.ser, details);
    mc.execute(sendQueue);
}

void Engine::clientUpdMap(def::ClientInfo* clientInfo, long frametime)
{
    const auto& tl = clientInfo->clientViewRect.tl;
    const auto& br = clientInfo->clientViewRect.br;
    const float halfSize = world.getWorldShape().sectorSize / 2.0f;

    for (uint32_t secX = tl.pos.x; secX <= br.pos.x; ++secX)
    {
        for (uint32_t secY = tl.pos.y; secY <= br.pos.y; ++secY)
        {
            auto sector = world.getSectorByCoords(secX, secY);
            if (sector)
            {
                const vec2 lower(
                    (secX == tl.pos.x) ? tl.sectorPos.x - 100.0f : -halfSize,
                    (secY == tl.pos.y) ? tl.sectorPos.y - 100.0f : -halfSize);
                const vec2 upper(
                    (secX == br.pos.x) ? br.sectorPos.x + 100.0f : halfSize,
                    (secY == br.pos.y) ? br.sectorPos.y + 100.0f : halfSize);
                const con::AABB aabb{.lower = lower, .upper = upper};
                const auto& udpEnd = clientInfo->connectData.udpEndpoint;

                prot::MsgComposer mcEcs(net::SendType::UDP, udpEnd);
                mcEcs.startCommand(prot::cmd::UPD_ECS_MAP, 0);
                mcEcs.ser->value4b(sector->getId());
                mcEcs.ser->value8b(frametime);
                auto reg = sector->getRegistry()->getRegistry();

                sector->queryBroadphase(
                    aabb,
                    [this, &mcEcs, sector, reg, frametime, clientInfo](
                        const world::BpUserData& data)
                    {
                        if (data.type == world::BpUserType::Ecs)
                        {
                            // time + required components e.g. transform,
                            // thrust
                            auto entity = data.data.ent;
                            auto entityId = reg->get<ecs::EntityId>(entity);
                            clientUpdMapAddObjectdata(mcEcs,
                                                      reg,
                                                      sector,
                                                      frametime,
                                                      entity,
                                                      entityId);
                        }
                    });

                // Flush unfinished packets
                if (mcEcs.ser->adapter().currentWritePos()
                    > prot::MsgComposer::HeaderSize + 12)
                {
                    mcEcs.execute(sendQueue);
                }
            }
        }
    }
}

void Engine::handleTcpDisconnect(net::TcpConnection* conn,
                                 def::ClientInfoHandle disconnectedHandle)
{
    def::ClientInfoHandle handle = disconnectedHandle;
    if (conn)
    {
        if (!handle.isValid())
        {
            handle = *((def::ClientInfoHandle*)&conn->getClientInfoHandle());
        }
        conn->setClientInfoHandle(net::TcpClientInfoHandle{0, 0});
    }
    if (!handle.isValid())
        return;
    const uint32_t hv = handle.value();
    for (auto it = activeClientHandles.begin();
         it != activeClientHandles.end();)
    {
        if (it->value() == hv)
            it = activeClientHandles.erase(it);
        else
            ++it;
    }
    for (auto it = connectedClientHandles.begin();
         it != connectedClientHandles.end();)
    {
        if (it->value() == hv)
            it = connectedClientHandles.erase(it);
        else
            ++it;
    }
    if (def::ClientInfo* ci = clientLib.getItem(handle))
    {
        ci->clearWorkSequencer();
        ci->clearActiveSectors();
        ci->dbgOverlays = dbgdraw::NoOverlays;
        ci->taskPathShips.clear();
        ci->connectData.connection = nullptr;
    }
    LG_I("TCP client disconnected (handle value={})", hv);
}

void Engine::sendAllEnttComponents(def::ClientInfo* clientInfo,
                                   net::TcpConnection* conn)
{
    clientInfo->addWorkFunction(
        [this, clientInfo, conn]()
        {
            prot::MsgComposer mcomp(net::SendType::TCP, conn);
            mcomp.startCommand(prot::cmd::ALL_ENTT_COMPONENTS, CMD_FLAG_RESP);
            mcomp.execute(sendQueue);
            return false;
        });
    uint32_t count = 0;

    world.iterateSectors(
        [this, clientInfo, conn, &count](uint32_t sectorId,
                                         world::Sector* sector)
        {
            auto reg = sector->getRegistry()->getRegistry();
            reg->view<ecs::EntityId>().each(
                [this, &sector, clientInfo, conn, &count](auto entity,
                                                          auto& entityId)
                {
                    const ecs::EntityId entityCopy = entityId;
                    clientInfo->addWorkFunction(
                        [this, entityCopy, entity, conn, sector]()
                        {
                            sendAllComponents(sector, entityCopy, entity, conn);
                            return false;
                        });
                    ++count;
                    if (count % 50000 == 0)
                    {
                        clientInfo->addWorkFunction(
                            [this, clientInfo, conn]()
                            {
                                prot::MsgComposer mcomp(net::SendType::TCP,
                                                        conn);
                                mcomp.startCommand(prot::cmd::ACK_WORKSEQUENCER,
                                                   0);
                                mcomp.execute(sendQueue);
                                return true;
                            });
                    }
                });
        });
    clientInfo->addWorkFunction(
        [this, clientInfo, conn]()
        {
            prot::MsgComposer mcomp(net::SendType::TCP, conn);
            mcomp.startCommand(prot::cmd::TOTAL_NUM_ENTITIES, 0);
            uint32_t numEntt = 100;
            mcomp.ser->value4b(numEntt);
            mcomp.execute(sendQueue);
            return false;
        });
}

void Engine::broadcastEntityToClients(ecs::EntityId entityId)
{
    auto slot = registryMapping.getEntity(entityId);
    if (!slot)
    {
        return;
    }
    auto sector = world.getSector(slot->sectorId);
    if (!sector)
    {
        return;
    }
    auto reg = sector->getRegistry()->getRegistry();
    entt::entity ent = slot->entity;

    forActiveClients(
        [this, entityId, slot, &reg](def::ClientInfo* clientInfo)
        {
            // bool inActiveSector =
            //     clientInfo->getActiveSectors().count(slot->sectorId) > 0;
            sendAllComponents(entityId, clientInfo->connectData.connection);
        });
}

void Engine::broadcastEntityDestructionToClients(ecs::EntityId entityId)
{
    forActiveClients(
        [this, entityId](def::ClientInfo* clientInfo)
        {
            prot::MsgComposer mcomp(net::SendType::TCP,
                                    clientInfo->connectData.connection);
            mcomp.startCommand(prot::cmd::DESTROY_ENTITY, 0);
            mcomp.ser->object(entityId);
            mcomp.execute(sendQueue);
        });
}

void Engine::sendAllComponents(ecs::EntityId entityId, net::TcpConnection* conn)
{
    auto slot = registryMapping.getEntity(entityId);
    if (!slot)
    {
        return;
    }
    auto sector = world.getSector(slot->sectorId);
    if (!sector)
    {
        return;
    }
    sendAllComponents(sector, entityId, slot->entity, conn);
}

void Engine::sendAllComponents(world::Sector* sector,
                               ecs::EntityId entityId,
                               entt::entity entity,
                               net::TcpConnection* conn)
{
    // todo: prevent exceeding tcp packet size
    prot::MsgComposer mcomp(net::SendType::TCP, conn);
    mcomp.startCommand(prot::cmd::REQ_ALL_COMPONENTS, CMD_FLAG_RESP);
    mcomp.ser->object(entityId);
    auto reg = sector->getRegistry()->getRegistry();
    uint16_t numComponents = 0;
    for (auto& [hash, helper] : componentFactory.getComponentHelpers())
    {
        helper.serializeFromRegistry(*reg, entity, *mcomp.ser);
        numComponents++;
        if (mcomp.ser->adapter().currentWritePos()
            >= prot::kMaxSerializedChunkBytes - 100)
        {
            mcomp.execute(sendQueue);
            numComponents = 0;
            mcomp.resetData();
            mcomp.startCommand(prot::cmd::REQ_ALL_COMPONENTS, CMD_FLAG_RESP);
            mcomp.ser->object(entityId);
        }
    }
    if (numComponents > 0)
    {
        mcomp.execute(sendQueue);
    }
}

ecs::EntityId Engine::spawnShipHull(world::Sector* sector,
                                    gobj::HullHandle hullHandle)
{
    return sector->spawnObject(
        ptrHandle,
        [this, hullHandle](ecs::SpawnCallbackParams& params)
        { return objb::ShipHull::build(ptrHandle, params, hullHandle); });
}

ecs::EntityId Engine::spawnModule(world::Sector* sector,
                                  ecs::EntityId parent,
                                  gobj::ModuleHandle modHandle,
                                  uint32_t slotIdx)
{
    return sector->spawnObject(
        ptrHandle,
        [this, parent, modHandle, slotIdx](ecs::SpawnCallbackParams& params)
        {
            return objb::module::Module::build(
                ptrHandle, params, parent, modHandle, slotIdx);
        });
}

ecs::EntityId Engine::spawnAsteroid(world::Sector* sector,
                                    gobj::AsteroidHandle asteroidHandle)
{
    return sector->spawnObject(
        ptrHandle,
        [this, asteroidHandle](ecs::SpawnCallbackParams& params)
        {
            return objb::Asteroid::build(
                ptrHandle, params, asteroidHandle, 0.0f);
        });
}

// void Engine::populateMenuWorld()
// {
//     int ships = CFG_INT(saveConfig, 10.0f, "populate", "ships");
//     int asteroids = CFG_INT(saveConfig, 10.0f, "populate", "asteroids");
//     bool first = true;

//     auto menuClient = registerClient(
//         def::ClientInfo("Based Menu Chad",
//                         net::ConnectDataMenu,
//                         def::Dbg::enConsole | def::Dbg::enDebugDraw));

//     auto randPos = [this]()
//     {
//         return vec2{randWorldGen.float_range(-world.getHalfSectorSize() *
//         0.8f,
//                                              world.getHalfSectorSize() *
//                                              0.8f),
//                     randWorldGen.float_range(-world.getHalfSectorSize() *
//                     0.8f,
//                                              world.getHalfSectorSize() *
//                                              0.8f)};
//     };

//     for (int i = 0; i < ships; ++i)
//     {
//         vec2 pos = randPos();
//         float rot = randWorldGen.float_range(0, 2.0f * M_PIf);
//         auto sector = world.getSector(0);
//         auto ent = objb::ShipRecipe::spawn(
//             modManager.getShipRecipeLib().randomHandle(randWorldGen),
//             {.ptrHandle = ptrHandle, .sector = sector, .pos = pos, .rot =
//             rot});

//         if (first)
//         {
//             first = false;
//             auto clientInfo = clientLib.getItem(menuClient);
//             clientInfo->activeEntity = ent;
//         }
//     }

//     for (int i = 0; i < asteroids; ++i)
//     {
//         vec2 pos = randPos();
//         float rot = randWorldGen.float_range(-0.5f, 0.5f);
//         auto sector = world.getSector(0);

//         objb::AsteroidRecipe rec(
//             modManager.getAsteroidLib().randomHandle(randWorldGen));
//         rec.spawn({.ptrHandle = ptrHandle,
//                    .sector = sector,
//                    .pos = pos,
//                    .naturalRot = rot});
//     }
// }

void Engine::markPlayerSectors()
{
    playerSectors.clear();
    for (auto& clientHandle : activeClientHandles)
    {
        def::ClientInfo* clientInfo = clientLib.getItem(clientHandle);
        if (clientInfo)
        {
            clientInfo->clearActiveSectors();
            auto slot = registryMapping.getEntity(clientInfo->activeEntity);
            if (!slot && world.getSector(clientInfo->currentSector))
            {
                // The ship was destroyed, the player still sees its last sector
                clientInfo->addActiveSector(clientInfo->currentSector);
            }
            if (slot)
            {
                const float sectorSize = world.getWorldShape().sectorSize;
                auto sector = world.getSector(slot->sectorId);
                if (!sector)
                {
                    continue;
                }
                auto reg = sector->getRegistry()->getRegistry();
                ecs::SectorId* sectorId =
                    reg->try_get<ecs::SectorId>(slot->entity);
                ecs::Transform* transform =
                    reg->try_get<ecs::Transform>(slot->entity);
                if (sectorId && transform)
                {
                    clientInfo->currentSector = sectorId->id;
                    clientInfo->addActiveSector(sectorId->id);
                    // todo: what threshold for neighboring sectors?
                    def::SectorPos neighbor;
                    const bool north = transform->pos.y < -sectorSize / 2 * 0.7;
                    const bool south = transform->pos.y > sectorSize / 2 * 0.7;
                    const bool west = transform->pos.x < -sectorSize / 2 * 0.7;
                    const bool east = transform->pos.x > sectorSize / 2 * 0.7;
                    if (west
                        && world.getNeighboringSectorPos(
                            sectorId->id, def::Direction::W, neighbor))
                    {
                        clientInfo->addActiveSector(
                            world.sectorCoordsToId(neighbor.x, neighbor.y));
                        if (north
                            && world.getNeighboringSectorPos(
                                sectorId->id, def::Direction::NW, neighbor))
                        {
                            clientInfo->addActiveSector(
                                world.sectorCoordsToId(neighbor.x, neighbor.y));
                        }
                        else if (south
                                 && world.getNeighboringSectorPos(
                                     sectorId->id,
                                     def::Direction::SW,
                                     neighbor))
                        {
                            clientInfo->addActiveSector(
                                world.sectorCoordsToId(neighbor.x, neighbor.y));
                        }
                    }
                    else if (east
                             && world.getNeighboringSectorPos(
                                 sectorId->id, def::Direction::E, neighbor))
                    {
                        clientInfo->addActiveSector(
                            world.sectorCoordsToId(neighbor.x, neighbor.y));
                        if (north
                            && world.getNeighboringSectorPos(
                                sectorId->id, def::Direction::NE, neighbor))
                        {
                            clientInfo->addActiveSector(
                                world.sectorCoordsToId(neighbor.x, neighbor.y));
                        }
                        else if (south
                                 && world.getNeighboringSectorPos(
                                     sectorId->id,
                                     def::Direction::SE,
                                     neighbor))
                        {
                            clientInfo->addActiveSector(
                                world.sectorCoordsToId(neighbor.x, neighbor.y));
                        }
                    }
                    if (north
                        && world.getNeighboringSectorPos(
                            sectorId->id, def::Direction::N, neighbor))
                    {
                        clientInfo->addActiveSector(
                            world.sectorCoordsToId(neighbor.x, neighbor.y));
                    }
                    else if (south
                             && world.getNeighboringSectorPos(
                                 sectorId->id, def::Direction::S, neighbor))
                    {
                        clientInfo->addActiveSector(
                            world.sectorCoordsToId(neighbor.x, neighbor.y));
                    }
                }
            }
        }
        playerSectors.insert(clientInfo->getActiveSectors().begin(),
                             clientInfo->getActiveSectors().end());
    }
    world.markPlayerSectors(playerSectors);
}


void Engine::addShipTask(ecs::EntityId entityId,
                         const ai::taskdata::TaskData& task,
                         bool queue)
{
    const auto slot = registryMapping.getEntity(entityId);
    auto* sector = slot ? world.getSector(slot->sectorId) : nullptr;
    if (!sector)
    {
        LG_W("Could not find entity {} or its sector", entityId);
        return;
    }
    // todo: check if allowed
    auto* ai =
        sector->getRegistry()->getRegistry()->try_get<ecs::Ai>(slot->entity);
    if (!ai)
    {
        return;
    }
    const ai::TaskStackHandle stackHandle(ai->stackHandle);
    if (queue)
    {
        sector->getTaskSystem().addTaskLast(stackHandle, task);
    }
    else
    {
        sector->getTaskSystem().addTaskReplaceAll(stackHandle, task);
    }
    startAutopilot(entityId, *ai);
}

void Engine::startAutopilot(ecs::EntityId entityId, ecs::Ai& ai)
{
    // The command ends the manual control, until the player steers again
    ai.active = true;
    for (const auto& handle : connectedClientHandles)
    {
        auto* client = clientLib.getItem(handle);
        if (!client)
        {
            continue;
        }
        client->lastClientUpdTaskPaths = 0;  // shows the new task at once
        client->lastClientUpdShipDetails = 0;
        if (client->activeEntity == entityId)
        {
            client->thirdPersonControl.release(++client->controlReleaseId);
            // The client would send its last control again
            prot::MsgComposer mcomp(net::SendType::TCP,
                                    client->connectData.connection);
            mcomp.startCommand(prot::cmd::CONTROL_RELEASED, 0);
            mcomp.ser->value1b(client->controlReleaseId);
            mcomp.execute(sendQueue);
            // Stops the weapons
            handleThirdPersonControl(client, client->connectData.connection);
        }
    }
    ai.nextRunFrame = ptrHandle->frameCnt + 1;
}

world::Sector* Engine::findCommandedShip(const def::ClientInfo* clientInfo,
                                         ecs::EntityId shipId,
                                         entt::entity& ship)
{
    const auto slot = registryMapping.getEntity(shipId);
    auto* sector = slot ? world.getSector(slot->sectorId) : nullptr;
    if (!sector || !clientInfo)
    {
        return nullptr;
    }
    ship = slot->entity;
    const auto faction =
        ecs::getFaction(*sector->getRegistry()->getRegistry(), ship);
    if (faction == GenericHandle::Invalid() || faction != clientInfo->hFaction)
    {
        LG_W("Client {} is not allowed to command ship {}",
             clientInfo->name,
             shipId);
        return nullptr;
    }
    return sector;
}

void Engine::ejectCargo(const def::ClientInfo* clientInfo,
                        ecs::EntityId shipId,
                        gobj::ItemHandle itemHandle,
                        uint32_t quantity)
{
    entt::entity ship = entt::null;
    auto* sector = findCommandedShip(clientInfo, shipId, ship);
    const auto* item = modManager.getItemLib().getItem(itemHandle);
    if (!sector || !item)
    {
        return;
    }
    auto* reg = sector->getRegistry()->getRegistry();
    auto* storage = reg->try_get<ecs::Storage>(ship);
    const auto* transform = reg->try_get<ecs::Transform>(ship);
    const auto* hull = reg->try_get<ecs::Hull>(ship);
    const auto* hullData = hull ? modManager.getHullLib().getItem(
                                      gobj::HullHandle(hull->hullHandle))
                                : nullptr;
    if (!storage || !transform || !hullData)
    {
        return;
    }
    const uint32_t removed = storage->removeItem(itemHandle, *item, quantity);
    if (removed == 0)
    {
        return;
    }
    constexpr float kMargin = 5.0f;  // to the hull [m]
    const vec2 dir = smath::rotateVec2(vec2(0.0f, -1.0f), transform->rot);
    const auto* body = reg->try_get<ecs::PhysicsBody>(ship);
    opool::ItemClaim claim;
    claim.block(ptrHandle->simTime, ptrHandle->ejectReservation);
    sector->spawnOpool<opool::Item>(
        ptrHandle,
        opool::Item{
            .transform = {transform->pos
                              + dir * (0.5f * hullData->size.y + kMargin),
                          transform->rot},
            .item = itemHandle,
            .quantity = removed,
            .vel =
                (body ? body->vel : vec2(0.0f)) + dir * ptrHandle->ejectSpeed,
            .collExcept = shipId,
            .lifetimeMax = ptrHandle->itemLifetime,
            .claim = claim,
            .driftSpd = ptrHandle->ejectSpeed});
}

void Engine::setShipDefaultTask(const def::ClientInfo* clientInfo,
                                ecs::EntityId shipId,
                                const shipdetails::TaskSettings& settings)
{
    entt::entity ship = entt::null;
    auto* sector = settings.isValid()
                       ? findCommandedShip(clientInfo, shipId, ship)
                       : nullptr;
    if (!sector)
    {
        return;
    }
    auto* reg = sector->getRegistry()->getRegistry();
    auto* ai = reg->try_get<ecs::Ai>(ship);
    auto* stack = ai ? sector->getTaskSystem().getTaskStack(
                           ai::TaskStackHandle(ai->stackHandle))
                     : nullptr;
    // The default task of subordinates belongs to their superior
    const auto* transform = reg->try_get<ecs::Transform>(ship);
    if (!stack || !transform || reg->all_of<ecs::Superior>(ship))
    {
        return;
    }
    const auto task = ai::makeDefaultTask(
        settings,
        {.pos = sector->getCoords(), .sectorPos = transform->pos},
        stack->getDefaultTask());
    if (!task)
    {
        return;
    }
    if (shipdetails::TaskSettings::hasTactics(settings.kind))
    {
        reg->get_or_emplace<ecs::Combat>(ship).tactics = settings.tactics;
    }
    stack->replaceDefaultTask(*task);
    // Idle would not stop the ship
    if (auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(ship);
        moveCtrl && stack->getTasks().empty())
    {
        moveCtrl->stop();
    }
    startAutopilot(shipId, *ai);
}

void Engine::updateShipInfos()
{
    for (const auto& handle : connectedClientHandles)
    {
        if (auto* client = clientLib.getItem(handle))
        {
            client->lastClientUpdTaskPaths = 0;
            client->lastClientUpdShipDetails = 0;
        }
    }
}

void Engine::setPlayerTurrets(ecs::EntityId shipId)
{
    const auto slot = registryMapping.getEntity(shipId);
    if (auto* sector = slot ? world.getSector(slot->sectorId) : nullptr)
    {
        // Turrets with another behaviour still act on their own
        ai::turretgroups::setAutoMode(ptrHandle,
                                      sector,
                                      slot->entity,
                                      ai::taskdata::Turret::Mode::Player);
    }
}

void Engine::handleThirdPersonControl(def::ClientInfo* clientInfo,
                                      net::TcpConnection* conn)
{
    def::ThirdPersonControl& tpc = clientInfo->thirdPersonControl;
    ecs::EntityId entityId = clientInfo->activeEntity;
    if (entityId == ecs::EntityId::Invalid())
    {
        return;  // the ship was destroyed
    }
    auto slot = registryMapping.getEntity(entityId);
    if (!slot)
    {
        LG_W("Entity not found for client {}", clientInfo->name);
        return;
    }
    auto sector = world.getSector(slot->sectorId);
    if (!sector)
    {
        LG_W("Entities Sector could not be found for client {}",
             clientInfo->name);
        return;
    }
    auto* reg = sector->getRegistry()->getRegistry();
    auto* ai = reg->try_get<ecs::Ai>(slot->entity);
    bool shutdownAi = tpc.flags
                      & (def::ThirdPersonControl::FLG_DRIVE_MANUAL
                         | def::ThirdPersonControl::FLG_TURN_MANUAL
                         | def::ThirdPersonControl::FLG_FIRE_WEAPONS);
    if (ai && shutdownAi)
    {
        ai->active = false;
    }

    auto* hull = reg->try_get<ecs::Hull>(slot->entity);
    if (hull)
    {
        for (const auto& module : hull->modules)
        {
            if (module.slotType == gobj::ModuleType::Turret)
            {
                auto turrSlot = registryMapping.getEntity(module.entityId);
                if (!turrSlot || turrSlot->sectorId != sector->getId())
                {
                    LG_W("Could not find turret for third person control");
                    continue;
                }
                auto* turret = reg->try_get<ecs::Turret>(turrSlot->entity);
                if (turret && turret->aimMode == ecs::Turret::AimMode::Player)
                {
                    turret->fireMode = ecs::Turret::FireMode::Manual;
                    turret->isFiring =
                        tpc.flags & def::ThirdPersonControl::FLG_FIRE_WEAPONS;
                    auto& aimData =
                        std::get<ecs::Turret::PointData>(turret->aimData);
                    aimData.pos = tpc.ptrPos;
                }
            }
        }
    }
}

void Engine::loadCollisionMatrix()
{
    config.iterateThroughChildren(
        {"engine", "physics", "collision-layer-mat"},
        [this](const cfg::ConfigNode& node)
        {
            const string& pair = node.getName();
            size_t delim = pair.find('-');
            std::string first, second;
            if (delim != std::string::npos)
            {
                first = pair.substr(0, delim);
                second = pair.substr(delim + 1);
                std::vector<string> path = {"enabled"};
                bool enabled = static_cast<bool>(
                    std::get<float>(node.get(path, cfg::nodeVal_t(1.0f))));
                collisionLayerMat.setInteraction(
                    magic_enum::enum_cast<ecs::CollisionLayer>(first).value(),
                    magic_enum::enum_cast<ecs::CollisionLayer>(second).value(),
                    ecs::CollisionLayerMat::Interaction{.enabled = enabled});
            }
        });
}

void Engine::forActiveClients(
    std::function<void(def::ClientInfo* clientInfo)> callback)
{
    for (auto& clientHandle : activeClientHandles)
    {
        def::ClientInfo* clientInfo = clientLib.getItem(clientHandle);
        callback(clientInfo);
    }
}

}  // namespace sphys

// template class con::ItemLib<net::ClientInfo>;
