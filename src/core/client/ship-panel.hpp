#ifndef SHIP_PANEL_HPP
#define SHIP_PANEL_HPP

#include "item-icons.hpp"
#include <client-registry.hpp>
#include <dm-collect-filter.hpp>
#include <dm-ship-info.hpp>
#include <dm-ship-task.hpp>
#include <mod-manager.hpp>
#include <optional>
#include <ship-details.hpp>
#include <std-inc.hpp>

namespace sphyc
{

/**
 * Data of the info window for a single selected ship. Most of it is part of
 * the synchronised components, for the rest see ship-details.hpp.
 */
class ShipPanel
{
  public:
    ShipPanel(ConcurrentQueue<net::CmdQueueData>& sendQueue,
              ecs::ClientRegistry& clientRegistry,
              ItemIcons& icons)
        : sendQueue(sendQueue), clientRegistry(clientRegistry), icons(icons)
    {
    }

    /** Subscribes to its details, Invalid: none */
    void setShip(const ecs::EntityId& id);
    const ecs::EntityId& getShip() const
    {
        return ship;
    }
    bool isShip(const ecs::EntityId& id);
    void receive(bitsery::Deserializer<InputAdapter>& cmddes);
    /** True once after new details have arrived */
    bool takeUpdate()
    {
        return std::exchange(updated, false);
    }
    /** @param playerFaction  only its ships can be commanded */
    ui::ShipInfoValues describe(mod::ModManager& modManager,
                                const GenericHandle& playerFaction);
    ui::DmCollectFilter::Values
    describeFilter(mod::ModManager& modManager,
                   const GenericHandle& playerFaction);
    void clear();

    void eject(const GenericHandle& item);
    void setDefaultTask(const shipdetails::TaskSettings& settings);
    /** For the window of the default task, empty without details */
    std::optional<ui::DmShipTask::Values>
    getTaskValues(mod::ModManager& modManager);
    /** @param module  index of Hull::modules */
    void assignTurret(size_t module, size_t group);
    void configureTurretGroup(size_t group, const ecs::TurretGroup& settings);

    void setCollectFilter(const ecs::CollectFilter& filter);
    void setCombat(const ecs::Combat& combat);
    void setDroneBehaviour(def::DroneType type, def::DroneBehaviour behaviour);

  private:
    /** In the order of their types, all of a hangar */
    vector<ui::ShipDroneValues> describeDrones(mod::ModManager& modManager,
                                               const ecs::Hangar& hangar);
    /** All types, sorted by category and name */
    vector<ui::ShipCollectItem> getCollectItems(mod::ModManager& modManager);
    uint64_t getShipKey() const;
    ui::ShipTask describeTask(mod::ModManager& modManager,
                              const shipdetails::Task& task);
    string getEntityName(mod::ModManager& modManager, const ecs::EntityId& id);

    ConcurrentQueue<net::CmdQueueData>& sendQueue;
    ecs::ClientRegistry& clientRegistry;
    ecs::EntityId ship = ecs::EntityId::Invalid();
    std::optional<shipdetails::Details> details;
    bool updated = false;
    ItemIcons& icons;
};

}  // namespace sphyc

#endif
