#ifndef PTR_HANDLE_HPP
#define PTR_HANDLE_HPP

#include <damage-factors.hpp>
#include <entt/entt.hpp>
#include <std-inc.hpp>
#ifdef SERVER
#include "systems.hpp"
namespace sphys
{
class Engine;
class EventDispatcher;
}
namespace ai
{
class TaskSystem;
}
namespace ecs
{
class CollisionLayerMat;
class ComponentFactory;
}  // namespace ecs
#elif CLIENT
#include <localisation.hpp>
#include <save-manager.hpp>
namespace sphyc
{
class Client;
class Model;
}
namespace ui
{
class MainWindow;
class UserInterface;
}  // namespace ui
namespace gfx
{
}
#endif

namespace sthread
{
class WorkDistributor;
}

namespace con
{
template <typename T> class ItemLib;
}

namespace gobj
{
struct Collider;
}

namespace world
{
class World;
}

namespace mod
{
class ModManager;
}

namespace audio
{
class AudioEngine;
}

namespace ecs
{
class RegistryMapping;
struct System;

struct PtrHandle
{
    world::World* world;
    mod::ModManager* modManager;
    // Shared fields must precede SERVER/CLIENT-only members (see
    // cmake/SphyTargetKind.cmake).
    uint32_t frameCnt;
#ifdef SERVER
    sthread::WorkDistributor* workDistributor;
    con::ItemLib<gobj::Collider>* colliderLib = nullptr;
    RegistryMapping* registryMapping;
    Systems* systems;
    sphys::Engine* engine;
    float kpThrust;
    float kpTurn;
    float angDrag;
    float linDrag;
    float minFaceTargetDist;
    float miningRate;
    float itemLifetime;
    // Mined items belong to the faction of the ship [us], 0: never
    long itemReservation = 0;
    // Ejected cargo can not be collected for this time [us]
    long ejectReservation = 0;
    float ejectSpeed = 0.0f;     // away from the ship [m/s]
    float wreckLifetime = 0.0f;  // [s]
    float wreckHealth = 0.0f;    // part of the hull points of the ship
    float wreckScrap = 0.0f;     // factor for the amount, 0: none
    std::string wreckScrapItem;  // name of the item
    float salvageRate = 1.0f;    // factor for the damage of salvaging turrets
    // Stacks which are left in a wreck, relative to the ones it lost before
    float salvageScrap = 0.0f;
    // What these stacks contain: name of the item, weight
    std::vector<std::pair<std::string, float>> salvageItems;
    float cargoLost = 0.0f;     // part of the cargo of a destroyed ship
    float cargoSpilled = 0.0f;  // at once, part of the remaining cargo
    float cargoScrap = 0.0f;    // volume of the scrap, part of the lost cargo
    std::vector<std::pair<std::string, float>> cargoScrapItems;  // as above
    float volumeMultiplier;
    std::string fuelItem;          // name of the item for the thrusters
    float fuelConsumption = 0.0f;  // [volume per s and MN], 0: none
    float fuelInitial = 0.0f;      // new ships, part of the tank in the hull
    DamageFactors damageFactors;
    float shieldRecharge = 0.0f;  // part of the shield per second, 0: never
    long shieldDelay = 0;         // after the last hit [us]
    uint32_t supplyStack = 1;     // items which are pushed at once
    // Ships get fuel below and up to these parts of the tank in their hull
    float refuelBelow = 0.5f;
    float refuelTo = 1.0f;
    float supplyReserve = 0.5f;  // part of the own tank supply ships keep
    float droneRange = 0.0f;     // drones work in this area around ships [m]
    long taskTimeout = 0;  // tasks without progress are removed [us], 0: never
    long simTime = 0;  // server time of the current tick [us]
    sphys::EventDispatcher* events = nullptr;
    ai::TaskSystem* taskSystem;
    ecs::CollisionLayerMat* collisionLayerMat;
    ecs::ComponentFactory* componentFactory;
#elif CLIENT
    ui::MainWindow* mainWin;
    sphyc::Model* model;
    sphyc::Client* client;
    sphyc::SaveManager* saveManager;
    ui::Localisation* locale;
    ui::UserInterface* userInterface;
    audio::AudioEngine* audio;
#endif
};

}  // namespace ecs

#endif
