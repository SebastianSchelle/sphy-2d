#ifndef PTR_HANDLE_HPP
#define PTR_HANDLE_HPP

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
    float wreckLifetime = 0.0f;  // [s]
    float wreckHealth = 0.0f;    // part of the hull points of the ship
    float volumeMultiplier;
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
