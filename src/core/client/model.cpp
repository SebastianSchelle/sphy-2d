#include "aabb-tree.hpp"
#include "audio-engine.hpp"
#include "client-pool-obj.hpp"
#include "comp-phy.hpp"
#include "config-manager.hpp"
#include "lib-modules.hpp"
#include "lib-projectile.hpp"
#include "lib-textures.hpp"
#include "logging.hpp"
#include "net-shared.hpp"
#include "object-info.hpp"
#include "ptr-handle.hpp"
#include "render-engine.hpp"
#include "sector.hpp"
#include "std-inc.hpp"
#include <cmath>
#include <comp-gfx.hpp>
#include <comp-ident.hpp>
#include <comp-struct.hpp>
#include <comp-tag.hpp>
#include <comp-turret.hpp>
#include <exchange-sequence.hpp>
#include <faction-logo.hpp>
#include <hangar-tool.hpp>
#include <model.hpp>
#include <protocol.hpp>
#include <user-interface.hpp>
#include <version.hpp>
#include <world-def.hpp>
#include <wreck.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/norm.hpp>


namespace sphyc
{

static uint32_t factionColTest(GenericHandle handle)
{
    switch (handle.idx)
    {
        case 0:
            return 0xffff0000;
        case 1:
            return 0xff00ff00;
        default:
            return 0xff0000ff;
    }
}

Model::Model(ui::UserInterface* userInterface,
             cfg::ConfigManager& config,
             mod::ModManager* modManager,
             gfx::RenderEngine* renderer,
             std::function<void(void)> afterLoadWorldClb,
             ecs::PtrHandle* ptrHandle)
    : userInterface(userInterface), config(config), modManager(modManager),
      renderer(renderer), afterLoadWorldClb(afterLoadWorldClb),
      clientRegistry(sendQueue), ptrHandle(ptrHandle)
{
    assetFactory.componentFactory.registerAllComponents();

    ptrHandle->model = this;
    ptrHandle->world = &world;

    intFastCliServ =
        CFG_UINT(config, 100.0f, "net", "dump-int", "fast-cli-serv");
    realtimeDelay = 1000U * CFG_UINT(config, 100.0f, "net", "realtime-delay");
    mapDelay = 1000U * CFG_UINT(config, 2000.0f, "net", "map-delay");
    factionLogoOpacity = std::clamp(
        CFG_FLOAT(config, factionLogoOpacity, "gfx", "faction-logo-opacity"),
        0.0f,
        1.0f);

    auto& cs = collisionSound;
    cs.ship.name =
        CFG_STRING(config, "collision-1", "audio", "collision", "ship", "name");
    cs.ship.volume = CFG_FLOAT(
        config, cs.ship.volume, "audio", "collision", "ship", "volume");
    cs.asteroid.name = CFG_STRING(
        config, "collision-2", "audio", "collision", "asteroid", "name");
    cs.asteroid.volume = CFG_FLOAT(
        config, cs.asteroid.volume, "audio", "collision", "asteroid", "volume");
    cs.minEnergy = std::max(
        1e-3f,
        CFG_FLOAT(config, cs.minEnergy, "audio", "collision", "min-energy"));
    cs.maxEnergy = std::max(
        2.0f * cs.minEnergy,
        CFG_FLOAT(config, cs.maxEnergy, "audio", "collision", "max-energy"));

    auto& es = explosionSound;
    es.name = CFG_STRING(config, "explosion", "audio", "explosion", "name");
    es.volume = CFG_FLOAT(config, es.volume, "audio", "explosion", "volume");
    es.fullSize = std::max(
        1.0f,
        CFG_FLOAT(config, es.fullSize, "audio", "explosion", "full-size"));

    maxThrusterSounds = CFG_UINT(config, 16.0f, "audio", "max-thrusters");

    const gfx::CameraFollow::Config follow;
    cameraFollow.setConfig(
        {.time = CFG_FLOAT(
             config, follow.time, "ui", "third-person", "follow", "time"),
         .maxOffset = CFG_FLOAT(config,
                                follow.maxOffset,
                                "ui",
                                "third-person",
                                "follow",
                                "max-offset")});

    const ui::Crosshair::Config aim;
    const auto aimConfig = [&config](float value, const char* name)
    {
        return CFG_FLOAT(
            config, value, "input", "gamepad", "crosshair", "auto-aim", name);
    };
    crosshair.setConfig({
        .speed = CFG_FLOAT(
            config, aim.speed, "input", "gamepad", "crosshair", "speed"),
        .autoAim = aimConfig(1.0f, "enabled") > 0.0f,
        .snapDistance = aimConfig(aim.snapDistance, "snap-distance"),
        .releaseDistance = aimConfig(aim.releaseDistance, "release-distance"),
        .lead = aimConfig(1.0f, "lead") > 0.0f,
    });
    aimAtAsteroids = aimConfig(1.0f, "asteroids") > 0.0f;

    registerConnectSequence();

    lastFastCliServ = tim::nowU();
    lastReqAllComponents = tim::nowU();
    lastTSync = tim::nowU();
}

Model::~Model() {}

namespace
{

void drainQueue(moodycamel::ConcurrentQueue<net::CmdQueueData>& queue)
{
    net::CmdQueueData item;
    while (queue.try_dequeue(item))
    {
    }
}

}  // namespace

void Model::modelLoop(float dt)
{
    net::CmdQueueData recQueueData;
    while (receiveQueue.try_dequeue(recQueueData))
    {
        parseCommandData(recQueueData);
    }
    switch (gameState)
    {
        case ClientGameState::Init:
            break;
        case ClientGameState::MainMenu:
            modelLoopGame(dt);
            renderer->panWorldTo({
                .pos = {0,0},
                .sectorPos = {0.0f, 0.0f}
            });
            break;
        case ClientGameState::VersionCheck:
            break;
        case ClientGameState::Authenticated:
            loadWorldSequence.start(sendQueue);
            if (afterConnectState == AfterConnectState::Game)
            {
                userInterface->setupViewModeUi(gfx::GameViewMode::Connecting);
            }
            gameState = ClientGameState::LoadWorld;
            break;
        case ClientGameState::LoadWorld:

            if (loadWorldSequence.done())
            {
                LG_I("Exchanging world info with server done");
                afterLoadWorldClb();
                notifyReady();
                renderer->zoom(1.0f, {0.0, 0.0}, true);
                if (afterConnectState == AfterConnectState::Game)
                {
                    userInterface->setupViewModeUi(
                        gfx::GameViewMode::ThirdPerson);
                }
            }
            else
            {
                net::Exchange& curr = loadWorldSequence.getCurrentExchange();
                connectingData.status = curr.status;
                connectingData.info =
                    curr.infoGenerator ? curr.infoGenerator() : "";
                rmlModelConnecting.DirtyVariable("status");
                rmlModelConnecting.DirtyVariable("info");
            }
            break;
        case ClientGameState::NotifyServerReady:
            break;
        case ClientGameState::GameLoop:
            modelLoopGame(dt);
            break;
        case ClientGameState::ModdingTools:
        case ClientGameState::AtlasDebug:
            break;
        default:
            break;
    }
}

void Model::startLoadingMods()
{
    gameState = ClientGameState::LoadingMods;
}

void Model::timeSync()
{
    if (timeSyncData.waiting)
    {
        if ((tim::nowU() - timeSyncData.t0) > 1000000)
        {
            timeSyncData.waiting = false;
        }
        else
        {
            return;
        }
    }
    timeSyncData.t0 = tim::nowU();
    timeSyncData.waiting = true;
    prot::writeMessageUdp(
        sendQueue,
        nullptr,
        [this](bitsery::Serializer<OutputAdapter>& cmdser)
        {
            return prot::writeCommand(
                cmdser,
                prot::cmd::TIME_SYNC,
                0,
                [this](bitsery::Serializer<OutputAdapter>& cmdser)
                { return true; });
        },
        true);
}

void Model::modelLoopMenu(float dt) {}

void Model::setCurrentTime(gfx::RenderEngine& renderer, long frametime)
{
    this->frametime = frametime;
    long delay = renderer.getViewMode() == gfx::GameViewMode::ThirdPerson
                         || renderer.getWorldZoom() >= realtimeZoomThr
                     ? realtimeDelay
                     : mapDelay;
    // In server time, as all received data. Clocks may differ.
    rendertime = frametime + timeSyncData.serverOffset
                 - timeSyncData.serverLatency - delay;
}

void Model::handleGameEvents(bitsery::Deserializer<InputAdapter>& cmddes,
                             size_t dataEndPos)
{
    while (cmddes.adapter().currentReadPos() < dataEndPos)
    {
        event::Event ev;
        if (!event::readEvent(cmddes, ev)
            || cmddes.adapter().error() != bitsery::ReaderError::NoError)
        {
            LG_W("Invalid or unknown game event received");
            return;
        }
        if (const auto* state = std::get_if<event::HullState>(&ev.data))
        {
            // At once. Later it could overwrite newer data which was requested
            applyHullState(*state);
            continue;
        }
        if (const auto* wrecked = std::get_if<event::ShipWrecked>(&ev.data))
        {
            makeWreck(*wrecked);  // same reason, the explosions start later
        }
        if (const auto* state = std::get_if<event::WreckState>(&ev.data);
            state && state->health > 0.0f)
        {
            applyWreckState(*state);
            continue;
        }
        eventQueue.push(ev);
    }
}

void Model::applyHullState(const event::HullState& state)
{
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(state.entity, false);
    if (auto* hull =
            reg.valid(entity) ? reg.try_get<ecs::Hull>(entity) : nullptr)
    {
        hull->hp = state.hp;
        hull->shield = state.shield;
    }
}

gfx::ImpactFx::Hit Model::createImpact(ecs::EntityId target,
                                       const glm::dvec2& pos,
                                       const vec2& dir)
{
    using Material = gfx::ImpactFx::Material;
    gfx::ImpactFx::Hit hit{.pos = pos,
                           .normal = -dir,
                           .vel = vec2(0.0f, 0.0f),
                           .material = Material::Unknown,
                           .size = 1.0f,
                           .colorABGR = 0xffffffff};
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(target, false);
    if (!reg.valid(entity))
    {
        return hit;
    }
    if (reg.all_of<ecs::Asteroid>(entity))
    {
        hit.material = Material::Stone;
    }
    else if (reg.any_of<ecs::Hull, ecs::Station, ecs::StationPart>(entity))
    {
        hit.material = Material::Metal;
    }
    ClientTransform now;
    const auto* trHist = reg.try_get<TransformHist>(entity);
    if (!trHist || !trHist->interpolate(rendertime, now, {.world = &world}))
    {
        return hit;
    }
    const auto center = toGlobalPos(now.sectorId, now.tr.pos);
    hit.vel = calcVelocity(*trHist, now);
    // The exact normal is not known: partly back to where the shot came from,
    // partly away from the center
    const vec2 outward = vec2(pos - center);
    const vec2 normal =
        outward * (0.7f / std::max(glm::length(outward), 1e-3f)) - dir;
    if (glm::length(normal) > 1e-3f)
    {
        hit.normal = glm::normalize(normal);
    }
    return hit;
}

vec2 Model::calcVelocity(const TransformHist& trHist,
                         const ClientTransform& now)
{
    // The newest sample is about the render delay ahead. The history does not
    // reach far enough back to use older ones.
    const long interval = trHist.newestTime() - rendertime;
    if (interval < TIM_1S / 100)
    {
        return vec2(0.0f, 0.0f);
    }
    const auto next = trHist.latest();
    return vec2(toGlobalPos(next.sectorId, next.tr.pos)
                - toGlobalPos(now.sectorId, now.tr.pos))
           / (float(interval) / float(TIM_1S));
}

void Model::processEvent(const event::Event& ev)
{
    const long delayMs = (rendertime - ev.time) / 1000;
    // Many old events are processed at once if the render time jumps, e.g.
    // when leaving the map
    const bool playSounds = delayMs < 250;
    std::visit(
        [&](const auto& d)
        {
            using T = std::decay_t<decltype(d)>;
            if constexpr (std::is_same_v<T, event::ProjectileHit>)
            {
                const auto* proj = modManager->getProjectileLib().getItem(
                    gobj::ProjectileHandle(d.proj));
                if (proj && playSounds)
                {
                    playSfx(proj->sfxImpact, ev.sectorId, d.pos);
                }
                if (proj && playSounds && shouldDrawRealtime(*renderer))
                {
                    const float speed = glm::length(d.vel);
                    auto hit = createImpact(d.hitEntity,
                                            toGlobalPos(ev.sectorId, d.pos),
                                            speed > 0.0f ? d.vel / speed
                                                         : vec2(0.0f, 1.0f));
                    hit.size = proj->impactSize;
                    hit.colorABGR = proj->impactColor;
                    impactFx.projectile(hit,
                                        hit.size * renderer->getWorldZoom()
                                            / 4.0f,
                                        effects);
                }
            }
            else if constexpr (std::is_same_v<T, event::ShipWrecked>)
            {
                if (playSounds)
                {
                    startShipExplosion(d.entity, ev.time);
                }
            }
            else if constexpr (std::is_same_v<T, event::WreckState>)
            {
                breakUpWreck(d.entity, playSounds);
            }
            else if constexpr (std::is_same_v<T, event::DroneDestroyed>)
            {
                const auto* drone = modManager->getDroneLib().getItem(
                    gobj::DroneHandle(d.type));
                if (drone && playSounds)
                {
                    constexpr float kSize = 2.0f;  // of the radius
                    explode(toGlobalPos(ev.sectorId, d.pos),
                            d.vel,
                            kSize * drone->radius);
                }
            }
            else if constexpr (std::is_same_v<T, event::BeamHitStart>)
            {
                beamTargets[{ev.sectorId, d.handle.idx, d.handle.gen}] =
                    d.hitEntity;
            }
            else if constexpr (std::is_same_v<T, event::BeamHitStop>)
            {
                beamTargets.erase({ev.sectorId, d.handle.idx, d.handle.gen});
            }
            else if constexpr (std::is_same_v<T, event::Collision>)
            {
                if (playSounds)
                {
                    playCollisionSfx(d, ev.sectorId);
                }
            }
            else if constexpr (std::is_same_v<T, event::TurretFire>)
            {
                const auto* turret = getTurretData(d.turret);
                if (turret && playSounds)
                {
                    playSfx(turret->sfxFire, ev.sectorId, d.pos);
                }
                if (turret && playSounds && shouldDrawRealtime(*renderer))
                {
                    const auto& muzzle = turret->muzzle;
                    const float delay = float(rendertime - ev.time) * 1e-6f;
                    muzzleFire.fire({.pos = toGlobalPos(ev.sectorId, d.pos)
                                            + glm::dvec2(d.vel * delay),
                                     .dir = d.dir,
                                     .vel = d.vel,
                                     .fireColorABGR = muzzle.fireColor,
                                     .fireWidth = muzzle.fireWidth,
                                     .fireLength = muzzle.fireLength,
                                     .smokeColorABGR = muzzle.smokeColor,
                                     .smokeSize = muzzle.smokeSize},
                                    muzzle.fireLength * renderer->getWorldZoom()
                                        / 20.0f,
                                    effects);
                }
            }
            else if constexpr (std::is_same_v<T, event::BeamStart>)
            {
                const auto* turret = getTurretData(d.turret);
                if (turret && playSounds)
                {
                    playSfx(turret->sfxOn, ev.sectorId, d.pos);
                }
            }
            else if constexpr (std::is_same_v<T, event::BeamStop>)
            {
                const auto* turret = getTurretData(d.turret);
                if (turret && playSounds)
                {
                    playSfx(turret->sfxOff, ev.sectorId, d.pos);
                }
            }
        },
        ev.data);
}

const gobj::mdata::Turret* Model::getTurretData(GenericHandle module) const
{
    const auto* item =
        modManager->getModuleLib().getItem(gobj::ModuleHandle(module));
    return item ? std::get_if<gobj::mdata::Turret>(&item->data) : nullptr;
}

audio::VoiceId Model::playSfx(const gobj::SfxRef& sfx,
                              uint32_t sectorId,
                              const vec2& pos)
{
    return ptrHandle->audio->playSfx(sfx, toGlobalPos(sectorId, pos));
}

glm::dvec2 Model::toGlobalPos(uint32_t sectorId, const vec2& pos) const
{
    const auto sector = world.idToSectorCoords(sectorId);
    const double size = world.getWorldShape().sectorSize;
    return {sector.x * size + pos.x, sector.y * size + pos.y};
}

void Model::playCollisionSfx(const event::Collision& coll, uint32_t sectorId)
{
    // Energies differ by several magnitudes, loudness is perceived
    // logarithmic
    const auto& c = collisionSound;
    if (coll.energy <= c.minEnergy)
    {
        return;
    }
    const float loudness =
        std::min(1.0f,
                 std::log(coll.energy / c.minEnergy)
                     / std::log(c.maxEnergy / c.minEnergy));
    const bool isAsteroid = coll.type1 == ecs::CollisionLayer::Asteroid
                            || coll.type2 == ecs::CollisionLayer::Asteroid;
    const auto& sound = isAsteroid ? c.asteroid : c.ship;
    playSfx({.sfx = modManager->getSfxLib().getHandle(sound.name),
             .volume = sound.volume * loudness},
            sectorId,
            coll.pos);
}

void Model::stopSfx()
{
    beamSounds.clear();
    thrusterSounds.clear();
    ptrHandle->audio->stopBus(audio::Bus::Sfx);
}

void Model::updateBeamSounds()
{
    // Follows the received beams instead of the events. So beams which were
    // already active when they came into hearing distance are audible, too,
    // and a sound can not be left over. The server also sends beams outside of
    // the visible area (engine.events.radius.turret-fire).
    const double size = world.getWorldShape().sectorSize;
    const glm::dvec2 cam =
        glm::dvec2(renderer->getSectorOffsetX(), renderer->getSectorOffsetY())
            * size
        + glm::dvec2(renderer->getWorldCameraPosition());
    for (uint32_t i = 0; i < world.getSectorCount(); ++i)
    {
        const auto& beams = world.getSector(i)->beams;
        beams.visit(
            [&](const GenericHandle32& handle, const opool::BeamClient& beam)
            {
                const auto* lib = modManager->getBeamLib().getItem(beam.beam);
                opool::LineMixer line;
                if (!lib || !lib->sfxLoop.sfx.isValid()
                    || !beams.interpolate(beam, rendertime, line))
                {
                    return true;
                }
                // The whole beam makes the sound, use the closest point
                const glm::dvec2 p1 = toGlobalPos(i, line.pos1);
                const glm::dvec2 d = glm::dvec2(line.pos2 - line.pos1);
                const double len2 = std::max(glm::dot(d, d), 1e-6);
                const glm::dvec2 pos =
                    p1 + d * std::clamp(glm::dot(cam - p1, d) / len2, 0.0, 1.0);
                if (!ptrHandle->audio->isAudible(pos))
                {
                    return true;
                }

                auto& sound = beamSounds[{i, handle.idx, handle.gen}];
                sound.lastSeen = frametime;
                if (sound.voice == 0)
                {
                    sound.voice =
                        ptrHandle->audio->playSfxLoop(lib->sfxLoop, pos);
                }
                else
                {
                    ptrHandle->audio->setPosition(sound.voice, pos);
                }
                return true;
            });
    }
    // Late packets may hide a beam for some frames, so wait a bit
    std::erase_if(beamSounds,
                  [this](const auto& s)
                  {
                      if (frametime - s.second.lastSeen < 100000)
                      {
                          return false;
                      }
                      ptrHandle->audio->stop(s.second.voice);
                      return true;
                  });
}

template <class F>
void Model::visitThrusters(const ecs::Hull& hull,
                           const ecs::PhyThrust& phyThrust,
                           const vec2& thrust,
                           F&& clb)
{
    // Size of the fire for reverse thrust compared to the main thruster
    constexpr float reverseScale = 0.5f;

    auto& reg = clientRegistry.getRegistry();
    const auto* hullItem =
        modManager->getHullLib().getItem(gobj::HullHandle(hull.hullHandle));
    bool hasReverse = false;
    for (const auto& modRef : hull.modules)
    {
        const game_entity entity = clientRegistry.getEntity(modRef.entityId);
        if (entity == entt::null)
        {
            continue;
        }
        const auto* anchor = reg.try_get<ecs::AnchorFixed>(entity);
        const auto* module = reg.try_get<ecs::Module>(entity);
        const auto* item = module
                               ? modManager->getModuleLib().getItem(
                                     gobj::ModuleHandle(module->moduleHandle))
                               : nullptr;
        if (!anchor || !item)
        {
            continue;
        }
        // Local direction in which the thruster pushes the ship
        const vec2 push = smath::rotateVec2(vec2(0.0f, 1.0f), anchor->rot);
        const auto visitModule = [&](const gobj::mdata::ThrusterFire& fire,
                                     const gobj::SfxRef& sfx,
                                     float level)
        {
            clb(ActiveThruster{
                entity,
                0,
                anchor->pos + smath::rotateVec2(fire.exhaust, anchor->rot),
                anchor->rot,
                1.0f,
                fire,
                &sfx,
                level});
        };
        if (const auto* main =
                std::get_if<gobj::mdata::MainThruster>(&item->data))
        {
            visitModule(main->fire,
                        main->sfxThrust,
                        gfx::calcNozzleThrust(
                            thrust.y, phyThrust.thrustMainMax, push.y));
            // The main thrusters share the exits at the front for braking
            if (!hullItem || hasReverse || push.y < 0.3f)
            {
                continue;
            }
            hasReverse = true;
            const float reverse = gfx::calcNozzleThrust(
                thrust.y, phyThrust.thrustMainMax, -push.y);
            uint32_t nozzle = 0;
            for (const vec2& pos : hullItem->reverseExhausts)
            {
                // One sound for all of them
                const auto* sfx = nozzle == 0 ? &main->sfxThrust : nullptr;
                clb(ActiveThruster{entity,
                                   ++nozzle,
                                   pos,
                                   M_PIf,
                                   reverseScale,
                                   main->fire,
                                   sfx,
                                   reverse});
            }
        }
        else if (const auto* maneuver =
                     std::get_if<gobj::mdata::ManeuverThruster>(&item->data))
        {
            visitModule(maneuver->fire,
                        maneuver->sfxThrust,
                        gfx::calcNozzleThrust(
                            thrust.x, phyThrust.thrustManeuverMax, push.x));
        }
    }
}

void Model::updateThrusterSounds()
{
    const float dt = std::clamp(
        float(frametime - lastThrusterSounds) / float(TIM_1S), 0.0f, 0.1f);
    lastThrusterSounds = frametime;
    auto& audio = *ptrHandle->audio;
    for (auto& [entity, sound] : thrusterSounds)
    {
        sound.target = 0.0f;
    }

    // Only the loudest ones, other sounds need voices of the mixer too
    struct Candidate
    {
        float loudness;
        game_entity entity;
        ThrusterSound sound;
    };
    std::vector<Candidate> candidates;
    auto& reg = clientRegistry.getRegistry();
    reg.view<TransformHist, ThrustHist, ecs::PhyThrust, ecs::Hull>().each(
        [&](const TransformHist& trHist,
            const ThrustHist& thrustHist,
            const ecs::PhyThrust& phyThrust,
            const ecs::Hull& hull)
        {
            ClientTransform clitr;
            ClientThrust thrust;
            if (!thrustHist.interpolate(rendertime, thrust, {})
                || !trHist.interpolate(rendertime, clitr, {.world = &world}))
            {
                return;
            }
            visitThrusters(
                hull,
                phyThrust,
                thrust.thrust,
                [&](const ActiveThruster& thruster)
                {
                    if (thruster.level < 0.02f || !thruster.sfx
                        || !thruster.sfx->sfx.isValid())
                    {
                        return;
                    }
                    const glm::dvec2 pos = toGlobalPos(
                        clitr.sectorId,
                        clitr.tr.pos
                            + smath::rotateVec2(thruster.pos, clitr.tr.rot));
                    float loudness = audio.getLoudness(pos)
                                     * thruster.sfx->volume * thruster.level;
                    if (loudness <= 0.0f)
                    {
                        return;
                    }
                    if (thrusterSounds.contains(thruster.entity))
                    {
                        // Do not switch all the time
                        loudness *= 1.5f;
                    }
                    candidates.push_back({loudness,
                                          thruster.entity,
                                          {.target = thruster.level,
                                           .pos = pos,
                                           .sfx = thruster.sfx}});
                });
        });
    const size_t num = std::min(candidates.size(), maxThrusterSounds);
    std::partial_sort(candidates.begin(),
                      candidates.begin() + ptrdiff_t(num),
                      candidates.end(),
                      [](const Candidate& a, const Candidate& b)
                      { return a.loudness > b.loudness; });
    for (size_t i = 0; i < num; ++i)
    {
        const auto& c = candidates[i];
        auto& sound = thrusterSounds[c.entity];
        sound.target = c.sound.target;
        sound.pos = c.sound.pos;
        sound.sfx = c.sound.sfx;
    }

    std::erase_if(thrusterSounds,
                  [&](auto& entry)
                  {
                      auto& sound = entry.second;
                      // The control of the server can switch the thrust in each
                      // tick
                      const float smoothTime =
                          sound.target > sound.level ? 0.08f : 0.25f;
                      sound.level += (sound.target - sound.level)
                                     * (1.0f - std::exp(-dt / smoothTime));
                      if (sound.target <= 0.0f && sound.level < 0.01f)
                      {
                          audio.stop(sound.voice);
                          return true;
                      }
                      if (sound.voice == 0)
                      {
                          sound.voice = audio.playSfxLoop(
                              *sound.sfx, sound.pos, sound.level);
                      }
                      else
                      {
                          audio.setPosition(sound.voice, sound.pos);
                          audio.setLevel(sound.voice, sound.level);
                      }
                      return false;
                  });
}

void Model::updateAudioCamera()
{
    const double size = world.getWorldShape().sectorSize;
    const vec2 cam = renderer->getWorldCameraPosition();
    smath::Rect view;
    renderer->getViewportRect(view);
    ptrHandle->audio->setCamera({renderer->getSectorOffsetX() * size + cam.x,
                                 renderer->getSectorOffsetY() * size + cam.y},
                                0.5f * std::fabs(view.z - view.x));
}

void Model::deleteOutdatedPoolObjects()
{

    // Tolerance for changes of the render time
    const long time = rendertime - TIM_1S;
    for (uint32_t i = 0; i < world.getSectorCount(); ++i)
    {
        auto* sector = world.getSector(i);
        sector->projectiles.deleteOutdated(time);
        sector->beams.deleteOutdated(time);
        sector->items.deleteOutdated(time);
        sector->drones.deleteOutdated(time);
    }
}

void Model::updateCamera()
{
    const auto viewMode = renderer->getViewMode();
    const game_entity activeEntity = getActiveEntity();
    auto& reg = clientRegistry.getRegistry();
    const auto* trHist = reg.valid(activeEntity)
                             ? reg.try_get<TransformHist>(activeEntity)
                             : nullptr;
    if (!trHist || viewMode != gfx::GameViewMode::ThirdPerson
        || activeEntity != followedEntity)
    {
        cameraFollow.reset();
        followedEntity = activeEntity;
    }
    if (!trHist)
    {
        return;
    }

    ClientTransform tr;
    const bool valid = trHist->interpolate(rendertime, tr, {.world = &world});
    if (viewMode == gfx::GameViewMode::Map)
    {
        const auto sector = world.idToSectorCoords(
            valid ? tr.sectorId : trHist->latest().sectorId);
        renderer->setActiveSector(sector.x, sector.y);
        return;
    }
    if (viewMode != gfx::GameViewMode::ThirdPerson)
    {
        return;
    }

    std::optional<glm::dvec2> shipPos;
    if (valid)
    {
        shipPos = toGlobalPos(tr.sectorId, tr.tr.pos);
    }
    // Same clock as the drawn objects, so changes of it are not visible
    const double dt = double(rendertime - lastCameraTime) / double(TIM_1S);
    lastCameraTime = rendertime;
    smath::Rect view;
    renderer->getViewportRect(view);
    const double halfView = 0.5
                            * std::min(std::fabs(view.z - view.x),
                                       std::fabs(view.w - view.y));
    auto camera = cameraFollow.update(shipPos, dt, halfView);
    if (!camera)
    {
        const auto latest = trHist->latest();
        camera = toGlobalPos(latest.sectorId, latest.tr.pos);
    }

    const auto& ws = world.getWorldShape();
    const auto toSector = [&](double pos, uint32_t numSectors)
    {
        return (uint32_t)std::clamp(std::floor(pos / ws.sectorSize + 0.5),
                                    0.0,
                                    double(numSectors) - 1.0);
    };
    const def::SectorPos sector{toSector(camera->x, ws.numSectorX),
                                toSector(camera->y, ws.numSectorY)};
    const glm::dvec2 center =
        glm::dvec2(sector.x, sector.y) * double(ws.sectorSize);
    renderer->panWorldTo({.pos = sector, .sectorPos = vec2(*camera - center)});
}

void Model::modelLoopGame(float dt)
{
    // The server removes the entities, here it is only for the look of wrecks
    clientRegistry.getRegistry().view<ecs::Lifetime>().each(
        [dt](ecs::Lifetime& lifetime) { lifetime.lifetime -= dt; });
    updateAudioCamera();
    if (timeSyncData.synced)
    {
        eventQueue.popUntil(rendertime,
                            [this](const event::Event& ev)
                            { processEvent(ev); });
        updateShipExplosions();
        updateDamagedWrecks(dt);
        updateBeamSounds();
        updateThrusterSounds();
        DO_PERIODIC_U_EXTNOW(lastPoolCleanup,
                             TIM_1S,
                             frametime,
                             [this]() { deleteOutdatedPoolObjects(); });
    }

    updateCamera();
    updateCrosshair(dt);

    DO_PERIODIC_U_EXTNOW(lastFastCliServ,
                         intFastCliServ,
                         frametime,
                         [this]() { fastClientToServerUpdate(); });

    if (timeSyncData.cnt == 0)
    {
        DO_PERIODIC_U_EXTNOW(
            lastTSync, 2000000, frametime, [this]() { timeSync(); });
    }
    else
    {
        DO_PERIODIC_U_EXTNOW(
            lastTSync, 50000, frametime, [this]() { timeSync(); });
    }

    DO_PERIODIC_U_EXTNOW(lastReqAllComponents,
                         250000,
                         frametime,
                         [this]() { syncShownEntities(); });
    subscribeTaskPaths();
    updateShipPanel();
    updateObjectInfo();
}

void Model::parseCommandData(const net::CmdQueueData& cmdData)
{
    try
    {
        const std::vector<uint8_t>& data = cmdData.data;
        bitsery::Deserializer<InputAdapter> cmddes(
            InputAdapter{data.begin(), data.size()});

        if (cmdData.sendType == net::SendType::UDP)
        {
        }
        else if (cmdData.sendType == net::SendType::TCP)
        {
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
            parseCommand(
                cmddes, cmdData.sendType, cmd, flags, dataStartPos + len);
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

void Model::centerViewOnPlayer()
{
    if (renderer->getViewMode() == gfx::GameViewMode::Map)
    {
        game_entity activeEntity = getActiveEntity();
        auto& reg = clientRegistry.getRegistry();
        if (reg.valid(activeEntity))
        {
            auto* transform = reg.try_get<ecs::Transform>(activeEntity);
            auto* sectorId = reg.try_get<ecs::SectorId>(activeEntity);
            if (transform && sectorId)
            {
                renderer->panWorldTo(def::SectorCoords{
                    .pos = world.idToSectorCoords(sectorId->id),
                    .sectorPos = transform->pos,
                });
            }
        }
    }
}

void Model::parseCommand(bitsery::Deserializer<InputAdapter>& cmddes,
                         net::SendType sendType,
                         uint16_t cmd,
                         uint8_t flags,
                         size_t dataEndPos)
{
    prot::cmd::State result = prot::cmd::State::SUCCESS;

    switch (cmd)
    {
        case prot::cmd::LOG:
        {
            std::string str;
            cmddes.text1b(str, dataEndPos - cmddes.adapter().currentReadPos());
            LG_I("Log from server: {}", str);
            break;
        }
        case prot::cmd::TIME_SYNC:
        {
            if (flags & CMD_FLAG_RESP)
            {
                uint64_t t1;
                cmddes.value8b(t1);
                if (timeSyncData.waiting)
                {
                    timeSyncData.waiting = false;
                    // Server time at request arrival
                    // Now
                    timeSyncData.t1 = t1;
                    timeSyncData.t2 = tim::nowU();
                    // Travel time from client to server and back again
                    long rtt = timeSyncData.t2 - timeSyncData.t0;

                    // latency = half travel time
                    timeSyncData.latency[timeSyncData.cnt] = rtt / 2;
                    // Server time = server time at request arrival +
                    // latency
                    long serverTime = timeSyncData.t1
                                      + timeSyncData.latency[timeSyncData.cnt];
                    timeSyncData.offset[timeSyncData.cnt] =
                        serverTime - timeSyncData.t2;
                    timeSyncData.cnt++;
                    if (!timeSyncData.synced)
                    {
                        // First estimation until there are enough samples
                        timeSyncData.serverOffset = timeSyncData.offset[0];
                        timeSyncData.serverLatency = timeSyncData.latency[0];
                        timeSyncData.synced = true;
                    }
                    if (timeSyncData.cnt == 10)
                    {
                        long latMin = 1000000000;
                        long offsMin;
                        for (uint i = 0; i < 10; ++i)
                        {
                            if (timeSyncData.latency[i] < latMin)
                            {
                                latMin = timeSyncData.latency[i];
                                offsMin = timeSyncData.offset[i];
                            }
                        }
                        timeSyncData.serverOffset = offsMin;
                        timeSyncData.serverLatency = latMin;
                        timeSyncData.cnt = 0;
                    }
                    timeSyncData.waiting = false;
                }
            }
            break;
        }
        case prot::cmd::VERSION_CHECK:
        {
            if (flags & CMD_FLAG_RESP)
            {
                uint16_t major;
                uint16_t minor;
                uint16_t patch;
                cmddes.value2b(major);
                cmddes.value2b(minor);
                cmddes.value2b(patch);
                if (major != version::MAJOR)
                {
                    LG_E(
                        "Cannot connect to server. Version mismatch. "
                        "Server: "
                        "{}.{}.{}, Client: {}.{}.{}",
                        major,
                        minor,
                        patch,
                        version::MAJOR,
                        version::MINOR,
                        version::PATCH);
                    return;
                }
                else
                {
                    if (minor != version::MINOR || patch != version::PATCH)
                    {
                        LG_W(
                            "Version mismatch. Server: {}.{}.{}, Client: "
                            "{}.{}.{}",
                            major,
                            minor,
                            patch,
                            version::MAJOR,
                            version::MINOR,
                            version::PATCH);
                    }
                    LG_I("Version check successful");
                    // todo: give the server some time to init the clients
                    // otherwise auth fails. Do this properly
                    SLEEP_S(1);
                    authenticate();
                }
            }
            break;
        }
        case prot::cmd::AUTHENTICATE:
        {
            if (flags & CMD_FLAG_RESP && sendType == net::SendType::TCP)
            {
                LG_I("Authentication successful");
                gameState = ClientGameState::Authenticated;
            }
            break;
        }
        case prot::cmd::WORLD_INFO:
        {
            if (flags & CMD_FLAG_RESP && sendType == net::SendType::TCP)
            {
                def::WorldShape worldShape;
                cmddes.object(worldShape);
                cmddes.value4b(realtimeZoomThr);
                world.createFromServer(worldShape, nullptr);
            }
            break;
        }
        case prot::cmd::CLIENT_INFO:
        {
            if (flags & CMD_FLAG_RESP && sendType == net::SendType::TCP)
            {
                cmddes.object(clientInfo);
            }
            break;
        }
        case prot::cmd::NOTIFY_CLIENT_READY:
        {
            if (flags & CMD_FLAG_RESP && sendType == net::SendType::TCP)
            {
                LG_I("Server accepted client readyness");
                switch (afterConnectState)
                {
                    case AfterConnectState::Menu:
                        gameState = ClientGameState::MainMenu;
                        break;
                    case AfterConnectState::Game:
                        gameState = ClientGameState::GameLoop;
                        break;
                    default:
                        LG_E("Not implemented");
                        break;
                }
                renderer->startGame();
            }
            break;
        }
        case prot::cmd::CONSOLE_CMD:
        {
            if (flags & CMD_FLAG_RESP)
            {
                std::string str;
                cmddes.text1b(str,
                              dataEndPos - cmddes.adapter().currentReadPos());
                LG_I("Console cmd response: {}", str);
                userInterface->addSystemMessage(str);
            }
            break;
        }
        case prot::cmd::SLOW_DUMP:
        {
            if ((flags & CMD_FLAG_RESP) == 0)
            {
                handleSlowDump(cmddes, dataEndPos);
            }
            break;
        }
        case prot::cmd::REQ_ALL_COMPONENTS:
        {
            if (flags & CMD_FLAG_RESP)
            {
                handleReqAllComponentsResp(cmddes, dataEndPos);
            }
            break;
        }
        case prot::cmd::ACTIVE_ENTITY_SWITCHED:
        {
            if ((flags & CMD_FLAG_RESP) == 0)
            {
                handleActiveEntitySwitched(cmddes, dataEndPos);
            }
            break;
        }
        case prot::cmd::CONTROL_RELEASED:
        {
            uint8_t releaseId;
            cmddes.value1b(releaseId);
            thirdPersonControl.release(releaseId);
            break;
        }
        case prot::cmd::ACTIVE_SECTOR_UPDATE:
        {
            if ((flags & CMD_FLAG_RESP) == 0)
            {
                handleActiveSectorDump(cmddes, dataEndPos);
            }
            break;
        }
        case prot::cmd::TOTAL_NUM_ENTITIES:
        {
            cmddes.value4b(clientRegistry.numServerEntities);
            break;
        }
        case prot::cmd::DESTROY_ENTITY:
        {
            handleDestroyEntity(cmddes, dataEndPos);
            break;
        }
        case prot::cmd::ACK_WORKSEQUENCER:
        {
            if ((flags & CMD_FLAG_RESP) == 0)
            {
                prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
                mcomp.startCommand(prot::cmd::ACK_WORKSEQUENCER, CMD_FLAG_RESP);
                mcomp.execute(sendQueue);
            }
            break;
        }
        case prot::cmd::SEND_DATA_ITEM:
        {
            const bool destroyed = (flags & CMD_FLAG_DESTROYED) != 0;
            handleSendOpool(
                cmddes,
                dataEndPos,
                20 + 6,
                [this, destroyed](world::Sector* sector,
                                  bitsery::Deserializer<InputAdapter>& cmddes,
                                  long frametime)
                {
                    GenericHandle32 handle;
                    ecs::Transform transform;
                    GenericHandle item;
                    uint32_t quantity;
                    cmddes.object(handle);
                    cmddes.object(transform);
                    cmddes.object(item);
                    cmddes.value4b(quantity);
                    sector->items.updateObject(
                        handle,
                        opool::ItemClient::Params{.transform = transform,
                                                  .item = item,
                                                  .quantity = quantity,
                                                  .time = frametime},
                        destroyed);
                },
                (flags & CMD_FLAG_SNAPSHOT)
                    ? [](world::Sector* sector, long time)
                    { sector->items.setSnapshotTime(time); }
                    : std::function<void(world::Sector*, long)>());
            break;
        }
        case prot::cmd::SEND_DATA_PROJ:
        {
            const bool destroyed = (flags & CMD_FLAG_DESTROYED) != 0;
            handleSendOpool(
                cmddes,
                dataEndPos,
                16 + 6,
                [this, destroyed](world::Sector* sector,
                                  bitsery::Deserializer<InputAdapter>& cmddes,
                                  long frametime)
                {
                    GenericHandle32 handle;
                    ecs::Transform transform;
                    GenericHandle projectile;
                    cmddes.object(handle);
                    cmddes.object(transform);
                    cmddes.object(projectile);
                    sector->projectiles.updateObject(
                        handle,
                        opool::ProjClient::Params{.tr = transform,
                                                  .time = frametime,
                                                  .proj = projectile},
                        destroyed);
                },
                (flags & CMD_FLAG_SNAPSHOT)
                    ? [](world::Sector* sector, long time)
                    { sector->projectiles.setSnapshotTime(time); }
                    : std::function<void(world::Sector*, long)>());
            break;
        }
        case prot::cmd::SEND_DATA_BEAM:
        {
            const bool destroyed = (flags & CMD_FLAG_DESTROYED) != 0;
            handleSendOpool(
                cmddes,
                dataEndPos,
                20 + 6,
                [this, destroyed](world::Sector* sector,
                                  bitsery::Deserializer<InputAdapter>& cmddes,
                                  long frametime)
                {
                    GenericHandle32 handle;
                    vec2 p1;
                    vec2 p2;
                    GenericHandle beam;
                    cmddes.object(handle);
                    cmddes.object(p1);
                    cmddes.object(p2);
                    cmddes.object(beam);
                    sector->beams.updateObject(
                        handle,
                        opool::BeamClient::Params{.p1 = p1,
                                                  .p2 = p2,
                                                  .time = frametime,
                                                  .beam = beam},
                        destroyed);
                },
                (flags & CMD_FLAG_SNAPSHOT)
                    ? [](world::Sector* sector, long time)
                    { sector->beams.setSnapshotTime(time); }
                    : std::function<void(world::Sector*, long)>());
            break;
        }
        case prot::cmd::SEND_DATA_DRONE:
        {
            const bool destroyed = (flags & CMD_FLAG_DESTROYED) != 0;
            handleSendOpool(
                cmddes,
                dataEndPos,
                17 + 2 * 6,
                [this, destroyed](world::Sector* sector,
                                  bitsery::Deserializer<InputAdapter>& cmddes,
                                  long frametime)
                {
                    GenericHandle32 handle;
                    ecs::Transform transform;
                    uint8_t state = 0;
                    GenericHandle type;
                    GenericHandle race;
                    cmddes.object(handle);
                    cmddes.object(transform);
                    cmddes.value1b(state);
                    cmddes.object(type);
                    cmddes.object(race);
                    sector->drones.updateObject(
                        handle,
                        opool::DroneClient::Params{
                            .transform = transform,
                            .below = (state & prot::cmd::DRONE_FLAG_BELOW) != 0,
                            .welds = (state & prot::cmd::DRONE_FLAG_WELDS) != 0,
                            .type = type,
                            .race = race,
                            .time = frametime},
                        destroyed);
                },
                (flags & CMD_FLAG_SNAPSHOT)
                    ? [](world::Sector* sector, long time)
                    { sector->drones.setSnapshotTime(time); }
                    : std::function<void(world::Sector*, long)>());
            break;
        }
        case prot::cmd::UPD_ECS_REALTIME:
            handleEcsRealtime(cmddes, dataEndPos);
            break;
        case prot::cmd::UPD_ECS_MAP:
            handleEcsMap(cmddes, dataEndPos);
            break;
        case prot::cmd::DBG_DRAW:
            debugOverlay.receive(cmddes, dataEndPos);
            break;
        case prot::cmd::UPD_TASK_PATHS:
            taskPaths.receive(cmddes, dataEndPos);
            break;
        case prot::cmd::UPD_SHIP_DETAILS:
            shipPanel.receive(cmddes);
            break;
        case prot::cmd::GAME_EVENTS:
            handleGameEvents(cmddes, dataEndPos);
            break;
        case prot::cmd::UPD_GEN_INFO:
            handleUpdGeneral(cmddes, dataEndPos);
            break;
        default:
            break;
    }

    // Callbacks for custom commands...

    // Check exchange sequence progress
    if (gameState == ClientGameState::LoadWorld && !loadWorldSequence.done())
    {
        loadWorldSequence.advance(sendQueue, cmd, result);
    }
}

bool Model::shouldDrawRealtime(gfx::RenderEngine& renderer)
{
    return renderer.getViewMode() == gfx::GameViewMode::ThirdPerson
           || (renderer.getViewMode() == gfx::GameViewMode::Map
               && renderer.getWorldZoom() >= realtimeZoomThr);
}

void Model::drawMap(gfx::RenderEngine& renderer)
{
    long frametime = tim::nowU();
    std::vector<RealtimeDrawBounds> bounds;
    createDrawBounds(bounds, renderer.getWorldZoom() >= realtimeZoomThr);

    drawTaskPaths(renderer);
    if (renderer.getWorldZoom() < realtimeZoomThr)
    {
        drawMapIcons(renderer, bounds);
    }
    else
    {
        drawRealtime(renderer, bounds);
    }
    drawSelection(renderer);

    // world.drawStrategicMap(renderer, viewRect, zoom);
}

void Model::drawThirdPerson(gfx::RenderEngine& renderer)
{
    long frametime = tim::nowU();
    std::vector<RealtimeDrawBounds> bounds;
    createDrawBounds(bounds, true);
    drawRealtime(renderer, bounds);
    drawSelection(renderer);
    if (crosshair.isActive())
    {
        const double size = world.getWorldShape().sectorSize;
        const glm::dvec2 origin(renderer.getSectorOffsetX() * size,
                                renderer.getSectorOffsetY() * size);
        renderer.drawCrosshair(
            vec2(crosshair.getPos() - origin), crosshair.getLock(), 0xe0ffe8b0);
    }
}

void Model::updateCrosshair(float dt)
{
    auto& reg = clientRegistry.getRegistry();
    const auto ship = clientRegistry.getEntity(clientInfo.activeEntity, false);
    const auto* trHist =
        reg.valid(ship) ? reg.try_get<TransformHist>(ship) : nullptr;
    if (!aimStick || !trHist || ecs::wreck::isWreck(reg, ship)
        || renderer->getViewMode() != gfx::GameViewMode::ThirdPerson)
    {
        crosshair.reset();
        return;
    }
    ClientTransform now;
    if (!trHist->interpolate(rendertime, now, {.world = &world}))
    {
        return;
    }
    const auto shipPos = toGlobalPos(now.sectorId, now.tr.pos);
    const double size = world.getWorldShape().sectorSize;
    smath::Rect rect;
    renderer->getViewportRect(rect);
    const ui::Crosshair::View view{
        .center = glm::dvec2(renderer->getSectorOffsetX(),
                             renderer->getSectorOffsetY())
                      * size
                  + glm::dvec2(renderer->getWorldCameraPosition()),
        .half = 0.5f * glm::abs(vec2(rect.z - rect.x, rect.w - rect.y))};

    std::vector<ui::Crosshair::Target> targets;
    if (crosshair.getConfig().autoAim)
    {
        const auto* ownFaction = reg.try_get<ecs::FactionId>(ship);
        for (const auto entity :
             reg.view<ecs::EntityId, TransformHist, ecs::Collider>())
        {
            const auto* hull = reg.try_get<ecs::Hull>(entity);
            if (entity == ship
                || (hull ? hull->hp <= 0.0f
                         : !aimAtAsteroids
                               || !reg.all_of<ecs::Asteroid>(entity)))
            {
                continue;
            }
            const auto* faction = reg.try_get<ecs::FactionId>(entity);
            if (ownFaction && faction
                && ownFaction->faction != GenericHandle::Invalid()
                && ownFaction->faction == faction->faction)
            {
                continue;
            }
            const auto& hist = reg.get<TransformHist>(entity);
            ClientTransform tr;
            auto* collider = modManager->getColliderLib().getItem(
                reg.get<ecs::Collider>(entity).colliderHandle);
            if (!collider
                || !hist.interpolate(rendertime, tr, {.world = &world}))
            {
                continue;
            }
            const auto pos = toGlobalPos(tr.sectorId, tr.tr.pos);
            const auto dist = glm::abs(pos - view.center);
            if (dist.x > view.half.x || dist.y > view.half.y)
            {
                continue;
            }
            targets.push_back({.id = reg.get<ecs::EntityId>(entity),
                               .pos = pos,
                               .vel = calcVelocity(hist, tr),
                               .radius = collider->getSimpleMaxDist(),
                               .preferred = hull != nullptr});
        }
    }
    crosshair.update(shipPos,
                     smath::rotateVec2(vec2(0.0f, 1.0f), now.tr.rot),
                     *aimStick,
                     view,
                     targets,
                     dt);

    auto aim = crosshair.getPos();
    if (const auto& target = crosshair.getTarget();
        target && crosshair.getConfig().lead)
    {
        aim = ui::Crosshair::calcLead(shipPos,
                                      calcVelocity(*trHist, now),
                                      *target,
                                      getProjectileSpeed(ship));
    }
    // Relative to the sector of the ship, as the turrets need it
    thirdPersonControl.ptrPos =
        vec2(aim - toGlobalPos(now.sectorId, vec2(0.0f, 0.0f)));
}

float Model::getProjectileSpeed(game_entity ship)
{
    auto& reg = clientRegistry.getRegistry();
    const auto* hull = reg.try_get<ecs::Hull>(ship);
    float sum = 0.0f;
    int num = 0;
    for (const auto& ref : hull ? hull->modules : std::vector<ecs::ModuleRef>())
    {
        const auto entity = clientRegistry.getEntity(ref.entityId, false);
        const auto* module =
            reg.valid(entity) ? reg.try_get<ecs::Module>(entity) : nullptr;
        const auto* turret =
            module ? getTurretData(module->moduleHandle) : nullptr;
        const auto* data =
            turret ? std::get_if<gobj::mdata::Turret::ProjectileData>(
                         &turret->data)
                   : nullptr;
        if (data)
        {
            sum += data->exitSpeed;
            ++num;
        }
    }
    return num > 0 ? sum / float(num) : 0.0f;
}

bool Model::hoverCrosshairTarget()
{
    if (!crosshair.isActive())
    {
        return false;
    }
    const auto& target = crosshair.getTarget();
    setHoveredEntity(target ? target->id : ecs::EntityId::Invalid());
    return true;
}

void Model::subscribeTaskPaths()
{
    std::vector<ecs::EntityId> ships(
        selectedEntities.begin(),
        selectedEntities.begin()
            + std::min(selectedEntities.size(), taskpath::kMaxShips));
    if (ships == taskPathShips)
    {
        return;
    }
    taskPathShips = std::move(ships);
    taskPaths.keepOnly(taskPathShips);
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::SUB_TASK_PATHS, 0);
    mcomp.ser->value2b((uint16_t)taskPathShips.size());
    for (const auto& ship : taskPathShips)
    {
        mcomp.ser->object(ship);
    }
    mcomp.execute(sendQueue);
}

void Model::updateShipPanel()
{
    const bool show = gameState == ClientGameState::GameLoop
                      && renderer->getViewMode() == gfx::GameViewMode::Map
                      && selectedEntities.size() == 1
                      && shipPanel.isShip(selectedEntities[0]);
    const auto ship = show ? selectedEntities[0] : ecs::EntityId::Invalid();
    if (!show || ship != shipPanel.getShip())
    {
        // They belong to the last ship
        userInterface->shipTaskHide();
        userInterface->collectFilterHide();
    }
    shipPanel.setShip(ship);
    if (!show)
    {
        userInterface->shipInfoHide();
        return;
    }
    constexpr long interval = 250000;  // [us], as syncShownEntities
    if (shipPanel.takeUpdate() || frametime - lastShipPanelUpdate > interval)
    {
        lastShipPanelUpdate = frametime;
        userInterface->setShipInfo(
            shipPanel.describe(*modManager, clientInfo.hFaction));
        userInterface->setCollectFilter(
            shipPanel.describeFilter(*modManager, clientInfo.hFaction));
    }
    userInterface->shipInfoShow();
}

const ecs::Asteroid* Model::findAsteroid(const ecs::EntityId& id)
{
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(id, false);
    return reg.valid(entity) ? reg.try_get<ecs::Asteroid>(entity) : nullptr;
}

bool Model::isWreck(const ecs::EntityId& id)
{
    return objectinfo::findWreck(clientRegistry.getRegistry(),
                                 clientRegistry.getEntity(id, false));
}

const opool::ItemClient* Model::getSelectedItem()
{
    const auto* sector =
        selectedItem ? world.getSector(selectedItem->sectorId) : nullptr;
    return sector ? sector->items.find(selectedItem->handle) : nullptr;
}

void Model::selectItem(const SelectedItem& item)
{
    clearSelectedEntities();
    clearClickedEntity();
    selectedItem = item;
}

void Model::updateObjectInfo()
{
    constexpr long interval = 250000;  // [us]
    const auto* item = getSelectedItem();
    if (!item)
    {
        selectedItem.reset();  // collected, or too far away
    }
    const bool canShow = gameState == ClientGameState::GameLoop
                         && renderer->getViewMode() == gfx::GameViewMode::Map;
    const auto objectId = canShow && selectedEntities.size() == 1
                                  && (findAsteroid(selectedEntities[0])
                                      || isWreck(selectedEntities[0]))
                              ? selectedEntities[0]
                              : ecs::EntityId::Invalid();
    if (!canShow || (!item && objectId == ecs::EntityId::Invalid()))
    {
        shownObject = ecs::EntityId::Invalid();
        shownItem.reset();
        userInterface->setObjectInfo(std::nullopt);
        return;
    }
    if (objectId == shownObject && selectedItem == shownItem
        && frametime - lastObjectInfoUpdate < interval)
    {
        return;
    }
    shownObject = objectId;
    shownItem = selectedItem;
    lastObjectInfoUpdate = frametime;
    if (item)
    {
        userInterface->setObjectInfo(objectinfo::getItemInfo(
            *modManager, itemIcons, item->item, item->quantity));
    }
    else if (const auto* asteroid = findAsteroid(objectId))
    {
        userInterface->setObjectInfo(
            objectinfo::getAsteroidInfo(*modManager, itemIcons, *asteroid));
    }
    else
    {
        userInterface->setObjectInfo(objectinfo::getWreckInfo(
            clientRegistry.getRegistry(),
            *modManager,
            itemIcons,
            clientRegistry.getEntity(objectId, false)));
    }
}

vector<ecs::EntityId> Model::findSelectedWith(def::DamageType type,
                                              def::DroneType drones)
{
    vector<ecs::EntityId> ships;
    std::ranges::copy_if(
        selectedEntities,
        std::back_inserter(ships),
        [&](const ecs::EntityId& id)
        {
            return objectinfo::hasTurret(clientRegistry, *modManager, id, type)
                   || objectinfo::hasDrones(
                       clientRegistry, *modManager, id, drones);
        });
    return ships;
}

vector<ecs::EntityId>
Model::findHelpers(const ecs::EntityId& target,
                   const std::function<bool(const ecs::EntityId&)>& canHelp)
{
    auto& reg = clientRegistry.getRegistry();
    const auto findFaction = [&](const ecs::EntityId& id)
    {
        const auto entity = clientRegistry.getEntity(id, false);
        return reg.valid(entity) ? ecs::getFaction(reg, entity)
                                 : GenericHandle::Invalid();
    };
    vector<ecs::EntityId> ships;
    std::ranges::copy_if(selectedEntities,
                         std::back_inserter(ships),
                         [&](const ecs::EntityId& id)
                         {
                             return id != target
                                    && ecs::isFriendly(findFaction(id),
                                                       findFaction(target))
                                    && canHelp(id);
                         });
    return ships;
}

void Model::drawTaskPaths(gfx::RenderEngine& renderer)
{
    // The server only sends the positions of entities in the visible area
    constexpr long maxAge = 2 * TIM_1S;
    taskPaths.draw(
        renderer,
        world,
        taskPathShips,
        [this](const ecs::EntityId& id,
               long time) -> std::optional<def::SectorCoords>
        {
            auto& reg = clientRegistry.getRegistry();
            const auto entity = clientRegistry.getEntity(id, false);
            const auto* hist = reg.valid(entity)
                                   ? reg.try_get<TransformHist>(entity)
                                   : nullptr;
            ClientTransform tr;
            // As drawMapIcons
            if (!hist || time - hist->newestTime() > maxAge
                || (!hist->interpolate(rendertime, tr, {.world = &world})
                    && !hist->interpolate(
                        rendertime, tr, {.world = &world}, true)))
            {
                return std::nullopt;
            }
            return def::SectorCoords{.pos = world.idToSectorCoords(tr.sectorId),
                                     .sectorPos = tr.tr.pos};
        });
}

void Model::drawSelection(gfx::RenderEngine& renderer)
{
    for (const auto& entityId : selectedEntities)
    {
        drawSelectionFrame(renderer, entityId, true);
    }
    if (hoveredEntity != ecs::EntityId::Invalid() && !isSelected(hoveredEntity))
    {
        drawSelectionFrame(renderer, hoveredEntity, false);
    }
    drawSelectedItem(renderer);
}

constexpr uint32_t kObjectFrameColor = 0xffffc400;  // as the UI
constexpr uint32_t kObjectHoverColor = 0x80ffc400;

void Model::drawSelectedItem(gfx::RenderEngine& renderer)
{
    constexpr float kMargin = 3.0f;  // [px]
    const auto* item = getSelectedItem();
    opool::vec2Mixer posMix;
    if (!item || !shouldDrawRealtime(renderer)
        || !world.getSector(selectedItem->sectorId)
                ->items.interpolate(*item, rendertime, posMix))
    {
        return;
    }
    const float px = 1.0f / renderer.getWorldZoom();
    renderer.drawShapeRectangle(
        world.getWorldPosSectorOffset(selectedItem->sectorId,
                                      renderer.getSectorOffsetX(),
                                      renderer.getSectorOffsetY())
            + posMix.pos,
        2.0f * (opool::Item::HalfSize + vec2(kMargin * px)),
        kObjectFrameColor,
        1.5f * px);
}

void Model::drawAsteroidFrame(gfx::RenderEngine& renderer,
                              game_entity entity,
                              bool selected)
{
    constexpr float kMargin = 4.0f;  // [px]
    auto& reg = clientRegistry.getRegistry();
    const auto* trHist = reg.try_get<TransformHist>(entity);
    const auto* coll = reg.try_get<ecs::Collider>(entity);
    const auto* collider =
        coll ? modManager->getColliderLib().getItem(coll->colliderHandle)
             : nullptr;
    ClientTransform clitr;
    if (!trHist || !collider || !shouldDrawRealtime(renderer)
        || !trHist->interpolate(rendertime, clitr, {.world = &world}))
    {
        return;
    }
    const float px = 1.0f / renderer.getWorldZoom();
    renderer.drawShapeRectangle(
        world.getWorldPosSectorOffset(clitr.sectorId,
                                      renderer.getSectorOffsetX(),
                                      renderer.getSectorOffsetY())
            + clitr.tr.pos,
        vec2(2.0f * (collider->getSimpleMaxDist() + kMargin * px)),
        selected ? kObjectFrameColor : kObjectHoverColor,
        1.5f * px);
}

void Model::drawSelectionFrame(gfx::RenderEngine& renderer,
                               ecs::EntityId entityId,
                               bool selected)
{
    if (renderer.getViewMode() == gfx::GameViewMode::ThirdPerson
        && entityId == clientInfo.activeEntity)
    {
        return;  // would always be around the own ship
    }
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(entityId, false);
    if (!reg.valid(entity))
    {
        return;
    }
    if (reg.all_of<ecs::Asteroid>(entity))
    {
        drawAsteroidFrame(renderer, entity, selected);
        return;
    }
    const auto* trHist = reg.try_get<TransformHist>(entity);
    const auto* hull = reg.try_get<ecs::Hull>(entity);
    const auto* mapIcon = reg.try_get<ecs::MapIcon>(entity);
    if (!trHist || !hull || !mapIcon)
    {
        return;
    }
    const bool realtime = shouldDrawRealtime(renderer);
    ClientTransform clitr;
    if (!trHist->interpolate(rendertime, clitr, {.world = &world})
        && (realtime
            || !trHist->interpolate(
                rendertime, clitr, {.world = &world}, true)))
    {
        return;
    }
    const auto* icon = modManager->getMapIconLib().getItem(
        gobj::MapIconHandle(mapIcon->mapIconHandle));
    if (!icon)
    {
        return;
    }

    // Square which does not change when the ship turns
    float size = std::max(icon->size.x, icon->size.y) / renderer.getWorldZoom();
    if (realtime)
    {
        const auto* coll = reg.try_get<ecs::Collider>(entity);
        auto* collider =
            coll ? modManager->getColliderLib().getItem(coll->colliderHandle)
                 : nullptr;
        if (!collider)
        {
            return;
        }
        size = 2.0f * collider->getSimpleMaxDist();
    }

    const auto* hullData =
        modManager->getHullLib().getItem(gobj::HullHandle(hull->hullHandle));
    const auto part = [](float value, float max)
    { return max > 0.0f ? std::clamp(value / max, 0.0f, 1.0f) : 0.0f; };
    const auto* faction = reg.try_get<ecs::FactionId>(entity);
    const auto* wreck = objectinfo::findWreck(reg, entity);
    const mod::MappedTexture* texture =
        modManager->getResourceMap().getMappedTexture(
            *(mod::MappedTextureHandle*)&icon->texHandle);
    renderer.drawSelectionFrame(
        {.pos = world.getWorldPosSectorOffset(clitr.sectorId,
                                              renderer.getSectorOffsetX(),
                                              renderer.getSectorOffsetY())
                + clitr.tr.pos,
         .size = vec2(size, size),
         .colorABGR = factionColTest(faction ? faction->faction
                                             : GenericHandle::Invalid()),
         .selected = selected,
         .hull = wreck      ? wreck->getHealth()
                 : hullData ? part(hull->hp, hullData->hullpoints)
                            : 1.0f,
         .shield = !wreck && hullData && hullData->shieldpoints > 0.0f
                       ? part(hull->shield, hullData->shieldpoints)
                       : -1.0f,
         .icon = texture ? texture->texHandle : gfx::TextureHandle::Invalid()});
}

void Model::drawMapIcons(gfx::RenderEngine& renderer,
                         const vector<RealtimeDrawBounds>& drawBounds)
{
    float zoom = renderer.getWorldZoom();
    auto& reg = clientRegistry.getRegistry();
    reg.view<ecs::EntityId, TransformHist, ecs::MapIcon>().each(
        [this, &renderer, &reg, &drawBounds, zoom](game_entity entity,
                                                   ecs::EntityId entityId,
                                                   TransformHist& tr,
                                                   ecs::MapIcon& mapIcon)
        {
            const auto* faction = reg.try_get<ecs::FactionId>(entity);
            if (!faction && !ecs::wreck::isWreck(reg, entity))
            {
                return;
            }
            ClientTransform clitr;
            if (!tr.interpolate(rendertime, clitr, {.world = &world})
                && !tr.interpolate(rendertime, clitr, {.world = &world}, true))
            {
                return;
            }
            // Check if in any visible sector
            for (auto& bounds : drawBounds)
            {
                if (bounds.sectorId != clitr.sectorId)
                {
                    continue;
                }
                if (bounds.aabb.containsPoint(clitr.tr.pos))
                {
                    auto* mapIconItem = modManager->getMapIconLib().getItem(
                        gobj::MapIconHandle(mapIcon.mapIconHandle));
                    if (mapIconItem)
                    {
                        glm::vec2 worldPos = world.getWorldPosSectorOffset(
                                                 clitr.sectorId,
                                                 renderer.getSectorOffsetX(),
                                                 renderer.getSectorOffsetY())
                                             + clitr.tr.pos;
                        mod::MappedTextureHandle mTexHandle =
                            *(mod::MappedTextureHandle*)&mapIconItem->texHandle;
                        const mod::MappedTexture* mappedTexture =
                            modManager->getResourceMap().getMappedTexture(
                                mTexHandle);
                        gfx::TextureHandle texHandle =
                            gfx::TextureHandle::Invalid();
                        if (mappedTexture)
                        {
                            texHandle = mappedTexture->texHandle;
                        }
                        renderer.queueTexRect(
                            worldPos,
                            glm::vec2(mapIconItem->size.x / zoom,
                                      mapIconItem->size.y / zoom),
                            texHandle,
                            clitr.tr.rot,
                            gfx::RenderEngine::zIdxMapIconHull,
                            faction ? factionColTest(faction->faction)
                                    : 0xff606060);  // wreck
                    }
                }
                break;
            }
        });
}

void Model::drawRealtime(gfx::RenderEngine& renderer,
                         const vector<RealtimeDrawBounds>& bounds)
{
    drawRealtimeThrusterFire(renderer, bounds);
    drawRealtimeShips(renderer, bounds);
    drawRealtimeAsteroids(renderer, bounds);
    drawRealtimeDrones(renderer, bounds);
    drawRealtimeProjectiles(renderer, bounds);
    drawRealtimeBeams(renderer, bounds);
    drawRealtimeItems(renderer, bounds);
    if (overlays & dbgdraw::Colliders)
    {
        drawColliders(renderer, bounds);
    }
    if (overlays & dbgdraw::TurretAngles)
    {
        drawTurretAngles(renderer, bounds);
    }
    if (overlays & dbgdraw::ServerOverlays)
    {
        debugOverlay.draw(renderer, world, rendertime, overlays);
    }
}

void Model::createDrawBounds(vector<RealtimeDrawBounds>& bounds, bool realtime)
{
    const auto& viewRect = clientInfo.clientViewRect;
    const auto& tl = viewRect.tl;
    const auto& br = viewRect.br;
    const float halfSize = world.getWorldShape().sectorSize / 2.0f;
    for (uint32_t secX = tl.pos.x; secX <= br.pos.x; ++secX)
    {
        for (uint32_t secY = tl.pos.y; secY <= br.pos.y; ++secY)
        {
            auto sector = world.getSectorByCoords(secX, secY);
            if (sector)
            {
                if (realtime && !sectorActive(sector->getId()))
                {
                    continue;
                }
                const vec2 lower(
                    (secX == tl.pos.x) ? tl.sectorPos.x : -halfSize,
                    (secY == tl.pos.y) ? tl.sectorPos.y : -halfSize);
                const vec2 upper((secX == br.pos.x) ? br.sectorPos.x : halfSize,
                                 (secY == br.pos.y) ? br.sectorPos.y
                                                    : halfSize);
                bounds.push_back({.sectorId = sector->getId(),
                                  .aabb = {.lower = lower, .upper = upper}});
            }
        }
    }
}

void Model::shutdownLocalServer()
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::SHUTDOWN, 0);
    mcomp.execute(sendQueue);
}

void Model::reset()
{
    clientRegistry.clearSession();
    clearSelectedEntities();
    debugOverlay.clear();
    taskPaths.clear();
    taskPathShips.clear();
    shipPanel.clear();
    activeSectors.clear();
    loadWorldSequence.reset();
    net::CmdQueueData sendData;
    while (sendQueue.try_dequeue(sendData))
    {
    }
    frametime = 0U;
    rendertime = 0U;
    lastTSync = 0U;
    lastFastCliServ = 0U;
    lastReqAllComponents = 0U;
    timeSyncData.serverLatency = 0U;
    timeSyncData.serverOffset = 0U;
    timeSyncData.synced = false;
    timeSyncData.waiting = false;
    timeSyncData.cnt = 0;
    eventQueue.clear();
    stopSfx();
    particles.clear();
    thrusterFire.clear();
    effects.clear();
    beamTargets.clear();
    shipExplosions.clear();
    crosshair.reset();
    clearHoveredEntity();
    clearClickedEntity();
    thirdPersonControl = {};
    wasThirdPerson = false;
    lastParticleTime = 0;
    cameraFollow.reset();
    for (uint32_t i = 0; i < world.getSectorCount(); ++i)
    {
        auto* sector = world.getSector(i);
        sector->projectiles.clear();
        sector->beams.clear();
        sector->items.clear();
    }
}

void Model::drawRealtimeShips(gfx::RenderEngine& renderer,
                              const vector<RealtimeDrawBounds>& drawBounds)
{
    auto& reg = clientRegistry.getRegistry();
    reg.view<ecs::EntityId,
             TransformHist,
             ecs::Textures,
             ecs::Hull,
             ecs::Collider>()
        .each(
            [this, &renderer, &reg, &drawBounds](game_entity entity,
                                                 ecs::EntityId entityId,
                                                 TransformHist& tr,
                                                 ecs::Textures& textures,
                                                 ecs::Hull& hull,
                                                 ecs::Collider& coll)
            {
                sphyc::ClientTransform clitr;
                if (!tr.interpolate(rendertime, clitr, {.world = &world}))
                {
                    return;
                }
                const auto& trInt = clitr.tr;
                // Check if in any visible sector
                for (auto& bounds : drawBounds)
                {
                    if (bounds.sectorId != clitr.sectorId)
                    {
                        continue;
                    }
                    // Check if collider intersects view rect
                    auto collider = modManager->getColliderLib().getItem(
                        coll.colliderHandle);
                    if (!collider)
                    {
                        break;
                    }
                    const float centerDist = collider->getSimpleMaxDist();
                    const vec2 centerDistVec = vec2(centerDist, centerDist);
                    const con::AABB aabb{.lower = trInt.pos - centerDistVec,
                                         .upper = trInt.pos + centerDistVec};
                    if (!bounds.aabb.overlaps(aabb))
                    {
                        break;
                    }
                    // Do additional fine grained check
                    std::vector<vec2> w1;
                    sat2d::translateVertices(
                        collider->vertices, w1, trInt.pos, trInt.rot);
                    con::AABB fineAabb = ecs::calculateAABB(
                        trInt,
                        ecs::TransformCache{.c = cosf(trInt.rot),
                                            .s = sinf(trInt.rot)},
                        collider);
                    if (!bounds.aabb.overlaps(fineAabb))
                    {
                        break;
                    }
                    // draw Ship
                    glm::vec2 worldPos = world.getWorldPosSectorOffset(
                                             clitr.sectorId,
                                             renderer.getSectorOffsetX(),
                                             renderer.getSectorOffsetY())
                                         + trInt.pos;
                    const auto* hullData = modManager->getHullLib().getItem(
                        gobj::HullHandle(hull.hullHandle));
                    const float damage =
                        hullData && hullData->hullpoints > 0.0f
                            ? std::clamp(1.0f - hull.hp / hullData->hullpoints,
                                         0.0f,
                                         1.0f)
                            : 0.0f;
                    float cold = -1.0f;
                    float removed = 0.0f;
                    if (ecs::wreck::isWreck(reg, entity))
                    {
                        if (const auto* wreck = reg.try_get<ecs::Wreck>(entity))
                        {
                            removed = 1.0f - wreck->getHealth();
                        }
                        if (removed >= 1.0f)
                        {
                            break;  // broken up, the server removes it soon
                        }
                        // Cold after a part of its life
                        constexpr float burning = 0.6f;
                        const auto* life = reg.try_get<ecs::Lifetime>(entity);
                        cold = life ? std::min(1.0f, life->getAge() / burning)
                                    : 1.0f;
                    }
                    drawModuleTextures(renderer,
                                       trInt,
                                       gfx::RenderEngine::zIdxShipHull,
                                       hull,
                                       worldPos,
                                       damage,
                                       cold,
                                       removed);
                    const ShipLook look{.damage =
                                            cold < 0.0f ? damage : 1.0f + cold,
                                        .removed = removed,
                                        .id = entityId.index};
                    drawTextures(renderer,
                                 textures.texturesHandle,
                                 trInt.rot,
                                 gfx::RenderEngine::zIdxShipHull,
                                 worldPos,
                                 &look);
                    if (hullData)
                    {
                        drawFactionLogos(renderer,
                                         *hullData,
                                         ecs::getFaction(reg, entity),
                                         trInt.rot,
                                         worldPos,
                                         look);
                    }
                    break;
                }
            });
}

// void Model::drawRealtimeStations(gfx::RenderEngine& renderer,
//                                  const vector<RealtimeDrawBounds>&
//                                  drawBounds)
// {
//     auto& reg = clientRegistry.getRegistry();
//     reg.view<ecs::Transform, ecs::SectorId, ecs::Station>().each(
//         [this, &renderer, &viewRect, &reg, activeSectorId](
//             ecs::Transform& transform,
//             ecs::SectorId& sectorId,
//             ecs::Station& station)
//         {
//             bool sectorFilter = activeSectorId ==
//             world::INVALID_SECTOR_ID
//                                 || sectorId.id == activeSectorId;
//             if (sectorFilter)
//             {
//                 glm::vec2 sectorOffset =
//                     world.getWorldPosSectorOffset(sectorId.id,
//                                                   renderer.getSectorOffsetX(),
//                                                   renderer.getSectorOffsetY());
//                 if (smath::pointInsideRect(sectorOffset + transform.pos,
//                                            viewRect))
//                 {
//                     drawStationTextures(
//                         renderer, transform, station, sectorOffset);
//                 }
//             }
//         });
// }

void Model::drawRealtimeAsteroids(gfx::RenderEngine& renderer,
                                  const vector<RealtimeDrawBounds>& drawBounds)
{
    auto& reg = clientRegistry.getRegistry();
    reg.view<TransformHist,
             ecs::SectorId,
             ecs::Asteroid,
             ecs::Textures,
             ecs::Collider>()
        .each(
            [this, &renderer, &reg, &drawBounds](TransformHist& tr,
                                                 ecs::SectorId& sectorId,
                                                 ecs::Asteroid& asteroid,
                                                 ecs::Textures& textures,
                                                 ecs::Collider& coll)
            {
                // Check if in any visible sector
                for (auto& bounds : drawBounds)
                {
                    if (bounds.sectorId != sectorId.id)
                    {
                        continue;
                    }
                    // Check if collider intersects view rect
                    auto collider = modManager->getColliderLib().getItem(
                        coll.colliderHandle);
                    if (!collider)
                    {
                        break;
                    }
                    const float centerDist = collider->getSimpleMaxDist();
                    const vec2 centerDistVec = vec2(centerDist, centerDist);
                    sphyc::ClientTransform clitr;
                    if (tr.interpolate(rendertime, clitr, {.world = &world}))
                    {
                        const auto& trInt = clitr.tr;
                        const con::AABB aabb{.lower = trInt.pos - centerDistVec,
                                             .upper =
                                                 trInt.pos + centerDistVec};
                        if (!bounds.aabb.overlaps(aabb))
                        {
                            break;
                        }
                        // Do additional fine grained check
                        std::vector<vec2> w1;
                        sat2d::translateVertices(
                            collider->vertices, w1, trInt.pos, trInt.rot);
                        con::AABB fineAabb = ecs::calculateAABB(
                            trInt,
                            ecs::TransformCache{.c = cosf(trInt.rot),
                                                .s = sinf(trInt.rot)},
                            collider);
                        if (!bounds.aabb.overlaps(fineAabb))
                        {
                            break;
                        }
                        glm::vec2 worldPos = world.getWorldPosSectorOffset(
                                                 sectorId.id,
                                                 renderer.getSectorOffsetX(),
                                                 renderer.getSectorOffsetY())
                                             + trInt.pos;
                        drawTextures(renderer,
                                     textures,
                                     trInt.rot,
                                     gfx::RenderEngine::zIdxAsteroid,
                                     worldPos);
                    }
                    break;
                }
            });
}

void Model::drawRealtimeItems(gfx::RenderEngine& renderer,
                              const vector<RealtimeDrawBounds>& drawBounds)
{
    for (auto& bound : drawBounds)
    {
        auto sector = world.getSector(bound.sectorId);
        if (!sector)
        {
            continue;
        }
        const con::AABB visibleBounds = {
            .lower = bound.aabb.lower - vec2(100.0f, 100.0f),
            .upper = bound.aabb.upper + vec2(100.0f, 100.0f),
        };
        sector->items.visit(
            [&renderer, &visibleBounds, this, &bound, sector](
                const GenericHandle32&, const opool::ItemClient& item)
            {
                opool::vec2Mixer posMix;
                if (sector->items.interpolate(item, rendertime, posMix)
                    && visibleBounds.containsPoint(posMix.pos))
                {
                    auto itemData = modManager->getItemLib().getItem(item.item);
                    if (itemData)
                    {
                        glm::vec2 worldPos = world.getWorldPosSectorOffset(
                                                 bound.sectorId,
                                                 renderer.getSectorOffsetX(),
                                                 renderer.getSectorOffsetY())
                                             + posMix.pos;
                        drawTexture(renderer,
                                    itemData->worldTexture,
                                    item.rot,
                                    2.0f * opool::Item::HalfSize,
                                    gfx::RenderEngine::zIdxItem,
                                    worldPos);
                    }
                }
                return true;
            });
    }
}

void Model::drawRealtimeDrones(gfx::RenderEngine& renderer,
                               const vector<RealtimeDrawBounds>& drawBounds)
{
    // In the hangar of a ship, below its hull and all of its modules
    for (const auto& bound : drawBounds)
    {
        auto* sector = world.getSector(bound.sectorId);
        if (!sector)
        {
            continue;
        }
        const con::AABB visibleBounds = {
            .lower = bound.aabb.lower - vec2(20.0f, 20.0f),
            .upper = bound.aabb.upper + vec2(20.0f, 20.0f),
        };
        const vec2 offset =
            world.getWorldPosSectorOffset(bound.sectorId,
                                          renderer.getSectorOffsetX(),
                                          renderer.getSectorOffsetY());
        sector->drones.visit(
            [&](const GenericHandle32& handle, const opool::DroneClient& drone)
            {
                opool::DroneMixer mix;
                const auto* data =
                    modManager->getDroneLib().getItem(drone.type);
                if (data && sector->drones.interpolate(drone, rendertime, mix)
                    && visibleBounds.containsPoint(mix.pos))
                {
                    drawTextures(
                        renderer,
                        mod::getDroneTextures(*modManager, *data, drone.race),
                        mix.rot,
                        mix.below ? gfx::RenderEngine::zIdxDroneBelow
                                  : gfx::RenderEngine::zIdxDrone,
                        offset + mix.pos);
                    if (mix.welds)
                    {
                        const vec2 front =
                            smath::rotateVec2(vec2(0.0f, 1.0f), mix.rot);
                        renderer.drawWeld(offset + mix.pos
                                              + data->radius * front,
                                          -front,
                                          handle.idx);
                    }
                }
                return true;
            });
    }
}

void Model::drawRealtimeProjectiles(
    gfx::RenderEngine& renderer,
    const vector<RealtimeDrawBounds>& drawBounds)
{
    for (auto& bound : drawBounds)
    {
        auto sector = world.getSector(bound.sectorId);
        if (!sector)
        {
            continue;
        }
        const con::AABB visibleBounds = {
            .lower = bound.aabb.lower - vec2(100.0f, 100.0f),
            .upper = bound.aabb.upper + vec2(100.0f, 100.0f),
        };
        sector->projectiles.visit(
            [&renderer, &visibleBounds, this, &bound, sector](
                const GenericHandle32&, const opool::ProjClient& proj)
            {
                opool::vec2Mixer posMix;
                if (sector->projectiles.interpolate(proj, rendertime, posMix)
                    && visibleBounds.containsPoint(posMix.pos))
                {
                    auto projectile =
                        modManager->getProjectileLib().getItem(proj.proj);
                    if (projectile)
                    {
                        glm::vec2 worldPos = world.getWorldPosSectorOffset(
                                                 bound.sectorId,
                                                 renderer.getSectorOffsetX(),
                                                 renderer.getSectorOffsetY())
                                             + posMix.pos;
                        drawTextures(renderer,
                                     projectile->textures,
                                     proj.rot,
                                     gfx::RenderEngine::zIdxProjectile,
                                     worldPos);
                    }
                }
                return true;
            });
    }
}

void Model::drawRealtimeThrusterFire(
    gfx::RenderEngine& renderer,
    const vector<RealtimeDrawBounds>& drawBounds)
{
    const long elapsed = rendertime - lastParticleTime;
    lastParticleTime = rendertime;
    if (elapsed < 0 || elapsed > TIM_1S / 2)
    {
        // First frame, or the ships were not drawn for some time
        particles.clear();
        thrusterFire.clear();
        effects.clear();
        effectsDt = 0.0f;
        return;
    }
    const float dt = float(elapsed) / float(TIM_1S);
    particles.update(dt);
    effects.update(dt);
    effectsDt = dt;

    // Fire is visible before the ship is, and it should already burn then
    constexpr float margin = 60.0f;
    auto& reg = clientRegistry.getRegistry();
    reg.view<TransformHist, ThrustHist, ecs::PhyThrust, ecs::Hull>().each(
        [&](const TransformHist& trHist,
            const ThrustHist& thrustHist,
            const ecs::PhyThrust& phyThrust,
            const ecs::Hull& hull)
        {
            ClientTransform clitr;
            if (!trHist.interpolate(rendertime, clitr, {.world = &world}))
            {
                return;
            }
            const bool visible = std::ranges::any_of(
                drawBounds,
                [&](const RealtimeDrawBounds& bounds)
                {
                    return bounds.sectorId == clitr.sectorId
                           && con::AABB{.lower = bounds.aabb.lower - margin,
                                        .upper = bounds.aabb.upper + margin}
                                  .containsPoint(clitr.tr.pos);
                });
            if (!visible)
            {
                return;
            }
            ClientThrust thrust{vec2(0.0f)};
            thrustHist.interpolate(rendertime, thrust, {});
            updateThrusterFire(hull,
                               phyThrust,
                               thrust.thrust,
                               clitr,
                               dt,
                               renderer.getWorldZoom());
        });
    thrusterFire.endFrame();

    const double sectorSize = world.getWorldShape().sectorSize;
    const glm::dvec2 origin(renderer.getSectorOffsetX() * sectorSize,
                            renderer.getSectorOffsetY() * sectorSize);
    renderer.drawParticles(particles.createInstances(origin));
    renderer.drawEffects(effects.createInstances(origin));
}

void Model::updateThrusterFire(const ecs::Hull& hull,
                               const ecs::PhyThrust& phyThrust,
                               const vec2& thrust,
                               const ClientTransform& transform,
                               float dt,
                               float zoom)
{
    visitThrusters(hull,
                   phyThrust,
                   thrust,
                   [&](const ActiveThruster& thruster)
                   {
                       const float rot = transform.tr.rot + thruster.rot;
                       const vec2 pos =
                           transform.tr.pos
                           + smath::rotateVec2(thruster.pos, transform.tr.rot);
                       const float width = thruster.fire.width * thruster.scale;
                       thrusterFire.update(
                           (uint64_t(thruster.nozzle) << 32)
                               | entt::to_integral(thruster.entity),
                           {.pos = toGlobalPos(transform.sectorId, pos),
                            .dir = smath::rotateVec2(vec2(0.0f, -1.0f), rot),
                            .width = width,
                            .length = thruster.fire.length * thruster.scale,
                            .colorABGR = thruster.fire.color,
                            .thrust = thruster.level},
                           dt,
                           width * zoom / 6.0f,
                           particles);
                   });
}

void Model::drawRealtimeBeams(gfx::RenderEngine& renderer,
                              const vector<RealtimeDrawBounds>& drawBounds)
{
    for (auto& bound : drawBounds)
    {
        auto sector = world.getSector(bound.sectorId);
        if (!sector)
        {
            continue;
        }
        const con::AABB visibleBounds = {
            .lower = bound.aabb.lower - vec2(100.0f, 100.0f),
            .upper = bound.aabb.upper + vec2(100.0f, 100.0f),
        };
        sector->beams.visit(
            [&renderer, &visibleBounds, this, &bound, sector](
                const GenericHandle32& handle, const opool::BeamClient& beam)
            {
                opool::LineMixer lineMix;
                if (sector->beams.interpolate(beam, rendertime, lineMix))
                {
                    const vec2 pos1 = lineMix.pos1;
                    const vec2 pos2 = lineMix.pos2;
                    const vec2 aa = vec2(std::min(pos1.x, pos2.x),
                                         std::min(pos1.y, pos2.y));
                    const vec2 bb = vec2(std::max(pos1.x, pos2.x),
                                         std::max(pos1.y, pos2.y));
                    const con::AABB beamAabb = {.lower = aa, .upper = bb};
                    if (visibleBounds.overlaps(beamAabb))
                    {
                        auto beamD =
                            modManager->getBeamLib().getItem(beam.beam);
                        if (beamD)
                        {
                            glm::vec2 worldPosOffset =
                                world.getWorldPosSectorOffset(
                                    bound.sectorId,
                                    renderer.getSectorOffsetX(),
                                    renderer.getSectorOffsetY());
                            // Beams without a hit have the full range
                            const bool hit = glm::distance(pos1, pos2)
                                             < 0.98f * beamD->range;
                            renderer.drawBeam(worldPosOffset + pos1,
                                              worldPosOffset + pos2,
                                              beamD->color,
                                              beamD->width,
                                              hit,
                                              handle.idx);
                            if (hit
                                && beamD->damageType
                                       != def::DamageType::Collector)
                            {
                                drawBeamImpact(*beamD,
                                               bound.sectorId,
                                               handle,
                                               pos1,
                                               pos2,
                                               renderer.getWorldZoom());
                            }
                        }
                    }
                }
                return true;
            });
    }
}

void Model::drawBeamImpact(const gobj::Beam& beam,
                           uint32_t sectorId,
                           const GenericHandle32& handle,
                           const vec2& start,
                           const vec2& end,
                           float zoom)
{
    const auto it = beamTargets.find({sectorId, handle.idx, handle.gen});
    const auto target =
        it != beamTargets.end() ? it->second : ecs::EntityId::Invalid();
    const vec2 dir = (end - start) / std::max(glm::distance(start, end), 1e-3f);
    auto hit = createImpact(target, toGlobalPos(sectorId, end), dir);
    hit.size = std::sqrt(std::max(beam.width, 0.05f) / 0.7f);
    // The color of the beam, but glowing
    hit.colorABGR = beam.color | 0xff202020;
    impactFx.beam(hit, effectsDt, hit.size * zoom / 4.0f, effects);
}

void Model::drawColliders(gfx::RenderEngine& renderer,
                          const vector<RealtimeDrawBounds>& drawBounds)
{
    constexpr uint32_t color = 0xa000ff00;
    const float px = 1.0f / renderer.getWorldZoom();
    auto& reg = clientRegistry.getRegistry();
    reg.view<TransformHist, ecs::Collider>().each(
        [&](const TransformHist& trHist, const ecs::Collider& coll)
        {
            auto* collider =
                modManager->getColliderLib().getItem(coll.colliderHandle);
            ClientTransform clitr;
            if (!collider || collider->vertices.empty()
                || !trHist.interpolate(rendertime, clitr, {.world = &world}))
            {
                return;
            }
            const auto& tr = clitr.tr;
            const con::AABB aabb = ecs::calculateAABB(
                tr, {.c = cosf(tr.rot), .s = sinf(tr.rot)}, collider);
            if (std::none_of(drawBounds.begin(),
                             drawBounds.end(),
                             [&](const RealtimeDrawBounds& bounds)
                             {
                                 return bounds.sectorId == clitr.sectorId
                                        && bounds.aabb.overlaps(aabb);
                             }))
            {
                return;
            }
            const vec2 pos =
                world.getWorldPosSectorOffset(clitr.sectorId,
                                              renderer.getSectorOffsetX(),
                                              renderer.getSectorOffsetY())
                + tr.pos;
            std::vector<vec2> verts;
            for (const auto& part : collider->parts)
            {
                sat2d::translateVertices(part, verts, pos, tr.rot);
                for (size_t i = 0; i < verts.size(); ++i)
                {
                    renderer.drawLine(
                        verts[i], verts[(i + 1) % verts.size()], color, px);
                }
            }
        });
    for (const auto& bounds : drawBounds)
    {
        auto* sector = world.getSector(bounds.sectorId);
        if (!sector)
        {
            continue;
        }
        const vec2 offs =
            world.getWorldPosSectorOffset(bounds.sectorId,
                                          renderer.getSectorOffsetX(),
                                          renderer.getSectorOffsetY());
        sector->items.visit(
            [&](const GenericHandle32&, const opool::ItemClient& item)
            {
                opool::vec2Mixer posMix;
                if (sector->items.interpolate(item, rendertime, posMix)
                    && bounds.aabb.containsPoint(posMix.pos))
                {
                    renderer.drawShapeRectangle(offs + posMix.pos,
                                                2.0f * opool::Item::HalfSize,
                                                color,
                                                px);
                }
                return true;
            });
    }
}

void Model::drawTurretAngles(gfx::RenderEngine& renderer,
                             const vector<RealtimeDrawBounds>& drawBounds)
{
    constexpr uint32_t colorCircle = 0x80ffffff;
    constexpr uint32_t colorCenter = 0xc000ff00;
    constexpr uint32_t colorLimit = 0xc00080ff;
    constexpr float minRadius = 2.5f;
    const float px = 1.0f / renderer.getWorldZoom();
    auto& reg = clientRegistry.getRegistry();
    reg.view<TransformHist, ecs::Hull, ecs::Collider>().each(
        [&](const TransformHist& trHist,
            const ecs::Hull& hull,
            const ecs::Collider& coll)
        {
            auto* collider =
                modManager->getColliderLib().getItem(coll.colliderHandle);
            ClientTransform clitr;
            if (!collider
                || !trHist.interpolate(rendertime, clitr, {.world = &world}))
            {
                return;
            }
            const auto& tr = clitr.tr;
            const float maxDist = collider->getSimpleMaxDist();
            const con::AABB aabb{.lower = tr.pos - vec2(maxDist, maxDist),
                                 .upper = tr.pos + vec2(maxDist, maxDist)};
            if (std::none_of(drawBounds.begin(),
                             drawBounds.end(),
                             [&](const RealtimeDrawBounds& bounds)
                             {
                                 return bounds.sectorId == clitr.sectorId
                                        && bounds.aabb.overlaps(aabb);
                             }))
            {
                return;
            }
            const vec2 shipPos =
                world.getWorldPosSectorOffset(clitr.sectorId,
                                              renderer.getSectorOffsetX(),
                                              renderer.getSectorOffsetY())
                + tr.pos;
            const auto* hullItem = modManager->getHullLib().getItem(
                gobj::HullHandle(hull.hullHandle));
            const size_t numSlots =
                hullItem ? std::min(hull.modules.size(), hullItem->slots.size())
                         : 0;
            for (size_t i = 0; i < numSlots; ++i)
            {
                const auto& slot = hullItem->slots[i];
                const game_entity entity =
                    clientRegistry.getEntity(hull.modules[i].entityId);
                if (entity == entt::null)
                {
                    continue;
                }
                const auto* anchor = reg.try_get<ecs::AnchorFixed>(entity);
                const auto* module = reg.try_get<ecs::Module>(entity);
                const auto* moduleItem =
                    module ? modManager->getModuleLib().getItem(
                                 gobj::ModuleHandle(module->moduleHandle))
                           : nullptr;
                const auto* turret =
                    moduleItem
                        ? std::get_if<gobj::mdata::Turret>(&moduleItem->data)
                        : nullptr;
                if (!anchor || !turret)
                {
                    continue;
                }
                // Slightly larger than the barrel
                float radius = minRadius;
                for (const auto& exit : turret->barrelExits)
                {
                    radius = std::max(radius, 1.3f * glm::length(exit));
                }
                const vec2 pos =
                    shipPos + smath::rotateVec2(anchor->pos, tr.rot);
                const float mountRot = tr.rot + anchor->rot;
                auto drawAngle = [&](float angle, uint32_t color)
                {
                    renderer.drawLine(pos,
                                      pos
                                          + smath::rotateVec2(
                                              vec2(0.0f, radius),
                                              mountRot + angle),
                                      color,
                                      2.0f * px);
                };
                // The ellipse shader draws half of the given thickness
                renderer.drawEllipse(pos,
                                     vec2(2.0f * radius, 2.0f * radius),
                                     colorCircle,
                                     4.0f * px);
                drawAngle(slot.minAngle, colorLimit);
                drawAngle(slot.maxAngle, colorLimit);
                drawAngle(0.0f, colorCenter);
            }
        });
}

void Model::drawStationTextures(gfx::RenderEngine& renderer,
                                const ecs::Transform& parentTransform,
                                ecs::Station& station,
                                const glm::vec2& sectorOffset)
{
    auto& reg = clientRegistry.getRegistry();
    for (auto& stationPartRef : station.stationParts)
    {
        game_entity stationPartEntity =
            clientRegistry.getEntity(stationPartRef.entityId);
        if (stationPartEntity != entt::null)
        {
            auto* stationPartTextures =
                reg.try_get<ecs::Textures>(stationPartEntity);
            auto* stationPartTransform =
                reg.try_get<ecs::Transform>(stationPartEntity);
            if (stationPartTextures && stationPartTransform)
            {
                drawTextures(renderer,
                             *stationPartTextures,
                             stationPartTransform->rot,
                             gfx::RenderEngine::zIdxStation,
                             sectorOffset + stationPartTransform->pos);
            }
        }
    }
}

gfx::RenderEngine::ShipDamage
Model::ShipLook::getDamage(uint32_t textureIdx) const
{
    // Golden ratio, so consecutive numbers are very different
    return {.damage = damage,
            .removed = removed,
            .seed =
                glm::fract(0.618034f * float((id * 7 + textureIdx) % 1000))};
}

void Model::drawFactionLogos(gfx::RenderEngine& renderer,
                             const gobj::Hull& hull,
                             GenericHandle faction,
                             float rot,
                             const glm::vec2& worldPos,
                             const ShipLook& look)
{
    const auto& logos = modManager->getFactionLogos();
    const auto* textures = modManager->getTexturesLib().getItem(hull.textures);
    if (hull.logoSpots.empty() || logos.empty() || !textures
        || textures->textures.empty() || faction == GenericHandle::Invalid()
        || factionLogoOpacity <= 0.0f)
    {
        return;
    }
    auto& resources = modManager->getResourceMap();
    const auto* logo = resources.getMappedTexture(resources.getTextureHandle(
        logos[dipl::pickLogo(faction.idx, logos.size())]));
    if (!logo)
    {
        return;
    }
    // Above the hull, below the turrets on its roof
    constexpr int16_t z = gfx::RenderEngine::zIdxShipHull + 1;
    const auto& base = textures->textures.front();
    const vec2 basePos(base.bounds.x, base.bounds.y);
    // A bit darker, like paint. Light colors would glow on the white hulls
    constexpr float kPaint = 0.72f;
    const uint32_t light = factionColTest(faction);
    uint32_t color = uint32_t(std::lround(factionLogoOpacity * 255.0f)) << 24;
    for (const int shift : {0, 8, 16})
    {
        color |= uint32_t(float((light >> shift) & 0xffU) * kPaint) << shift;
    }
    for (const auto& spot : hull.logoSpots)
    {
        // The front of a ship is at +y, which is the lower side of an image
        renderer.queueShipLogo(worldPos + smath::rotateVec2(basePos, rot),
                               rot - base.rot,
                               smath::rotateVec2(spot.pos - basePos, base.rot),
                               spot.rot + std::numbers::pi_v<float> + base.rot,
                               spot.size,
                               logo->texHandle,
                               z,
                               color,
                               look.getDamage(0));
    }
}

void Model::drawModuleTextures(gfx::RenderEngine& renderer,
                               const ecs::Transform& parentTransform,
                               const int16_t parentZ,
                               ecs::Hull& hull,
                               const glm::vec2& worldPos,
                               float damage,
                               float cold,
                               float removed)
{
    // They are gone before the hull, else they would float over its holes
    constexpr float kModuleFactor = 1.5f;
    auto& reg = clientRegistry.getRegistry();
    for (auto& modRef : hull.modules)
    {
        game_entity moduleEntity = clientRegistry.getEntity(modRef.entityId);
        if (moduleEntity != entt::null)
        {
            const int16_t moduleOffset =
                gobj::ModuleSlotZOffset[static_cast<uint8_t>(
                    modRef.moduleSlotType)];
            const int16_t moduleZ = parentZ + moduleOffset;
            auto* anchorFixed = reg.try_get<ecs::AnchorFixed>(moduleEntity);
            auto* moduleTextures = reg.try_get<ecs::Textures>(moduleEntity);
            auto* module = reg.try_get<ecs::Module>(moduleEntity);
            if (anchorFixed && moduleTextures && module)
            {
                gobj::Module* moduleItem = modManager->getModuleLib().getItem(
                    gobj::ModuleHandle(module->moduleHandle));
                float moduleRot = 0.0f;
                if (moduleItem)
                {
                    switch (moduleItem->type)
                    {
                        case gobj::ModuleType::Turret:
                        {
                            auto* turret =
                                reg.try_get<ecs::Turret>(moduleEntity);
                            if (turret)
                            {
                                moduleRot = turret->currentAngle;
                            }
                        }
                        break;
                        default:
                            moduleRot = 0.0f;
                            break;
                    }
                }
                else
                {
                    moduleRot = 0.0f;
                }
                // Less visible than on the hull, modules have no own hp
                const ShipLook look{
                    .damage = cold < 0.0f ? 0.6f * damage : 1.0f + cold,
                    .removed = std::min(1.0f, kModuleFactor * removed),
                    .id = modRef.entityId.index};
                const auto draw = [&](const GenericHandle& textures,
                                      const vec2& pos,
                                      float rot,
                                      int16_t z)
                {
                    drawTextures(
                        renderer,
                        textures,
                        parentTransform.rot + rot,
                        z,
                        worldPos + smath::rotateVec2(pos, parentTransform.rot),
                        &look);
                };
                int16_t z = moduleZ;
                const auto slot = moduleItem
                                      ? moduleItem->calcSlot({anchorFixed->pos,
                                                              anchorFixed->rot})
                                      : gobj::Module::Mount{};
                if (moduleItem
                    && moduleItem->texturesBase
                           != gobj::TexturesHandle::Invalid())
                {
                    draw(moduleItem->texturesBase.toGenericHandle(),
                         slot.pos,
                         slot.rot,
                         z++);
                }
                draw(moduleTextures->texturesHandle,
                     anchorFixed->pos,
                     anchorFixed->rot + moduleRot,
                     z++);
                if (moduleItem
                    && moduleItem->texturesTop
                           != gobj::TexturesHandle::Invalid())
                {
                    draw(moduleItem->texturesTop.toGenericHandle(),
                         slot.pos,
                         slot.rot,
                         z);
                }
            }
        }
    }
}  // namespace sphyc

void Model::drawTexture(gfx::RenderEngine& renderer,
                        const GenericHandle texture,
                        float rot,
                        const vec2& size,
                        const int16_t parentZ,
                        const glm::vec2& worldPos)
{
    const mod::MappedTexture* mappedTexture =
        modManager->getResourceMap().getMappedTexture(
            *(mod::MappedTextureHandle*)&texture);
    gfx::TextureHandle texHandle = gfx::TextureHandle::Invalid();
    if (mappedTexture)
    {
        texHandle = mappedTexture->texHandle;
    }
    renderer.queueTexRect(worldPos,
                          size,
                          texHandle,
                          rot,
                          gfx::RenderEngine::zIdxItem,
                          0xffffffff);
}

void Model::drawTextures(gfx::RenderEngine& renderer,
                         const ecs::Textures& textures,
                         float rot,
                         const int16_t parentZ,
                         const glm::vec2& worldPos)
{
    drawTextures(renderer, textures.texturesHandle, rot, parentZ, worldPos);
}

void Model::drawTextures(gfx::RenderEngine& renderer,
                         gobj::TexturesHandle texHandle,
                         float rot,
                         const int16_t parentZ,
                         const glm::vec2& worldPos,
                         const ShipLook* shipLook)
{
    auto* texturesItem = modManager->getTexturesLib().getItem(texHandle);
    if (texturesItem)
    {
        uint32_t idx = 0;
        for (const auto& texture : texturesItem->textures)
        {
            mod::MappedTextureHandle mTexHandle =
                *(mod::MappedTextureHandle*)&texture.texHandle;
            const mod::MappedTexture* mappedTexture =
                modManager->getResourceMap().getMappedTexture(mTexHandle);
            gfx::TextureHandle texHandleGFX = gfx::TextureHandle::Invalid();
            if (mappedTexture)
            {
                texHandleGFX = mappedTexture->texHandle;
            }
            // Offset is in body space; rotate by +rot (CW, Y-down).
            // drawTexRect uses (rot - texture.rot), same convention as
            // ModdingTools::drawTextures.
            vec2 texOffset = smath::rotateVec2(
                vec2(texture.bounds.x, texture.bounds.y), rot);
            if (shipLook)
            {
                renderer.queueShipTexRect(worldPos + texOffset,
                                          {texture.bounds.z, texture.bounds.w},
                                          texHandleGFX,
                                          rot - texture.rot,
                                          parentZ + texture.zOffset,
                                          texture.tileOffset,
                                          texture.tileCount,
                                          shipLook->getDamage(idx++));
                continue;
            }
            renderer.queueTexRect(
                worldPos + texOffset,
                glm::vec2(texture.bounds.z, texture.bounds.w),
                texHandleGFX,
                rot - texture.rot,
                parentZ + texture.zOffset,
                0xffffffff,
                0,
                glm::vec2(texture.tileOffset.x, texture.tileOffset.y),
                glm::vec2(texture.tileCount.x, texture.tileCount.y));
        }
    }
}

void Model::setOverlays(dbgdraw::Overlays enabled)
{
    if (overlays == enabled)
    {
        return;
    }
    overlays = enabled;
    sendOverlaySubscription();
}

void Model::sendOverlaySubscription()
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::DBG_SUBSCRIBE, 0);
    mcomp.ser->value2b((uint16_t)(overlays & dbgdraw::ServerOverlays));
    mcomp.execute(sendQueue);
}

void Model::sendCmdToServer(const std::string& command)
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::CONSOLE_CMD, 0);
    mcomp.ser->text1b(command, command.size());
    mcomp.execute(sendQueue);
}

void Model::checkVersion(const net::ConnectData& connectData,
                         AfterConnectState after)
{
    reset();
    afterConnectState = after;
    this->clientInfo =
        def::ClientInfo("", connectData, 0, GenericHandle::Invalid());
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::VERSION_CHECK, 0);
    mcomp.ser->value2b(version::MAJOR);
    mcomp.ser->value2b(version::MINOR);
    mcomp.ser->value2b(version::PATCH);
    mcomp.execute(sendQueue);

    gameState = ClientGameState::VersionCheck;
}

void Model::authenticate()
{
    LG_I("Authenticating with server...");
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::AUTHENTICATE, 0);
    mcomp.ser->value2b(version::MAJOR);
    mcomp.ser->value2b(version::MINOR);
    mcomp.ser->value2b(version::PATCH);
    mcomp.ser->text1b(clientInfo.connectData.token, 16);
    mcomp.ser->value2b((uint16_t)clientInfo.connectData.udpPortCli);
    mcomp.execute(sendQueue);
    gameState = ClientGameState::Authenticating;
}

void Model::notifyReady()
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::NOTIFY_CLIENT_READY, 0);
    mcomp.execute(sendQueue);
    sendOverlaySubscription();
    gameState = ClientGameState::NotifyServerReady;
    LG_I("Notifying server ready");
}

void Model::handleSlowDump(bitsery::Deserializer<InputAdapter>& cmddes,
                           size_t dataEndPos)
{
    uint32_t compHash;
    cmddes.value4b(compHash);
    for (auto& [hash, helper] :
         assetFactory.componentFactory.getComponentHelpers())
    {
        if (hash == compHash)
        {
            while (cmddes.adapter().currentReadPos() < dataEndPos - 6)
            {
                uint32_t sectorId;
                uint16_t numEntities;
                cmddes.value4b(sectorId);
                cmddes.value2b(numEntities);
                for (uint i = 0; i < numEntities; ++i)
                {
                    ecs::EntityId entityId;
                    cmddes.object(entityId);
                    game_entity entity =
                        clientRegistry.enttFromServerId(entityId);
                    if (entity == entt::null)
                    {
                        continue;
                    }
                    auto& reg = clientRegistry.getRegistry();
                    auto [x, y] = world.idToSectorCoords(sectorId);
                    reg.emplace_or_replace<ecs::SectorId>(
                        entity, sectorId, x, y);
                    reg.emplace_or_replace<ecs::EntityId>(entity, entityId);
                    helper.deserializeIntoRegistry(reg, entity, cmddes);
                }
            }
        }
    }
}

void Model::handleActiveSectorDump(bitsery::Deserializer<InputAdapter>& cmddes,
                                   size_t dataEndPos)
{
    (void)dataEndPos;
    uint32_t compHash;
    cmddes.value4b(compHash);
    for (auto& [hash, helper] :
         assetFactory.componentFactory.getComponentHelpers())
    {
        if (hash == compHash)
        {
            uint32_t sectorId;
            uint16_t numEntities;
            cmddes.value4b(sectorId);
            cmddes.value2b(numEntities);
            for (uint i = 0; i < numEntities; ++i)
            {
                ecs::EntityId entityId;
                cmddes.object(entityId);
                game_entity entity = clientRegistry.enttFromServerId(entityId);
                auto& reg = clientRegistry.getRegistry();
                auto [x, y] = world.idToSectorCoords(sectorId);
                reg.emplace_or_replace<ecs::SectorId>(entity, sectorId, x, y);
                reg.emplace_or_replace<ecs::EntityId>(entity, entityId);
                helper.deserializeIntoRegistry(reg, entity, cmddes);
            }
        }
    }
}

void Model::handleReqAllComponentsResp(
    bitsery::Deserializer<InputAdapter>& cmddes,
    size_t dataEndPos)
{
    ecs::EntityId entityId;
    cmddes.object(entityId);
    game_entity entity = clientRegistry.enttFromServerId(entityId, false);
    if (entity == entt::null)
    {
        LG_W("Entity not found for component sync: {}", entityId);
        cmddes.adapter().currentReadPos(dataEndPos);
        return;
    }
    const auto& compHelpers =
        assetFactory.componentFactory.getComponentHelpers();
    while (cmddes.adapter().currentReadPos() <= dataEndPos - 4)
    {
        const size_t posBefore = cmddes.adapter().currentReadPos();
        uint32_t compHash;
        cmddes.value4b(compHash);
        auto it = compHelpers.find(compHash);
        if (it != compHelpers.end())
        {
            auto& reg = clientRegistry.getRegistry();
            it->second.deserializeIntoRegistry(reg, entity, cmddes);
            if (cmddes.adapter().currentReadPos() == posBefore)
            {
                LG_E(
                    "Component deserialize made no progress (hash={}), "
                    "aborting entity sync",
                    compHash);
                cmddes.adapter().currentReadPos(dataEndPos);
                return;
            }
        }
        else
        {
            LG_W("Unknown component hash: {}", compHash);
            cmddes.adapter().currentReadPos(dataEndPos);
            return;
        }
    }
}

void Model::toggleMap()
{
    if (gameState == ClientGameState::GameLoop)
    {
        renderer->clbToggleMap();
        userInterface->setupViewModeUi(renderer->getViewMode());
    }
}

void Model::gotoModdingTools()
{
    renderer->gotoModdingTools();
    userInterface->setupViewModeUi(gfx::GameViewMode::ModdingTools);
    gameState = ClientGameState::ModdingTools;
    stopSfx();
}

void Model::gotoAtlasDebug()
{
    userInterface->setupViewModeUi(gfx::GameViewMode::AtlasDebug);
    gameState = ClientGameState::AtlasDebug;
    stopSfx();
}

void Model::reqAllComponents(ecs::EntityId entityId)
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    mcomp.startCommand(prot::cmd::REQ_ALL_COMPONENTS, 0);
    mcomp.ser->object(entityId);
    mcomp.execute(sendQueue);
}

bool Model::hitTestEntity(gfx::RenderEngine& renderer,
                          game_entity entity,
                          const def::SectorCoords& sectorCoords,
                          ClientTransform& clitr)
{
    auto& reg = clientRegistry.getRegistry();
    const bool realtime = shouldDrawRealtime(renderer);
    auto& trHist = reg.get<TransformHist>(entity);
    // Map icons are also drawn with relaxed interpolation, see drawMapIcons
    if (!trHist.interpolate(rendertime, clitr, {.world = &world})
        && (realtime
            || !trHist.interpolate(
                rendertime, clitr, {.world = &world}, true)))
    {
        return false;
    }
    if (clitr.sectorId != world.sectorCoordsToId(sectorCoords.pos))
    {
        return false;
    }
    const ecs::Transform& tr = clitr.tr;
    if (realtime)
    {
        return reg.get<ecs::Collider>(entity).isPointInsideWorld(
            sectorCoords.sectorPos,
            tr,
            std::cos(tr.rot),
            std::sin(tr.rot),
            &modManager->getColliderLib());
    }
    auto mapIcon = reg.try_get<ecs::MapIcon>(entity);
    if (!mapIcon)
    {
        return false;
    }
    auto* mapIconItem = modManager->getMapIconLib().getItem(
        gobj::MapIconHandle(mapIcon->mapIconHandle));
    if (!mapIconItem)
    {
        return false;
    }
    const float boundSize = std::max(mapIconItem->size.x, mapIconItem->size.y)
                            / renderer.getWorldZoom() * 0.5f;
    const vec2 bounds{boundSize, boundSize};
    const con::AABB pointerRect{
        .lower = sectorCoords.sectorPos - bounds,
        .upper = sectorCoords.sectorPos + bounds,
    };
    return pointerRect.containsPoint(tr.pos);
}

ecs::EntityId
Model::clickEntityAtWorldPos(gfx::RenderEngine& renderer,
                             const def::SectorCoords& sectorCoords,
                             bool add)
{
    if (add)
    {
        const auto entityId = findEntityAt(renderer, sectorCoords);
        if (entityId != ecs::EntityId::Invalid() && !isSelected(entityId))
        {
            selectedItem.reset();
            clickedEntity = entityId;
            selectedEntities.push_back(entityId);
        }
        return entityId;
    }
    clearSelectedEntities();
    // Items are drawn on top of entities
    findItemsAt(renderer,
                sectorCoords,
                [&](const GenericHandle32& handle,
                    const opool::ItemClient&,
                    const vec2&)
                {
                    selectItem(
                        {.sectorId = world.sectorCoordsToId(sectorCoords.pos),
                         .handle = handle});
                    return false;
                });
    if (selectedItem)
    {
        return ecs::EntityId::Invalid();
    }
    const auto entityId = findEntityAt(renderer, sectorCoords);
    if (entityId != ecs::EntityId::Invalid())
    {
        clickedEntity = entityId;
        selectedEntities.push_back(entityId);
    }
    return entityId;
}

ecs::EntityId Model::findEntityAt(gfx::RenderEngine& renderer,
                                  const def::SectorCoords& sectorCoords)
{
    auto& reg = clientRegistry.getRegistry();
    auto wreck = ecs::EntityId::Invalid();
    for (const auto entity : reg.view<TransformHist,
                                      ecs::EntityId,
                                      ecs::Collider,
                                      ecs::tag::Selectable>())
    {
        ClientTransform clitr;
        if (!hitTestEntity(renderer, entity, sectorCoords, clitr))
        {
            continue;
        }
        const auto entityId = reg.get<ecs::EntityId>(entity);
        if (!ecs::wreck::isWreck(reg, entity))
        {
            return entityId;
        }
        if (isWreck(entityId))  // else it has just been destroyed
        {
            wreck = entityId;
        }
    }
    return wreck;
}

void Model::updateHover(gfx::RenderEngine& renderer,
                        const def::SectorCoords& sectorCoords)
{
    setHoveredEntity(findEntityAt(renderer, sectorCoords));
}

void Model::setHoveredEntity(ecs::EntityId entityId)
{
    const auto last = hoveredEntity;
    hoveredEntity = entityId;
    if (hoveredEntity != last && hoveredEntity != ecs::EntityId::Invalid())
    {
        // Do not show old values until the next synchronisation
        reqAllComponents(hoveredEntity);
    }
}

void Model::syncShownEntities()
{
    reqAllComponents(clientInfo.activeEntity);
    if (hoveredEntity != ecs::EntityId::Invalid())
    {
        reqAllComponents(hoveredEntity);
    }
    // Only some of them each time, hundreds of ships can be selected
    constexpr size_t kMaxSelected = 8;
    const size_t num = std::min(kMaxSelected, selectedEntities.size());
    for (size_t i = 0; i < num; ++i)
    {
        syncIdx = (syncIdx + 1) % selectedEntities.size();
        reqAllComponents(selectedEntities[syncIdx]);
    }
}

void Model::findItemsAt(gfx::RenderEngine& renderer,
                        const def::SectorCoords& sectorCoords,
                        const ItemCallback& clb)
{
    auto* sector = world.getSector(world.sectorCoordsToId(sectorCoords.pos));
    if (!sector || !shouldDrawRealtime(renderer))
    {
        return;
    }
    sector->items.visit(
        [&](const GenericHandle32& handle, const opool::ItemClient& item)
        {
            opool::vec2Mixer posMix;
            if (!sector->items.interpolate(item, rendertime, posMix))
            {
                return true;
            }
            const con::AABB aabb{
                .lower = posMix.pos - opool::Item::HalfSize,
                .upper = posMix.pos + opool::Item::HalfSize,
            };
            return !aabb.containsPoint(sectorCoords.sectorPos)
                   || clb(handle, item, posMix.pos);
        });
}

vector<string> Model::describeObjectsAt(gfx::RenderEngine& renderer,
                                        const def::SectorCoords& sectorCoords)
{
    constexpr size_t kMaxItems = 5;
    vector<string> lines;
    findItemsAt(
        renderer,
        sectorCoords,
        [&](const GenericHandle32&, const opool::ItemClient& item, const vec2&)
        {
            if (const auto* data = modManager->getItemLib().getItem(item.item))
            {
                lines.push_back(
                    objectinfo::describeAmount(data->name, item.quantity));
            }
            return lines.size() < kMaxItems;
        });
    if (const auto* asteroid =
            lines.empty() ? findAsteroid(hoveredEntity) : nullptr)
    {
        lines.push_back(objectinfo::describeAsteroid(*modManager, *asteroid));
    }
    else if (lines.empty() && isWreck(hoveredEntity))
    {
        lines.push_back(objectinfo::describeWreck(
            clientRegistry.getRegistry(),
            *modManager,
            clientRegistry.getEntity(hoveredEntity, false)));
    }
    return lines;
}

std::optional<InteractTarget>
Model::pickInteractTarget(gfx::RenderEngine& renderer,
                          const def::SectorCoords& sectorCoords)
{
    std::optional<InteractTarget> target;

    // They are drawn on top of entities and are the only pool objects with a
    // collision shape
    findItemsAt(renderer,
                sectorCoords,
                [&target, &sectorCoords](const GenericHandle32& handle,
                                         const opool::ItemClient& item,
                                         const vec2& pos)
                {
                    target = InteractTarget{
                        .type = InteractTarget::Type::Item,
                        .coords = {.pos = sectorCoords.pos, .sectorPos = pos},
                        .poolHandle = handle,
                        .item = item.item,
                    };
                    return false;
                });
    if (target)
    {
        return target;
    }

    auto& reg = clientRegistry.getRegistry();
    for (const auto entity :
         reg.view<TransformHist, ecs::EntityId, ecs::Collider>())
    {
        const auto entityId = reg.get<ecs::EntityId>(entity);
        ClientTransform clitr;
        if (!isSelected(entityId)
            && hitTestEntity(renderer, entity, sectorCoords, clitr))
        {
            target = InteractTarget{
                .type = InteractTarget::Type::Entity,
                .coords = {.pos = sectorCoords.pos, .sectorPos = clitr.tr.pos},
                .entityId = entityId,
            };
            break;
        }
    }
    return target;
}

bool Model::canBeAttacked(game_entity target)
{
    auto& reg = clientRegistry.getRegistry();
    const auto* hull = reg.try_get<ecs::Hull>(target);
    if (!hull || hull->hp <= 0.0f)
    {
        return false;
    }
    const auto* faction = reg.try_get<ecs::FactionId>(target);
    if (!faction || faction->faction == GenericHandle::Invalid())
    {
        return true;
    }
    return std::ranges::any_of(
        selectedEntities,
        [&](const ecs::EntityId& id)
        {
            const auto ship = clientRegistry.getEntity(id, false);
            const auto* own =
                reg.valid(ship) ? reg.try_get<ecs::FactionId>(ship) : nullptr;
            return !own || own->faction != faction->faction;
        });
}

vector<ui::InteractEntry>
Model::buildInteractMenu(const InteractTarget& target)
{
    vector<ui::InteractEntry> entries;
    const bool hasSelection = !selectedEntities.empty();

    if (hasSelection)
    {
        entries.push_back({.label = "[interact.moveto]",
                           .action = [this, coords = target.coords]() mutable
                           { selectedEntitiesMoveCmd(coords, false); }});
        entries.push_back({.label = "[interact.moveto.queue]",
                           .action = [this, coords = target.coords]() mutable
                           { selectedEntitiesMoveCmd(coords, true); }});
    }

    switch (target.type)
    {
        case InteractTarget::Type::Entity:
        {
            auto& reg = clientRegistry.getRegistry();
            const auto entity =
                clientRegistry.getEntity(target.entityId, false);
            if (!reg.valid(entity))
            {
                break;
            }
            if (hasSelection && reg.all_of<TransformHist>(entity))
            {
                const auto add = [&](const string& label, uint16_t command)
                {
                    for (const bool queue : {false, true})
                    {
                        entries.push_back(
                            {.label = "[" + label + (queue ? ".queue]" : "]"),
                             .action =
                                 [this, command, queue, id = target.entityId]()
                             {
                                 selectedEntitiesTargetCmd(command, id, queue);
                             }});
                    }
                };
                if (canBeAttacked(entity))
                {
                    add("interact.attack", prot::cmd::SEL_CMD_ATTACK);
                }
                add("interact.follow", prot::cmd::SEL_CMD_FOLLOW);
            }
            // Only for ships with the turrets or drones for it
            const auto addWork = [&](const string& label,
                                     uint16_t command,
                                     const vector<ecs::EntityId>& ships)
            {
                for (const bool queue : {false, true})
                {
                    if (!ships.empty())
                    {
                        entries.push_back(
                            {.label = "[" + label + (queue ? ".queue]" : "]"),
                             .action = [this,
                                        ships,
                                        command,
                                        queue,
                                        id = target.entityId]()
                             { sendTargetCmd(ships, command, id, queue); }});
                    }
                }
            };
            if (reg.all_of<ecs::Asteroid>(entity))
            {
                addWork("interact.mine",
                        prot::cmd::SEL_CMD_MINE,
                        findSelectedWith(def::DamageType::Mining,
                                         def::DroneType::Mining));
            }
            if (ecs::wreck::isWreck(reg, entity))
            {
                addWork("interact.salvage",
                        prot::cmd::SEL_CMD_SALVAGE,
                        findSelectedWith(def::DamageType::Salvage,
                                         def::DroneType::Salvage));
            }
            if (const auto* hull = reg.try_get<ecs::Hull>(entity);
                hull && hull->hp > 0.0f)
            {
                addWork("interact.resupply",
                        prot::cmd::SEL_CMD_RESUPPLY,
                        findHelpers(target.entityId,
                                    [this](const ecs::EntityId& id)
                                    {
                                        return objectinfo::canResupply(
                                            clientRegistry, id);
                                    }));
            }
            if (!reg.all_of<ecs::tag::Selectable>(entity))
            {
                break;
            }
            entries.push_back({.label = "[interact.select]",
                               .action = [this, id = target.entityId]()
                               {
                                   clearSelectedEntities();
                                   selectedEntities = {id};
                                   clickedEntity = id;
                               }});
            if (hasSelection)
            {
                entries.push_back({.label = "[interact.select.add]",
                                   .action = [this, id = target.entityId]()
                                   {
                                       if (!isSelected(id))
                                       {
                                           selectedEntities.push_back(id);
                                       }
                                   }});
            }
            break;
        }
        case InteractTarget::Type::Item:
        {
            if (hasSelection)
            {
                const uint32_t sectorId =
                    world.sectorCoordsToId(target.coords.pos);
                const auto collect =
                    [this, sectorId, item = target.poolHandle](bool queue)
                { selectedEntitiesCollectCmd(sectorId, item, queue); };
                entries.push_back({.label = "[interact.collect]",
                                   .action = [collect]() { collect(false); }});
                entries.push_back({.label = "[interact.collect.queue]",
                                   .action = [collect]() { collect(true); }});
            }
            entries.push_back(
                {.label = "[interact.select]",
                 .action = [this,
                            selected =
                                SelectedItem{.sectorId = world.sectorCoordsToId(
                                                 target.coords.pos),
                                             .handle = target.poolHandle}]()
                 { selectItem(selected); }});
            break;
        }
    }
    return entries;
}

void Model::selectEntitiesInsideRect(const def::SectorCoords& start,
                                     const def::SectorCoords& end)
{
    clearSelectedEntities();
    auto& reg = clientRegistry.getRegistry();
    auto& xMin = def::SectorCoords::minX(start, end);
    auto& xMax = def::SectorCoords::maxX(start, end);
    auto& yMin = def::SectorCoords::minY(start, end);
    auto& yMax = def::SectorCoords::maxY(start, end);
    reg.view<ecs::SectorId,
             TransformHist,
             ecs::EntityId,
             ecs::tag::Selectable>()
        .each(
            [this, &reg, &xMin, &xMax, &yMin, &yMax](game_entity entity,
                                                     ecs::SectorId& sid,
                                                     TransformHist& trH,
                                                     ecs::EntityId& eid)
            {
                if (ecs::wreck::isWreck(reg, entity))
                {
                    return;  // only the ships are wanted after a battle
                }
                ClientTransform clitr;
                if (!trH.interpolate(rendertime, clitr, {.world = &world}))
                {
                    return;
                }
                ecs::Transform& tr = clitr.tr;
                bool xMinBool = sid.coord.x > xMin.pos.x
                                || (sid.coord.x == xMin.pos.x
                                    && tr.pos.x > xMin.sectorPos.x);
                bool xMaxBool = sid.coord.x < xMax.pos.x
                                || (sid.coord.x == xMax.pos.x
                                    && tr.pos.x < xMax.sectorPos.x);
                bool yMinBool = sid.coord.y > yMin.pos.y
                                || (sid.coord.y == yMin.pos.y
                                    && tr.pos.y > yMin.sectorPos.y);
                bool yMaxBool = sid.coord.y < yMax.pos.y
                                || (sid.coord.y == yMax.pos.y
                                    && tr.pos.y < yMax.sectorPos.y);
                if (xMinBool && xMaxBool && yMinBool && yMaxBool)
                {
                    selectedEntities.push_back(eid);
                }
            });
    if (selectedEntities.size() > 0)
    {
        clickedEntity = ecs::EntityId::Invalid();
        if (selectedEntities.size() == 1)
        {
            clickedEntity = selectedEntities.back();
        }
    }
}

void Model::clearSelectedEntities()
{
    selectedEntities.clear();
    selectedItem.reset();
}

void Model::clearClickedEntity()
{
    clickedEntity = ecs::EntityId::Invalid();
}

void Model::selectedEntitiesMoveCmd(def::SectorCoords& sectorCoords, bool queue)
{
    std::size_t idx = 0;
    if (selectedEntities.empty())
    {
        return;
    }
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    for (auto& entityId : selectedEntities)
    {
        mcomp.startCommand(prot::cmd::SEL_CMD_MOVETO, 0);
        mcomp.ser->object(entityId);
        mcomp.ser->object(sectorCoords);
        prot::cmd::MoveToFlags flags{.queue = queue};
        mcomp.ser->value1b(*((uint8_t*)&flags));
        if (mcomp.ser->adapter().currentWritePos()
            > prot::kMaxSerializedChunkBytes
                  - (sizeof(ecs::EntityId) + sizeof(def::SectorCoords)))
        {
            mcomp.execute(sendQueue);
            mcomp.resetData();
        }
    }
    mcomp.execute(sendQueue);
}

void Model::selectedEntitiesCollectCmd(uint32_t sectorId,
                                       const GenericHandle32& item,
                                       bool queue)
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    for (const auto& entityId : selectedEntities)
    {
        mcomp.startCommand(prot::cmd::SEL_CMD_COLLECT, 0);
        mcomp.ser->object(entityId);
        mcomp.ser->value4b(sectorId);
        mcomp.ser->object(item);
        const prot::cmd::MoveToFlags flags{.queue = queue};
        mcomp.ser->value1b(*((const uint8_t*)&flags));
        if (mcomp.ser->adapter().currentWritePos()
            > prot::kMaxSerializedChunkBytes - 64)
        {
            mcomp.execute(sendQueue);
            mcomp.resetData();
        }
    }
    mcomp.execute(sendQueue);
}

void Model::sendTargetCmd(const vector<ecs::EntityId>& ships,
                          uint16_t command,
                          const ecs::EntityId& target,
                          bool queue)
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);
    for (const auto& entityId : ships)
    {
        if (entityId == target)
        {
            continue;
        }
        mcomp.startCommand(command, 0);
        mcomp.ser->object(entityId);
        mcomp.ser->object(target);
        const prot::cmd::MoveToFlags flags{.queue = queue};
        mcomp.ser->value1b(*((const uint8_t*)&flags));
        if (mcomp.ser->adapter().currentWritePos()
            > prot::kMaxSerializedChunkBytes - 64)
        {
            mcomp.execute(sendQueue);
            mcomp.resetData();
        }
    }
    mcomp.execute(sendQueue);
}

void Model::handleActiveEntitySwitched(
    bitsery::Deserializer<InputAdapter>& cmddes,
    size_t dataEndPos)
{
    (void)dataEndPos;
    ecs::EntityId entityId;
    cmddes.object(entityId);
    clientInfo.activeEntity = entityId;
}

void Model::registerConnectSequence()
{
    loadWorldSequence.registerExchange(net::Exchange(
        prot::cmd::WORLD_INFO,
        []() {},
        []() {},
        [](bitsery::Serializer<OutputAdapter>&) {},
        "Discovering Galaxy Dimensions",
        []() { return "Where does the galaxy end?"; }));
    loadWorldSequence.registerExchange(net::Exchange(
        prot::cmd::CLIENT_INFO,
        []() {},
        []() {},
        [](bitsery::Serializer<OutputAdapter>&) {},
        "Synchronizing Commander",
        []() { return "Who am I?"; }));
    loadWorldSequence.registerExchange(net::Exchange(
        prot::cmd::ALL_ENTT_COMPONENTS,
        []() {},
        []() {},
        [](bitsery::Serializer<OutputAdapter>&) {},
        "Exploring Sectors",
        [this]()
        {
            return fmt::format("Loading {} of {} entities...",
                               clientRegistry.getNumClientEntities(),
                               clientRegistry.numServerEntities);
        }));
}

uint32_t Model::getActiveSectorId()
{
    game_entity activeEntity = getActiveEntity();
    auto& reg = clientRegistry.getRegistry();
    if (reg.valid(activeEntity))
    {
        auto* sectorId = reg.try_get<ecs::SectorId>(activeEntity);
        if (sectorId)
        {
            return sectorId->id;
        }
    }
    return 0;
}

game_entity Model::getActiveEntity()
{
    return clientRegistry.getEntity(clientInfo.activeEntity);
}

void Model::fastClientToServerUpdate()
{
    prot::MsgComposer mcomp(net::SendType::TCP, nullptr);

    // One more time after the view was left. Otherwise the ship would use the
    // last thrust forever.
    const bool isThirdPerson =
        renderer->getViewMode() == gfx::GameViewMode::ThirdPerson;
    if (isThirdPerson || wasThirdPerson)
    {
        mcomp.startCommand(prot::cmd::THIRD_PERSON_CTRL, 0);
        mcomp.ser->object(thirdPersonControl);
        mcomp.finishCommand();
        if (!isThirdPerson)
        {
            // Tasks given in the map continue when the view is opened again
            thirdPersonControl.flags = 0;
        }
    }
    wasThirdPerson = isThirdPerson;
    mcomp.startCommand(prot::cmd::CLIENT_VIEW_RECT, 0);
    mcomp.ser->object(clientInfo.clientViewRect);
    mcomp.execute(sendQueue);
}

void Model::setupDataModelConnecting()
{
    auto connectingConstructor = userInterface->getDataModel("connecting");
    if (connectingConstructor)
    {
        connectingConstructor.Bind("status", &connectingData.status);
        connectingConstructor.Bind("info", &connectingData.info);
    }
    rmlModelConnecting = connectingConstructor.GetModelHandle();
}

vec2 Model::randomPointInside(const ecs::Collider& collider, float radius)
{
    std::uniform_real_distribution<float> random(-radius, radius);
    for (int i = 0; i < 20; ++i)
    {
        const vec2 pos(random(rng), random(rng));
        if (collider.isPointInsideWorld(pos,
                                        ecs::Transform::ZERO(),
                                        1.0f,
                                        0.0f,
                                        &modManager->getColliderLib()))
        {
            return pos;
        }
    }
    return vec2(0.0f, 0.0f);
}

void Model::startShipExplosion(ecs::EntityId entityId, long time)
{
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(entityId, false);
    ShipExplosion ship{.entity = entityId};
    if (!reg.valid(entity) || !updateShipExplosion(ship))
    {
        return;
    }
    const auto* coll = reg.try_get<ecs::Collider>(entity);
    auto* collider =
        coll ? modManager->getColliderLib().getItem(coll->colliderHandle)
             : nullptr;
    if (!collider)
    {
        return;
    }
    const auto random = [this](float min, float max)
    { return std::uniform_real_distribution<float>(min, max)(rng); };
    const float radius = collider->getSimpleMaxDist();
    const auto randomPos = [&]() { return randomPointInside(*coll, radius); };

    // Larger ships need longer to break apart. The last one is the largest.
    const int num = std::clamp(int(3.0f + 0.22f * radius), 4, 16);
    const float duration = ecs::wreck::calcBreakUpTime(radius);
    for (int i = 0; i < num; ++i)
    {
        const float delay =
            i == 0 ? 0.0f
                   : duration * (float(i) + random(-0.4f, 0.4f)) / float(num);
        ship.blasts.push_back({.time = time + long(delay * float(TIM_1S)),
                               .pos = randomPos(),
                               .size = radius * random(0.45f, 0.85f)});
    }
    ship.blasts.push_back({.time = time + long(duration * float(TIM_1S)),
                           .pos = vec2(0.0f, 0.0f),
                           .size = 1.6f * radius});
    shipExplosions.push_back(std::move(ship));
}

bool Model::updateShipExplosion(ShipExplosion& ship)
{
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(ship.entity, false);
    const auto* trHist =
        reg.valid(entity) ? reg.try_get<TransformHist>(entity) : nullptr;
    ClientTransform now;
    if (!trHist || !trHist->interpolate(rendertime, now, {.world = &world}))
    {
        return false;
    }
    ship.pos = toGlobalPos(now.sectorId, now.tr.pos);
    ship.rot = now.tr.rot;
    ship.vel = calcVelocity(*trHist, now);
    return true;
}

void Model::updateShipExplosions()
{
    for (auto& ship : shipExplosions)
    {
        // If it fails: continue at the last known position
        updateShipExplosion(ship);
        std::erase_if(ship.blasts,
                      [&](const ShipExplosion::Blast& blast)
                      {
                          if (rendertime < blast.time)
                          {
                              return false;
                          }
                          // Not all at once after a jump of the render time
                          if (rendertime - blast.time < TIM_1S / 4)
                          {
                              explode(ship.pos
                                          + glm::dvec2(smath::rotateVec2(
                                              blast.pos, ship.rot)),
                                      ship.vel,
                                      blast.size);
                          }
                          return true;
                      });
    }
    std::erase_if(shipExplosions,
                  [](const ShipExplosion& ship)
                  { return ship.blasts.empty(); });
}

void Model::explode(const glm::dvec2& pos, const vec2& vel, float size)
{
    if (shouldDrawRealtime(*renderer))
    {
        impactFx.explosion(pos, vel, size, effects);
    }

    const auto& c = explosionSound;
    std::vector<gobj::SfxHandle> sounds;
    for (int i = 1;; ++i)
    {
        const auto sfx =
            modManager->getSfxLib().getHandle(fmt::format("{}-{}", c.name, i));
        if (!sfx.isValid())
        {
            break;
        }
        sounds.push_back(sfx);
    }
    if (sounds.empty())
    {
        return;
    }
    const size_t idx =
        std::uniform_int_distribution<size_t>(0, sounds.size() - 1)(rng);
    ptrHandle->audio->playSfx(
        {.sfx = sounds[idx],
         .volume = c.volume * std::min(1.0f, std::sqrt(size / c.fullSize))},
        pos);
}

void Model::makeWreck(const event::ShipWrecked& ev)
{
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(ev.entity, false);
    std::erase(selectedEntities, ev.entity);
    if (clickedEntity == ev.entity)
    {
        clearClickedEntity();
    }
    if (hoveredEntity == ev.entity)
    {
        clearHoveredEntity();
    }
    auto* hull = reg.valid(entity) ? reg.try_get<ecs::Hull>(entity) : nullptr;
    if (!hull)
    {
        return;  // unknown ship, the server sends its state on request
    }
    hull->hp = 0.0f;
    hull->shield = 0.0f;
    for (const auto& module : hull->modules)
    {
        const auto moduleEntity =
            clientRegistry.getEntity(module.entityId, false);
        if (reg.valid(moduleEntity))
        {
            ecs::wreck::stripModule(reg, moduleEntity);
        }
    }
    ecs::wreck::stripShip(reg, entity);
    reg.emplace_or_replace<ecs::Wreck>(entity,
                                       ecs::Wreck{.hp = 1.0f, .maxHp = 1.0f});
    reg.emplace_or_replace<ecs::Lifetime>(
        entity,
        ecs::Lifetime{.lifetime = ev.duration, .duration = ev.duration});
}

void Model::applyWreckState(const event::WreckState& state)
{
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(state.entity, false);
    if (!reg.valid(entity))
    {
        return;
    }
    auto& wreck = reg.get_or_emplace<ecs::Wreck>(
        entity, ecs::Wreck{.hp = 1.0f, .maxHp = 1.0f});
    wreck.hp = state.health * wreck.maxHp;
    damagedWrecks[state.entity.index] = {.entity = state.entity,
                                         .time = frametime};
}

void Model::updateDamagedWrecks(float dt)
{
    constexpr long kMaxAge = TIM_1S;  // since the last damage
    auto& reg = clientRegistry.getRegistry();
    const auto random = [this](float min, float max)
    { return std::uniform_real_distribution<float>(min, max)(rng); };
    std::erase_if(
        damagedWrecks,
        [&](const auto& entry)
        {
            const auto& [idx, wreck] = entry;
            ShipExplosion ship{.entity = wreck.entity};
            if (frametime - wreck.time > kMaxAge || !updateShipExplosion(ship))
            {
                return true;
            }
            const auto* coll = reg.try_get<ecs::Collider>(
                clientRegistry.getEntity(wreck.entity, false));
            auto* collider =
                coll
                    ? modManager->getColliderLib().getItem(coll->colliderHandle)
                    : nullptr;
            if (!collider)
            {
                return true;
            }
            // Something inside explodes from time to time
            const float radius = collider->getSimpleMaxDist();
            const float rate = std::clamp(0.05f * radius, 0.5f, 1.5f);  // [1/s]
            if (random(0.0f, 1.0f) < rate * dt)
            {
                explode(ship.pos
                            + glm::dvec2(smath::rotateVec2(
                                randomPointInside(*coll, radius), ship.rot)),
                        ship.vel,
                        std::min(0.35f * radius, random(1.0f, 2.5f)));
            }
            return false;
        });
}

void Model::breakUpWreck(ecs::EntityId entityId, bool showEffect)
{
    auto& reg = clientRegistry.getRegistry();
    const auto entity = clientRegistry.getEntity(entityId, false);
    damagedWrecks.erase(entityId.index);
    std::erase(selectedEntities, entityId);
    if (clickedEntity == entityId)
    {
        clearClickedEntity();
    }
    if (!reg.valid(entity))
    {
        return;
    }
    // Not visible anymore, the server removes it a moment later
    reg.emplace_or_replace<ecs::Wreck>(entity,
                                       ecs::Wreck{.hp = 0.0f, .maxHp = 1.0f});
    std::erase_if(shipExplosions,
                  [&](const ShipExplosion& ship)
                  { return ship.entity == entityId; });
    ShipExplosion ship{.entity = entityId};
    const auto* coll = reg.try_get<ecs::Collider>(entity);
    auto* collider =
        coll ? modManager->getColliderLib().getItem(coll->colliderHandle)
             : nullptr;
    if (!showEffect || !collider || !updateShipExplosion(ship))
    {
        return;
    }
    const float radius = collider->getSimpleMaxDist();
    explode(ship.pos, ship.vel, 0.4f * radius);
    if (!shouldDrawRealtime(*renderer))
    {
        return;
    }
    const int num = std::clamp(int(0.5f * radius * radius), 40, 260);
    std::vector<glm::dvec2> points;
    for (int i = 0; i < num; ++i)
    {
        points.push_back(ship.pos
                         + glm::dvec2(smath::rotateVec2(
                             randomPointInside(*coll, radius), ship.rot)));
    }
    impactFx.breakUp(points, ship.pos, ship.vel, radius, effects);
}

void Model::handleDestroyEntity(bitsery::Deserializer<InputAdapter>& cmddes,
                                size_t dataEndPos)
{
    (void)dataEndPos;
    ecs::EntityId entityId;
    cmddes.object(entityId);
    clientRegistry.destroyServerEntity(entityId);
}

void Model::handleSendOpool(
    bitsery::Deserializer<InputAdapter>& cmddes,
    size_t dataEndPos,
    size_t junkSize,
    std::function<void(world::Sector* sector,
                       bitsery::Deserializer<InputAdapter>& cmddes,
                       long time)> clb,
    std::function<void(world::Sector* sector, long time)> onSnapshot)
{
    uint32_t sectorId;
    long frametime;
    cmddes.value4b(sectorId);
    cmddes.value8b(frametime);
    auto sector = world.getSector(sectorId);
    if (!sector)
    {
        return;
    }
    while ((int)cmddes.adapter().currentReadPos()
           <= (int)(dataEndPos) - (int)junkSize)
    {
        clb(sector, cmddes, frametime);
    }
    if (onSnapshot)
    {
        onSnapshot(sector, frametime);
    }
}

void Model::handleUpdGeneral(bitsery::Deserializer<InputAdapter>& cmddes,
                             size_t dataEndPos)
{
    uint16_t actCnt;
    cmddes.value2b(actCnt);
    activeSectors.clear();
    for (int i = 0; i < actCnt; ++i)
    {
        uint32_t actSec;
        cmddes.value4b(actSec);
        activeSectors.push_back(actSec);
    }
}

void Model::handleEcsRealtime(bitsery::Deserializer<InputAdapter>& cmddes,
                              size_t dataEndPos)
{
    uint32_t sectorId;
    long frametime;
    cmddes.value4b(sectorId);
    cmddes.value8b(frametime);
    auto& reg = clientRegistry.getRegistry();
    while ((int)cmddes.adapter().currentReadPos() < (int)(dataEndPos)-8)
    {
        namespace Rtf = prot::cmd::Rtf;
        ecs::EntityId entityId;
        Rtf::Flags flags;
        cmddes.object(entityId);
        cmddes.value2b(flags);
        game_entity entity = clientRegistry.enttFromServerId(entityId, false);
        auto sector = reg.try_get<ecs::SectorId>(entity);
        if (sector && sector->id != sectorId)
        {
            sector->id = sectorId;
            sector->coord = world.idToSectorCoords(sectorId);
        }
        if (flags & Rtf::HasTransform)
        {
            ecs::Transform tr;
            cmddes.object(tr);
            auto& clitr = reg.get_or_emplace<TransformHist>(entity);
            clitr.addSample({.tr = tr, .sectorId = sectorId}, frametime);
        }
        if (flags & Rtf::HasThrust)
        {
            vec2 thrust;
            cmddes.object(thrust);
            auto phythrust = reg.try_get<ecs::PhyThrust>(entity);
            if (phythrust)
            {
                phythrust->thrustLocal = thrust;
            }
            reg.get_or_emplace<ThrustHist>(entity).addSample({thrust},
                                                             frametime);
        }
        if (flags & Rtf::HasTurret)
        {
            float rot;
            cmddes.value4b(rot);
            auto turr = reg.try_get<ecs::Turret>(entity);
            if (turr)
            {
                turr->currentAngle = rot;
            }
        }
    }
}


void Model::handleEcsMap(bitsery::Deserializer<InputAdapter>& cmddes,
                         size_t dataEndPos)
{
    uint32_t sectorId;
    long frametime;
    cmddes.value4b(sectorId);
    cmddes.value8b(frametime);
    auto& reg = clientRegistry.getRegistry();
    while ((int)cmddes.adapter().currentReadPos() < (int)(dataEndPos)-6)
    {
        ecs::EntityId entityId;
        cmddes.object(entityId);
        game_entity entity = clientRegistry.enttFromServerId(entityId, false);
        auto sector = reg.try_get<ecs::SectorId>(entity);
        if (sector && sector->id != sectorId)
        {
            sector->id = sectorId;
            sector->coord = world.idToSectorCoords(sectorId);
        }
        ecs::Transform tr;
        cmddes.object(tr);
        auto& clitr = reg.get_or_emplace<TransformHist>(entity);
        clitr.addSample(
            {.tr = tr, .sectorId = sectorId}, frametime, mapDelay / 2);
    }
}

}  // namespace sphyc
