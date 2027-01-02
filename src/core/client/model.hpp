#ifndef MODEL_HPP
#define MODEL_HPP

#include "comp-ident.hpp"
#include "glm/common.hpp"
#include "mixer.hpp"
#include "ptr-handle.hpp"
#include "render-engine.hpp"
#include "sector.hpp"
#include "world-def.hpp"
#include <RmlUi/Core/DataModelHandle.h>
#include <algorithm>
#include <asset-factory.hpp>
#include <camera-follow.hpp>
#include <client-def.hpp>
#include <client-pool-obj.hpp>
#include <client-registry.hpp>
#include <control-def.hpp>
#include <crosshair.hpp>
#include <debug-overlay.hpp>
#include <event-queue.hpp>
#include <exchange-sequence.hpp>
#include <impact-fx.hpp>
#include <map>
#include <muzzle-fire.hpp>
#include <net-shared.hpp>
#include <obj-pool-client.hpp>
#include <optional>
#include <random>
#include <ship-panel.hpp>
#include <std-inc.hpp>
#include <task-paths.hpp>
#include <thruster-fire.hpp>
#include <tuple>
#include <world.hpp>

namespace ecs
{
struct Textures;
struct Hull;
struct Station;
}  // namespace ecs

namespace mod
{
class ModManager;
}

namespace ui
{
class UserInterface;
struct InteractEntry;
}

namespace sphyc
{

struct DragSelectionHelper
{
    int32_t secXMin;
    int32_t secXMax;
    int32_t secYMin;
    int32_t secYMax;
    float posXMin;
    float posXMax;
    float posYMin;
    float posYMax;
};

struct ConnectingData
{
    string status;
    string info;
};

struct RealtimeDrawBounds
{
    uint32_t sectorId;
    con::AABB aabb;
};

/** World object which was hit by the pointer. */
struct InteractTarget
{
    enum class Type
    {
        Entity,  // ecs entity, see entityId
        Item,    // item pool object, see poolHandle and item
    };
    Type type;
    def::SectorCoords coords;
    ecs::EntityId entityId = ecs::EntityId::Invalid();
    GenericHandle32 poolHandle = GenericHandle32::Invalid();
    gobj::ItemHandle item = gobj::ItemHandle::Invalid();
};

enum class AfterConnectState
{
    Menu,
    Game
};

struct ClientTransform
{
    // A ship must not blink when the server or the network is slow
    static constexpr long MAX_EXTRAPOLATION = 250000;  // [us]

    ecs::Transform tr;
    uint32_t sectorId;

    struct ExtraParam
    {
        world::World* world;
    };
    ClientTransform mix(const ClientTransform& other,
                        float alpha,
                        const ExtraParam& extra) const
    {
        const float mixRot =
            tr.rot + smath::angleError(other.tr.rot, tr.rot) * alpha;
        // uint32_t newSector = other.sectorId;
        if (sectorId != other.sectorId && extra.world)
        {
            const vec2 prevPosTr =
                extra.world->translateCoords(tr.pos, sectorId, other.sectorId);
            const vec2 moveVec = other.tr.pos - prevPosTr;
            const vec2 interPos = tr.pos + alpha * moveVec;
            const def::SectorPos prevSectorXY =
                extra.world->idToSectorCoords(sectorId);
            const def::SectorCoords coordsTr = extra.world->translateOOBCoords(
                {.pos = prevSectorXY, .sectorPos = interPos});
            return {.tr = {.pos = coordsTr.sectorPos, .rot = mixRot},
                    .sectorId = extra.world->sectorCoordsToId(coordsTr.pos)};
        }
        else
        {
            const vec2 mixPos = glm::mix(tr.pos, other.tr.pos, alpha);
            return {.tr = {.pos = mixPos, .rot = mixRot},
                    .sectorId = other.sectorId};
        }
    }
};

typedef InterpolData<ClientTransform> TransformHist;

/** Local thrust of a ship, delayed like its transform */
struct ClientThrust
{
    static constexpr long MAX_EXTRAPOLATION = 250000;  // [us]
    vec2 thrust;

    struct ExtraParam
    {
    };
    ClientThrust
    mix(const ClientThrust& other, float alpha, const ExtraParam&) const
    {
        // Late samples: no reason to continue the change
        return {glm::mix(thrust, other.thrust, std::min(alpha, 1.0f))};
    }
};
typedef InterpolData<ClientThrust> ThrustHist;

class Model
{
  public:
    Model(ui::UserInterface* userInterface,
          cfg::ConfigManager& config,
          mod::ModManager* modManager,
          gfx::RenderEngine* renderer,
          std::function<void(void)> afterLoadWorldClb,
          ecs::PtrHandle* ptrHandle);
    ~Model();
    void modelLoop(float dt);
    void reset();

    void startLoadingMods();
    void
    drawMap(gfx::RenderEngine& renderer, const glm::vec4& viewRect, float zoom);
    void drawMap(gfx::RenderEngine& renderer);
    void drawThirdPerson(gfx::RenderEngine& renderer);
    /** Selects the debug overlays, subscribes to them if necessary */
    void setOverlays(dbgdraw::Overlays enabled);
    void sendCmdToServer(const std::string& command);
    void checkVersion(const net::ConnectData& connectData,
        AfterConnectState after);
    ConcurrentQueue<net::CmdQueueData> sendQueue;
    ConcurrentQueue<net::CmdQueueData> receiveQueue;

    /** @param add  to the selection, else it is replaced */
    ecs::EntityId clickEntityAtWorldPos(gfx::RenderEngine& renderer,
                                        const def::SectorCoords& sectorCoords,
                                        bool add = false);
    /**
     * Finds the object with a collider (ecs or object pool) at sectorCoords.
     * Currently selected entities are ignored.
     */
    std::optional<InteractTarget>
    pickInteractTarget(gfx::RenderEngine& renderer,
                       const def::SectorCoords& sectorCoords);
    /**
     * Decides which context menu entries are offered, depending on the selected
     * entities and the clicked object. No entries: no context menu.
     */
    vector<ui::InteractEntry> buildInteractMenu(const InteractTarget& target);
    void selectEntitiesInsideRect(const def::SectorCoords& start,
                                  const def::SectorCoords& end);
    void clearSelectedEntities();
    /** Sets the hovered entity, call it in each frame for the pointer */
    void updateHover(gfx::RenderEngine& renderer,
                     const def::SectorCoords& sectorCoords);
    void clearHoveredEntity()
    {
        hoveredEntity = ecs::EntityId::Invalid();
    }
    void clearClickedEntity();
    void selectedEntitiesMoveCmd(def::SectorCoords& sectorCoords, bool queue);
    /** All selected ships fly to the item and collect it */
    void selectedEntitiesCollectCmd(uint32_t sectorId,
                                    const GenericHandle32& item,
                                    bool queue);
    /** @param command  SEL_CMD_FOLLOW or SEL_CMD_ATTACK */
    void selectedEntitiesTargetCmd(uint16_t command,
                                   const ecs::EntityId& target,
                                   bool queue)
    {
        sendTargetCmd(selectedEntities, command, target, queue);
    }
    void sendTargetCmd(const vector<ecs::EntityId>& ships,
                       uint16_t command,
                       const ecs::EntityId& target,
                       bool queue);
    void gotoModdingTools();
    void gotoAtlasDebug();
    void setClientViewRect(const def::ClientViewRect& cvr)
    {
        clientInfo.clientViewRect = cvr;
    }
    void toggleMap();
    void centerViewOnPlayer();
    void setupDataModelConnecting();
    void setCurrentTime(gfx::RenderEngine& renderer, long frametime);
    void shutdownLocalServer();

    def::ThirdPersonControl& getThirdPersonControl()
    {
        return thirdPersonControl;
    }

    /** Actions of the info window for the selected ship */
    void ejectCargo(const GenericHandle& item)
    {
        shipPanel.eject(item);
    }
    void setDefaultTask(const shipdetails::TaskSettings& settings)
    {
        shipPanel.setDefaultTask(settings);
    }
    std::optional<ui::DmShipTask::Values> getShipTaskValues()
    {
        return shipPanel.getTaskValues(*modManager);
    }
    void assignTurret(size_t module, size_t group)
    {
        shipPanel.assignTurret(module, group);
    }
    void configureTurretGroup(size_t group, const ecs::TurretGroup& settings)
    {
        shipPanel.configureTurretGroup(group, settings);
    }
    void setCombat(const ecs::Combat& combat)
    {
        shipPanel.setCombat(combat);
    }
    void setDroneBehaviour(def::DroneType type, def::DroneBehaviour behaviour)
    {
        shipPanel.setDroneBehaviour(type, behaviour);
    }
    void setCollectFilter(const ecs::CollectFilter& filter)
    {
        shipPanel.setCollectFilter(filter);
    }
    /** Name and amount of items at a position, else of the hovered asteroid */
    vector<string> describeObjectsAt(gfx::RenderEngine& renderer,
                                     const def::SectorCoords& sectorCoords);
    const std::vector<ecs::EntityId>& getSelectedEntities() const
    {
        return selectedEntities;
    }
    ecs::EntityId getClickedEntity() const
    {
        return clickedEntity;
    }
    /**
     * Right stick of the controller, y goes down. nullopt: the mouse is used,
     * so there is no crosshair.
     */
    void setAimStick(const std::optional<vec2>& stick)
    {
        aimStick = stick;
    }
    /** Instead of updateHover(), returns false if there is no crosshair */
    bool hoverCrosshairTarget();
    /** Selectable entity below the pointer, may be invalid */
    ecs::EntityId getHoveredEntity() const
    {
        return hoveredEntity;
    }
    const def::WorldShape& getWorldShape() const
    {
        return world.getWorldShape();
    }
    Registry& getRegistry()
    {
        return clientRegistry.getRegistry();
    }
    ecs::EntityId getSelectedEntity() const
    {
        return clientInfo.activeEntity;
    }
    ecs::ClientRegistry* getClientRegistry()
    {
        return &clientRegistry;
    }
    world::World& getWorld()
    {
        return world;
    }
    ecs::AssetFactory* getAssetFactory()
    {
        return &assetFactory;
    }
    const net::TimeSync& getTimeSyncData() const
    {
        return timeSyncData;
    }
    const def::ClientInfo& getClientInfo() const
    {
        return clientInfo;
    }
    ClientGameState getGameState() const
    {
        return gameState;
    }
    bool sectorActive(uint32_t id)
    {
        return std::find(activeSectors.begin(), activeSectors.end(), id)
               != activeSectors.end();
    }
    bool isSelected(ecs::EntityId id)
    {
        return std::find(selectedEntities.begin(), selectedEntities.end(), id)
               != selectedEntities.end();
    }

  private:
    void parseCommandData(const net::CmdQueueData& cmdData);
    void parseCommand(bitsery::Deserializer<InputAdapter>& cmddes,
                      net::SendType sendType,
                      uint16_t cmd,
                      uint8_t flags,
                      size_t dataEndPos);
    void modelLoopMenu(float dt);
    void modelLoopGame(float dt);
    void timeSync();
    void authenticate();
    void handleSlowDump(bitsery::Deserializer<InputAdapter>& cmddes,
                        size_t dataEndPos);
    void handleActiveSectorDump(bitsery::Deserializer<InputAdapter>& cmddes,
                                size_t dataEndPos);
    void reqAllComponents(ecs::EntityId entity);
    void handleReqAllComponentsResp(bitsery::Deserializer<InputAdapter>& cmddes,
                                    size_t dataEndPos);
    void handleDestroyEntity(bitsery::Deserializer<InputAdapter>& cmddes,
                             size_t dataEndPos);
    void handleEcsRealtime(bitsery::Deserializer<InputAdapter>& cmddes,
                           size_t dataEndPos);
    void handleEcsMap(bitsery::Deserializer<InputAdapter>& cmddes,
                      size_t dataEndPos);
    void handleGameEvents(bitsery::Deserializer<InputAdapter>& cmddes,
                          size_t dataEndPos);
    void processEvent(const event::Event& ev);
    /** Plays a sound at a position in the sector. Returns the voice */
    audio::VoiceId
    playSfx(const gobj::SfxRef& sfx, uint32_t sectorId, const vec2& pos);
    /** The sound depends on the objects, the loudness on the energy */
    void playCollisionSfx(const event::Collision& coll, uint32_t sectorId);
    /** Nullptr if the module is no turret */
    const gobj::mdata::Turret* getTurretData(GenericHandle module) const;
    /** World position used by the audio engine */
    glm::dvec2 toGlobalPos(uint32_t sectorId, const vec2& pos) const;
    void updateAudioCamera();
    /** Follows the active ship in the third person view */
    void updateCamera();
    /** Starts, moves and stops the constant sound of all beams */
    void updateBeamSounds();
    /** Has to be called when the game world is not updated anymore */
    void stopSfx();
    /** As updateBeamSounds(), for the thrusters of all audible ships */
    void updateThrusterSounds();
    void deleteOutdatedPoolObjects();
    void handleUpdGeneral(bitsery::Deserializer<InputAdapter>& cmddes,
                          size_t dataEndPos);
    void handleSendOpool(
        bitsery::Deserializer<InputAdapter>& cmddes,
        size_t dataEndPos,
        size_t juckSize,
        std::function<void(world::Sector* sector,
                           bitsery::Deserializer<InputAdapter>& cmddes,
                           long frametime)> clb,
        std::function<void(world::Sector* sector, long time)> onSnapshot);
    void notifyReady();
    void handleActiveEntitySwitched(bitsery::Deserializer<InputAdapter>& cmddes,
                                    size_t dataEndPos);
    void sendOverlaySubscription();
    bool shouldDrawRealtime(gfx::RenderEngine& renderer);
    /** Checks collider (realtime) or map icon. Sets clitr if hit. */
    bool hitTestEntity(gfx::RenderEngine& renderer,
                       game_entity entity,
                       const def::SectorCoords& sectorCoords,
                       ClientTransform& clitr);

    struct ShipLook
    {
        float damage;  // 0..1, wrecks: 1 (burning)..2 (cold)
        float removed = 0.0f;  // 0..1, part which was salvaged
        uint32_t id;   // for a different look of each object

        gfx::RenderEngine::ShipDamage getDamage(uint32_t textureIdx) const;
    };

    /** Selectable entity at a position, may be invalid. Wrecks come last */
    ecs::EntityId findEntityAt(gfx::RenderEngine& renderer,
                               const def::SectorCoords& sectorCoords);
    /** Requests the active, hovered and selected entities from the server */
    void syncShownEntities();

    /** Frames with information for selected and hovered ships */
    void drawSelection(gfx::RenderEngine& renderer);
    /** Tasks of the selected ships */
    void drawTaskPaths(gfx::RenderEngine& renderer);
    /** Only if the selection has changed */
    void subscribeTaskPaths();
    /** Info window on the map, only if exactly one ship is selected */
    /** Items are no entities, only one of them can be selected */
    struct SelectedItem
    {
        uint32_t sectorId;
        GenericHandle32 handle;
        bool operator==(const SelectedItem&) const = default;
    };

    void updateShipPanel();
    /** Info window of the selected asteroid or item */
    void updateObjectInfo();
    /** nullptr if the entity is no asteroid */
    const ecs::Asteroid* findAsteroid(const ecs::EntityId& id);
    bool isWreck(const ecs::EntityId& id);
    /** nullptr if none is selected or if it does not exist anymore */
    const opool::ItemClient* getSelectedItem();
    void selectItem(const SelectedItem& item);
    void drawSelectedItem(gfx::RenderEngine& renderer);
    void drawAsteroidFrame(gfx::RenderEngine& renderer,
                           game_entity entity,
                           bool selected);
    /** Selected ships with turrets for this work, e.g. Mining */
    vector<ecs::EntityId> findSelectedWith(def::DamageType type,
                                           def::DroneType drones);
    /** Selected ships of the same faction, except the target itself */
    vector<ecs::EntityId>
    findHelpers(const ecs::EntityId& target,
                const std::function<bool(const ecs::EntityId&)>& canHelp);
    using ItemCallback = std::function<bool(const GenericHandle32& handle,
                                            const opool::ItemClient& item,
                                            const vec2& pos)>;
    /** Only visible items, until the callback returns false */
    void findItemsAt(gfx::RenderEngine& renderer,
                     const def::SectorCoords& sectorCoords,
                     const ItemCallback& clb);
    void drawSelectionFrame(gfx::RenderEngine& renderer,
                            ecs::EntityId entityId,
                            bool selected);
    // Map drawing
    void drawMapIcons(gfx::RenderEngine& renderer,
                      const vector<RealtimeDrawBounds>& drawBounds);
    // void drawSelected(gfx::RenderEngine& renderer,
    //                   const vector<RealtimeDrawBounds>& drawBounds,
    //                   bool isRealtime);

    // Realtime drawing
    void drawRealtime(gfx::RenderEngine& renderer,
                      const vector<RealtimeDrawBounds>& bounds);
    void createDrawBounds(vector<RealtimeDrawBounds>& bounds, bool realtime);
    void drawRealtimeShips(gfx::RenderEngine& renderer,
                           const vector<RealtimeDrawBounds>& drawBounds);
    // void drawRealtimeStations(gfx::RenderEngine& renderer,
    //    const vector<RealtimeDrawBounds>& drawBounds);
    void drawRealtimeItems(gfx::RenderEngine& renderer,
                           const vector<RealtimeDrawBounds>& drawBounds);
    void drawRealtimeDrones(gfx::RenderEngine& renderer,
                            const vector<RealtimeDrawBounds>& bounds);
    void drawRealtimeProjectiles(gfx::RenderEngine& renderer,
                                 const vector<RealtimeDrawBounds>& drawBounds);
    void applyHullState(const event::HullState& state);
    /**
     * Impact with the properties of the target. Size and color have to be set.
     * @param pos  global
     * @param dir  unit vector, of the shot
     */
    gfx::ImpactFx::Hit
    createImpact(ecs::EntityId target, const glm::dvec2& pos, const vec2& dir);
    /** @param now  at the render time */
    vec2 calcVelocity(const TransformHist& trHist, const ClientTransform& now);
    void drawBeamImpact(const gobj::Beam& beam,
                        uint32_t sectorId,
                        const GenericHandle32& handle,
                        const vec2& start,
                        const vec2& end,
                        float zoom);
    void setHoveredEntity(ecs::EntityId entityId);
    /** Ships, but not of the faction of all selected ones */
    bool canBeAttacked(game_entity target);
    /** Moves the crosshair and aims the turrets of the own ship at it */
    void updateCrosshair(float dt);
    /** Average of the turrets, 0: no projectiles */
    float getProjectileSpeed(game_entity ship);
    void makeWreck(const event::ShipWrecked& ev);
    void applyWreckState(const event::WreckState& state);
    /** Small explosions in wrecks which are salvaged or shot at */
    void updateDamagedWrecks(float dt);
    /** Hides the wreck, small metal parts fly away */
    void breakUpWreck(ecs::EntityId entityId, bool showEffect);
    /** Relative to the object, in its collider */
    vec2 randomPointInside(const ecs::Collider& collider, float radius);
    /** Several explosions on the surface of a destroyed ship, see blasts */
    struct ShipExplosion
    {
        struct Blast
        {
            long time;  // server time
            vec2 pos;   // relative to the ship
            float size;
        };
        ecs::EntityId entity;
        std::vector<Blast> blasts;  // not started yet
        // Last known state of the ship, global
        glm::dvec2 pos = glm::dvec2(0.0);
        float rot = 0.0f;
        vec2 vel = vec2(0.0f, 0.0f);
    };
    /** @param time  of the first explosion, server time */
    void startShipExplosion(ecs::EntityId entityId, long time);
    /** Returns false if the position of the ship is not known */
    bool updateShipExplosion(ShipExplosion& ship);
    void updateShipExplosions();
    /**
     * One explosion with a random sound
     * @param pos   global
     * @param size  radius [m], also for the volume
     */
    void explode(const glm::dvec2& pos, const vec2& vel, float size);
    /** Creates, moves and draws the fire of the thrusters and turrets */
    void drawRealtimeThrusterFire(gfx::RenderEngine& renderer,
                                  const vector<RealtimeDrawBounds>& drawBounds);
    struct ActiveThruster
    {
        game_entity entity;
        uint32_t nozzle;  // 0: of the module, others: reverse thrust
        vec2 pos;         // exhaust point, relative to the ship
        float rot;        // relative to the ship, the fire goes to -y
        float scale;      // of the fire
        const gobj::mdata::ThrusterFire& fire;
        const gobj::SfxRef* sfx;  // nullptr: no own sound
        float level;              // thrust, 0..1
    };
    /** Calls clb(const ActiveThruster&) for all thrusters, also without thrust */
    template <class F>
    void visitThrusters(const ecs::Hull& hull,
                        const ecs::PhyThrust& phyThrust,
                        const vec2& thrust,
                        F&& clb);
    void updateThrusterFire(const ecs::Hull& hull,
                            const ecs::PhyThrust& phyThrust,
                            const vec2& thrust,
                            const ClientTransform& transform,
                            float dt,
                            float zoom);
    void drawRealtimeBeams(gfx::RenderEngine& renderer,
                           const vector<RealtimeDrawBounds>& drawBounds);
    void drawRealtimeAsteroids(gfx::RenderEngine& renderer,
                               const vector<RealtimeDrawBounds>& drawBounds);
    void drawColliders(gfx::RenderEngine& renderer,
                       const vector<RealtimeDrawBounds>& drawBounds);
    void drawTurretAngles(gfx::RenderEngine& renderer,
                          const vector<RealtimeDrawBounds>& drawBounds);
    void drawTexture(gfx::RenderEngine& renderer,
                     const GenericHandle texture,
                     float rot,
                     const vec2& size,
                     const int16_t parentZ,
                     const glm::vec2& worldPos);
    void drawTextures(gfx::RenderEngine& renderer,
                      const ecs::Textures& textures,
                      float rot,
                      const int16_t zIndex,
                      const glm::vec2& worldPos);
    void drawTextures(gfx::RenderEngine& renderer,
                      gobj::TexturesHandle texHandle,
                      float rot,
                      const int16_t parentZ,
                      const glm::vec2& worldPos,
                      const ShipLook* shipLook = nullptr);
    /** Logos of the faction on the free spots of the hull */
    void drawFactionLogos(gfx::RenderEngine& renderer,
                          const gobj::Hull& hull,
                          GenericHandle faction,
                          float rot,
                          const glm::vec2& worldPos,
                          const ShipLook& look);
    void drawModuleTextures(gfx::RenderEngine& renderer,
                            const ecs::Transform& parentTransform,
                            const int16_t parentZ,
                            ecs::Hull& hull,
                            const glm::vec2& worldPos,
                            float damage,
                            float cold,
                            float removed);
    void drawStationTextures(gfx::RenderEngine& renderer,
                             const ecs::Transform& parentTransform,
                             ecs::Station& station,
                             const glm::vec2& sectorOffset);
    void registerConnectSequence();
    uint32_t getActiveSectorId();
    game_entity getActiveEntity();
    void fastClientToServerUpdate();

    cfg::ConfigManager& config;
    float factionLogoOpacity = 0.6f;
    net::TimeSync timeSyncData;
    ClientGameState gameState = ClientGameState::Init;
    AfterConnectState afterConnectState = AfterConnectState::Menu;
    net::ExchangeSequence loadWorldSequence;
    world::World world;
    ui::UserInterface* userInterface;
    mod::ModManager* modManager;
    gfx::RenderEngine* renderer;
    Rml::DataModelHandle rmlModelConnecting;
    ConnectingData connectingData;
    ecs::AssetFactory assetFactory;
    def::ClientInfo clientInfo;
    ecs::ClientRegistry clientRegistry;

    std::function<void(void)> afterLoadWorldClb;
    std::vector<ecs::EntityId>
        selectedEntities;  // todo: sorted with proper binary search enabled??
    ecs::EntityId clickedEntity;
    ecs::EntityId hoveredEntity = ecs::EntityId::Invalid();
    size_t syncIdx = 0;  // next selected entity which is requested

    dbgdraw::Overlays overlays = dbgdraw::NoOverlays;
    DebugOverlay debugOverlay;
    TaskPaths taskPaths;
    std::vector<ecs::EntityId> taskPathShips;  // subscribed
    ItemIcons itemIcons;
    ShipPanel shipPanel{sendQueue, clientRegistry, itemIcons};
    long lastShipPanelUpdate = 0;
    long lastObjectInfoUpdate = 0;
    std::optional<SelectedItem> selectedItem;
    // To show the info of another object at once
    ecs::EntityId shownObject = ecs::EntityId::Invalid();
    std::optional<SelectedItem> shownItem;
    EventQueue eventQueue;
    struct
    {
        struct
        {
            string name;
            float volume = 0.8f;
        } ship, asteroid;  // asteroid: at least one of both is an asteroid
        float minEnergy = 1e5f;  // silent
        float maxEnergy = 3e8f;  // full volume
    } collisionSound;
    struct
    {
        string name;  // without the number
        float volume = 1.0f;
        float fullSize = 40.0f;  // radius with full volume [m]
    } explosionSound;
    std::vector<ShipExplosion> shipExplosions;
    struct DamagedWreck
    {
        ecs::EntityId entity;
        long time;  // of the last damage
    };
    std::unordered_map<uint32_t, DamagedWreck> damagedWrecks;  // key: index
    ui::Crosshair crosshair;
    std::optional<vec2> aimStick;
    bool aimAtAsteroids = true;
    std::minstd_rand rng{std::random_device{}()};
    // Constant sound of audible beams, key: sector and beam handle
    struct BeamSound
    {
        audio::VoiceId voice = 0;
        long lastSeen = 0;
    };
    std::map<std::tuple<uint32_t, uint32_t, uint32_t>, BeamSound> beamSounds;
    struct ThrusterSound
    {
        audio::VoiceId voice = 0;
        float level = 0.0f;  // smoothed thrust
        float target = 0.0f;
        glm::dvec2 pos;
        const gobj::SfxRef* sfx = nullptr;
    };
    std::map<game_entity, ThrusterSound> thrusterSounds;
    size_t maxThrusterSounds = 16;
    long lastThrusterSounds = 0;  // frametime of the last update

    gfx::ParticleSystem particles;
    gfx::ThrusterFire thrusterFire;
    gfx::MuzzleFire muzzleFire;  // of turrets
    gfx::ImpactFx impactFx;
    gfx::EffectParticles effects;  // of both
    float effectsDt = 0.0f;        // time step of this frame [s]
    // Objects which are hit by beams: sector and handle of the beam
    std::map<std::tuple<uint32_t, uint32_t, uint16_t>, ecs::EntityId>
        beamTargets;
    long lastParticleTime = 0;  // server time [us]

    gfx::CameraFollow cameraFollow;
    game_entity followedEntity = entt::null;
    long lastCameraTime = 0;  // server time [us]

    long lastReqAllComponents;
    long lastFastCliServ;
    long lastTSync;
    long lastPoolCleanup = 0;

    def::ThirdPersonControl thirdPersonControl;
    bool wasThirdPerson = false;  // at the last update of the server
    uint16_t intFastCliServ;
    long realtimeDelay;
    float realtimeZoomThr;
    long mapDelay;

    vector<uint32_t> activeSectors;
    long frametime;
    long rendertime;

    ecs::PtrHandle* ptrHandle;
};

}  // namespace sphyc

#endif
