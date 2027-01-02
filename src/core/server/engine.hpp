#ifndef ENGINE_HPP
#define ENGINE_HPP

#include "comp-ai.hpp"
#include "comp-ident.hpp"
#include "comp-struct.hpp"
#include "debug-stream.hpp"
#include "ecs.hpp"
#include "entity-spawner.hpp"
#include "event-dispatcher.hpp"
#include "lib-modules.hpp"
#include "lib-projectile.hpp"
#include "registry-mapping.hpp"
#include "std-inc.hpp"
#include "systems.hpp"
#include "world-def.hpp"
#include "world-setup.hpp"
#include <asset-factory.hpp>
#include <atomic>
#include <boost/asio.hpp>
#include <boost/container/vector.hpp>
#include <client-def.hpp>
#include <cmd-options.hpp>
#include <command-node.hpp>
#include <config-manager/config-manager.hpp>
#include <control-def.hpp>
#include <cstdint>
#include <faction.hpp>
#include <functional>
#include <item-lib.hpp>
#include <lib-hull.hpp>
#include <memory>
#include <mod-manager.hpp>
#include <net-shared.hpp>
#include <protocol.hpp>
#include <ptr-handle.hpp>
#include <rand-gen.hpp>
#include <ship-details.hpp>
#include <string>
#include <task-system.hpp>
#include <work-distributor.hpp>
#include <world.hpp>

namespace ecs
{
struct PtrHandle;
}

namespace sphys
{

typedef std::function<void(const net::ConnectData* connectData,
                           ecs::PtrHandle* ptrHandle)>
    ClientDumpFunction;
typedef std::function<void(const net::ConnectData* connectData,
                           uint32_t sectorId,
                           ecs::PtrHandle* ptrHandle)>
    ActiveSectorUpdateFunction;
struct CompClientDump
{
    string componentName;
    ClientDumpFunction function;
};
struct CompActiveSectorUpdate
{
    string componentName;
    ActiveSectorUpdateFunction function;
};

enum class EngineState
{
    Init,
    LoadMods,
    LoadWorld,
    CreateWorld,
    Running,
    Paused,
    Stopped,
    Error,
};

enum class DumpFilter
{
    All,
    Selectable,
};

class Engine
{
  public:
    Engine(const sphy::CmdLinOptionsServer& options,
           cfg::ConfigManager& config);
    ~Engine();
    /** Runs the engine in the calling thread until stop, then saves the game */
    void run();
    /** Requests run to return, may be called from any thread */
    void stop();
    def::ClientInfoHandle registerClient(const def::ClientInfo& clientInfo);
    void saveGame();
    ecs::EntityId spawnShipHull(world::Sector* sector,
                                gobj::HullHandle hullHandle);
    ecs::EntityId spawnModule(world::Sector* sector,
                              ecs::EntityId parent,
                              gobj::ModuleHandle modHandle,
                              uint32_t slotIdx);
    ecs::EntityId spawnAsteroid(world::Sector* sector,
                                gobj::AsteroidHandle asteroidHandle);

    ConcurrentQueue<net::CmdQueueData> sendQueue;
    ConcurrentQueue<net::CmdQueueData> receiveQueue;
    template <class T> void registerSlowDumpComponent();
    template <class T>
    void registerActiveSectorDumpComponent(DumpFilter filter = DumpFilter::All);
    void broadcastEntityToClients(ecs::EntityId entityId);
    void broadcastEntityDestructionToClients(ecs::EntityId entityId);

  private:
    void engineLoop();
    void startFromFolder();
    void parseCommandData(const net::CmdQueueData& cmdData);
    void parseCommand(bitsery::Deserializer<InputAdapter>& cmddes,
                      std::string& uuid,
                      const udp::endpoint* udpEndpoint,
                      net::TcpConnection* tcpConnection,
                      def::ClientInfoHandle handle,
                      def::ClientInfo* clientInfo,
                      net::SendType sendType,
                      uint16_t cmd,
                      uint8_t flags,
                      size_t dataEndPos);
    // void parseCommand(const net::CmdQueueData& cmdData);
    void initPost();
    bool loadFromFolder();
    bool createFromConfig();
    bool loadWorld();
    bool saveWorld();
    bool createWorld();
    bool loadMods();
    void update(float dt);
    /** False if it does not exist or is a wreck */
    bool isShipAlive(ecs::EntityId entityId);
    void postWorldSetup();
    void registerConsoleCommands();
    void sendProjectileInfo(def::ClientInfo* client);
    template <class T>
    void sendOpoolData(
        def::ClientInfo* client,
        world::Sector* sector,
        long frametime,
        uint16_t startId,
        size_t junkSize,
        std::function<void(bitsery::Serializer<OutputAdapter>& ser,
                           T&,
                           typename con::FreeVec<T>::Handle handle)> serClb);
    template <class T>
    void sendOpoolChanges(
        def::ClientInfo* client,
        world::Sector* sector,
        opool::ObjectPool<T>& pool,
        long frametime,
        uint16_t cmdId,
        size_t junkSize,
        std::function<void(bitsery::Serializer<OutputAdapter>& ser,
                           T&,
                           typename con::FreeVec<T>::Handle handle)> serClb);
    void runConnectedClientWorkSequencers();
    void handleTcpDisconnect(net::TcpConnection* conn,
                             def::ClientInfoHandle disconnectedHandle);
    void sendAllEnttComponents(def::ClientInfo* clientInfo,
                               net::TcpConnection* conn);
    void sendAllComponents(ecs::EntityId entityId, net::TcpConnection* conn);
    void sendAllComponents(world::Sector* sector,
                           ecs::EntityId entityId,
                           entt::entity entity,
                           net::TcpConnection* conn);
    void populateWorld();
    void populateFactions();
    /** Spawns the exactly defined objects, returns the ship of the player */
    ecs::EntityId populateFromSetup();
    /** Returns the first ship if needPlayerShip is set */
    /** Up to max of some items which fit into the storage */
    void addRandomCargo(ecs::EntityId ship, world::Sector& sector, int max);
    ecs::EntityId populateRandom(bool needPlayerShip,
                                 dipl::FactionHandle playerFaction);
    ecs::EntityId spawnSetupShip(const ShipSetup& ship, uint32_t idx);
    /** At an exact position instead of its placement, with subordinates */
    ecs::EntityId spawnSetupShip(const ShipSetup& ship,
                                 gobj::ShipRecipeHandle recipe,
                                 const def::SectorCoords& coords,
                                 float rot,
                                 const vec2& vel,
                                 const string& faction);
    void spawnSubordinates(const ShipSetup& ship,
                           gobj::ShipRecipeHandle recipe,
                           ecs::EntityId superior,
                           const def::SectorCoords& coords,
                           float rot,
                           const vec2& vel,
                           const string& faction);
    /** Radius of the hull, 0 if the recipe is unknown */
    float getRecipeSize(gobj::ShipRecipeHandle recipe);
    /** Races with ships, for the factions with a random one */
    void pickRaces(vector<gobj::RaceHandle>& races);
    bool hasRole(const gobj::ShipRecipe& recipe, RandomShipSetup::Role role);
    /** The defined recipe or a random one of the race of the faction */
    gobj::ShipRecipeHandle pickRecipe(const ShipSetup& ship,
                                      const string& faction);
    /** Replaces the drones in the hangar of a new ship */
    void
    setDrones(entt::registry& reg, entt::entity entity, const ShipSetup& ship);
    void spawnSetupAsteroid(const AsteroidSetup& asteroid, uint32_t idx);
    void spawnSetupItem(const ItemSetup& item, uint32_t idx);
    dipl::FactionHandle getFactionHandle(const string& id) const;
    world::Sector* getSetupSector(const def::SectorPos& pos);
    void setDefaultTask(world::Sector* sector,
                        ecs::EntityId entityId,
                        const ai::taskdata::TaskData& task);
    /** @param queue  after the current tasks, else they are replaced */
    /** Tasks of the ships which the client has selected */
    void clientUpdTaskPaths(def::ClientInfo* clientInfo, long frametime);
    /** Of the ship which is shown in the info window of the client */
    void clientUpdShipDetails(def::ClientInfo* clientInfo);
    /** Only for ships of the own faction, null if it is not allowed */
    world::Sector* findCommandedShip(const def::ClientInfo* clientInfo,
                                     ecs::EntityId shipId,
                                     entt::entity& ship);
    /** Puts cargo into space, behind the ship */
    void ejectCargo(const def::ClientInfo* clientInfo,
                    ecs::EntityId shipId,
                    gobj::ItemHandle itemHandle,
                    uint32_t quantity);
    void setShipDefaultTask(const def::ClientInfo* clientInfo,
                            ecs::EntityId shipId,
                            const shipdetails::TaskSettings& settings);
    /** Sends the details and tasks of all selected ships at once */
    void updateShipInfos();
    /** Ends the manual control of the ship by a player */
    void startAutopilot(ecs::EntityId entityId, ecs::Ai& ai);
    void addShipTask(ecs::EntityId entityId,
                     const ai::taskdata::TaskData& task,
                     bool queue);
    /** All turrets aim at the pointer of the player and are fired by it */
    void setPlayerTurrets(ecs::EntityId shipId);
    void handleThirdPersonControl(def::ClientInfo* clientInfo,
                                  net::TcpConnection* conn);
    void markPlayerSectors();

    void loadCollisionMatrix();
    void
    forActiveClients(std::function<void(def::ClientInfo* clientInfo)> callback);

    void clientUpd(long frameTime);
    /** Exact first and last sample of objects created or destroyed this tick */
    void clientUpdRealtimeChangedOpoolObjs(def::ClientInfo* clientInfo,
                                           long frametime);
    void clientUpdRealtimeAddObjectdata(prot::MsgComposer& mc,
                                        entt::registry* reg,
                                        world::Sector* sector,
                                        long frametime,
                                        entt::entity entity,
                                        ecs::EntityId entityId,
                                        bool isAttachment = false);
    void clientUpdRealtime(def::ClientInfo* clientInfo, long frameTime);
    /** All beams in hearing distance, or only new and destroyed ones */
    void
    clientUpdBeams(def::ClientInfo* clientInfo, long frametime, bool snapshot);
    /** Ships which are not visible, but their thrusters are audible */
    void clientUpdAudibleShips(def::ClientInfo* clientInfo, long frametime);
    void clientUpdGeneral(def::ClientInfo* clientInfo, long frametime);
    void clientUpdMapAddObjectdata(prot::MsgComposer& mc,
                                   entt::registry* reg,
                                   world::Sector* sector,
                                   long frametime,
                                   entt::entity entity,
                                   ecs::EntityId entityId);
    void clientUpdMap(def::ClientInfo* clientInfo, long frameTime);

    const sphy::CmdLinOptionsServer& options;
    std::atomic<bool> stopRequested{false};
    con::ItemLib<def::ClientInfo> clientLib;
    std::vector<def::ClientInfoHandle> connectedClientHandles;
    std::vector<def::ClientInfoHandle> activeClientHandles;
    mod::ModManager modManager;
    sthread::WorkDistributor workDistributor;
    con::ItemLib<dipl::Faction> factions;

    EngineState state;
    world::World world;
    ecs::RegistryMapping registryMapping;
    ecs::Systems systems;
    cfg::ConfigManager saveConfig;
    cfg::ConfigManager& config;
    ecs::ComponentFactory componentFactory;
    vector<ecs::EntityId> globalEntityIds;
    vector<entt::entity> globalEntities;
    ecs::PtrHandle* ptrHandle;
    cmd::CommandManager commandManager;
    SaveType saveType = SaveType::Normal;
    WorldSetup worldSetup;

    vector<CompClientDump> slowDumpComponents;
    vector<CompActiveSectorUpdate> activeSectorUpdates;
    float filteredFps = 0.0f;
    float maxFps;
    long intAutosave;
    long intMap;
    long intGeneral;
    long intRealtime;
    long intDebug;
    long intTaskPaths;
    long intShipDetails;
    DebugStream debugStream;
    EventDispatcher eventDispatcher;

    ecs::CollisionLayerMat collisionLayerMat;

    float itemLifetime;
    ai::TaskSystem taskSystem;
    def::ClientViewRect lastClientViewRect;

    misc::RandGen randWorldGen;
    misc::RandGen randTest;

    float realtimeZoomThr;
    std::set<uint32_t> playerSectors;
};

}  // namespace sphys

#endif
