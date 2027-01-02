#ifndef DM_SHIP_INFO_HPP
#define DM_SHIP_INFO_HPP

#include "dm-check-button.hpp"
#include "dm-combat.hpp"
#include "widgets.hpp"
#include <RmlUi/Core/DataModelHandle.h>
#include <comp-hangar.hpp>
#include <comp-turret-groups.hpp>
#include <optional>
#include <std-inc.hpp>

namespace ui
{

struct ShipTask
{
    string title;
    string info;  // target or position, may be empty

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<ShipTask>())
        {
            handle.RegisterMember("title", &ShipTask::title);
            handle.RegisterMember("info", &ShipTask::info);
        }
        constructor.RegisterArray<vector<ShipTask>>();
    }
};

/** Used and maximum volume of a storage type */
struct ShipCargoVolume
{
    string label;
    string used;
    string capacity;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<ShipCargoVolume>())
        {
            handle.RegisterMember("label", &ShipCargoVolume::label);
            handle.RegisterMember("used", &ShipCargoVolume::used);
            handle.RegisterMember("capacity", &ShipCargoVolume::capacity);
        }
        constructor.RegisterArray<vector<ShipCargoVolume>>();
    }
};

struct ShipCargoItem
{
    string icon;  // path, relative to the documents
    string name;
    string quantity;
    string tooltip;
    widget::Button eject;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<ShipCargoItem>())
        {
            handle.RegisterMember("icon", &ShipCargoItem::icon);
            handle.RegisterMember("name", &ShipCargoItem::name);
            handle.RegisterMember("quantity", &ShipCargoItem::quantity);
            handle.RegisterMember("tooltip", &ShipCargoItem::tooltip);
            handle.RegisterMember("eject", &ShipCargoItem::eject);
        }
        constructor.RegisterArray<vector<ShipCargoItem>>();
    }
};

/** As known by the server */
struct ShipTurretValues
{
    string name;
    size_t module = 0;  // index of Hull::modules
    size_t group = 0;
};

struct ShipDroneValues
{
    string name;
    def::DroneType type = def::DroneType::Mining;
    int active = 0;
    int docked = 0;
    int charging = 0;     // part of the docked ones
    float volume = 0.0f;  // of a single one [m^3]
};

using ShipTurretGroups =
    std::array<ecs::TurretGroup, ecs::TurretGroups::kMaxGroups>;

/** Everything that is periodically refreshed while the window is visible */
struct ShipInfoValues
{
    uint64_t shipId = 0;  // another one resets the settings of the window
    string name;
    string shipClass;
    string faction;
    ShipTask currentTask;
    ShipTask defaultTask;
    vector<ShipTask> taskStack;  // after the current task
    vector<ShipCargoVolume> volumes;
    vector<ShipCargoItem> items;
    vector<ShipTurretValues> turrets;
    ShipTurretGroups turretGroups;
    bool canConfigure = false;  // the default task
    bool canArm = false;        // change the turret groups
    bool canFilter = false;     // change the collect filter
    ecs::Combat combat;
    bool canFight = false;  // change the combat settings
    vector<ShipDroneValues> drones;
    decltype(ecs::Hangar::behaviour) droneBehaviour{};
    float hangarCapacity = 0.0f;  // [m^3], 0: no hangar
    bool canDrone = false;        // change the behaviour

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        ShipTask::RegisterType(constructor);
        ShipCargoVolume::RegisterType(constructor);
        ShipCargoItem::RegisterType(constructor);
        if (auto handle = constructor.RegisterStruct<ShipInfoValues>())
        {
            handle.RegisterMember("name", &ShipInfoValues::name);
            handle.RegisterMember("shipClass", &ShipInfoValues::shipClass);
            handle.RegisterMember("faction", &ShipInfoValues::faction);
            handle.RegisterMember("currentTask", &ShipInfoValues::currentTask);
            handle.RegisterMember("defaultTask", &ShipInfoValues::defaultTask);
            handle.RegisterMember("taskStack", &ShipInfoValues::taskStack);
            handle.RegisterMember("volumes", &ShipInfoValues::volumes);
            handle.RegisterMember("items", &ShipInfoValues::items);
            handle.RegisterMember("canArm", &ShipInfoValues::canArm);
        }
    }
};

/** Row of the table with a column for each group */
struct ShipTurret
{
    string label;  // number and installed module
    vector<CheckButton> cells;  // args: turret and group

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<ShipTurret>())
        {
            handle.RegisterMember("label", &ShipTurret::label);
            handle.RegisterMember("cells", &ShipTurret::cells);
        }
        constructor.RegisterArray<vector<ShipTurret>>();
    }
};

/** Settings of all turrets of a group */
struct ShipTurretGroup
{
    string label;
    bool visible = true;
    bool hasPriority = false;
    bool hasRange = false;
    string info;  // explains the behaviour
    widget::Select behaviour;
    widget::Select priority;
    widget::Select range;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<ShipTurretGroup>())
        {
            handle.RegisterMember("label", &ShipTurretGroup::label);
            handle.RegisterMember("visible", &ShipTurretGroup::visible);
            handle.RegisterMember("hasPriority", &ShipTurretGroup::hasPriority);
            handle.RegisterMember("hasRange", &ShipTurretGroup::hasRange);
            handle.RegisterMember("info", &ShipTurretGroup::info);
            handle.RegisterMember("behaviour", &ShipTurretGroup::behaviour);
            handle.RegisterMember("priority", &ShipTurretGroup::priority);
            handle.RegisterMember("range", &ShipTurretGroup::range);
        }
        constructor.RegisterArray<vector<ShipTurretGroup>>();
    }
};

/** All drones of one kind */
struct ShipDrones
{
    string label;
    int active = 0;
    int docked = 0;
    int charging = 0;  // part of the docked ones
    string volume;     // of all of them

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<ShipDrones>())
        {
            handle.RegisterMember("label", &ShipDrones::label);
            handle.RegisterMember("active", &ShipDrones::active);
            handle.RegisterMember("docked", &ShipDrones::docked);
            handle.RegisterMember("charging", &ShipDrones::charging);
            handle.RegisterMember("volume", &ShipDrones::volume);
        }
        constructor.RegisterArray<vector<ShipDrones>>();
    }
};

/** For all drones of a type */
struct ShipDroneBehaviour
{
    def::DroneType type = def::DroneType::Mining;
    string label;
    string info;  // explains the behaviour
    widget::Select behaviour;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<ShipDroneBehaviour>())
        {
            handle.RegisterMember("label", &ShipDroneBehaviour::label);
            handle.RegisterMember("info", &ShipDroneBehaviour::info);
            handle.RegisterMember("behaviour", &ShipDroneBehaviour::behaviour);
        }
        constructor.RegisterArray<vector<ShipDroneBehaviour>>();
    }
};

/** Info window of the selected ship */
struct DmShipInfo
{
    static constexpr const char* kEjectId = "ship-eject";
    static constexpr const char* kConfigId = "ship-default-task-config";
    static constexpr const char* kTurretId = "ship-turrets";
    static constexpr const char* kGroupId = "ship-turret-group";
    static constexpr const char* kFilterId = "ship-collect-filter-open";
    static constexpr const char* kDroneId = "ship-drones";

    struct Assignment
    {
        size_t module;
        size_t group;
    };
    struct DroneChange
    {
        def::DroneType type;
        def::DroneBehaviour behaviour;
    };
    using GroupChanges = vector<std::pair<size_t, ecs::TurretGroup>>;

    ShipInfoValues values;
    widget::Button config{.id = kConfigId, .icon = "settings.png"};
    widget::Button filter{.id = kFilterId, .icon = "filter.png"};
    vector<string> groupNumbers;  // heads of the columns
    vector<ShipTurret> turrets;
    vector<ShipTurretGroup> turretGroups;
    CombatSettings combat;
    vector<ShipDrones> drones;
    string hangarSpace;  // used and maximum volume, empty without a hangar
    vector<ShipDroneBehaviour> droneBehaviours;

    /** @param now  [us] */
    void setValues(ShipInfoValues&& newValues, long now)
    {
        const bool newShip = values.shipId != newValues.shipId;
        const bool rebuild = turretGroups.empty() || newShip
                             || !std::ranges::equal(values.turrets,
                                                    newValues.turrets,
                                                    {},
                                                    &ShipTurretValues::name,
                                                    &ShipTurretValues::name);
        // The server needs some time for the changes of the player
        if (!rebuild && now < pendingUntil)
        {
            for (size_t i = 0; i < newValues.turrets.size(); ++i)
            {
                newValues.turrets[i].group = values.turrets[i].group;
            }
            newValues.turretGroups = values.turretGroups;
        }
        if (!newShip && now < combatPendingUntil)
        {
            newValues.combat = values.combat;
        }
        if (!newShip && now < dronePendingUntil)
        {
            newValues.droneBehaviour = values.droneBehaviour;
        }
        values = std::move(newValues);
        combat.show(values.combat, values.canFight);
        config.disabled = !values.canConfigure;
        filter.disabled = !values.canFilter;
        if (rebuild)
        {
            pendingUntil = 0;
            buildWidgets();
        }
        showTurretValues();
        showDrones();
    }

    /** Has to be called after the behaviour of a type has been changed */
    vector<DroneChange> takeDroneChanges(long now)
    {
        vector<DroneChange> changes;
        for (const auto& entry : droneBehaviours)
        {
            auto& current = values.droneBehaviour[(size_t)entry.type];
            size_t number = 0;
            if (values.canDrone && readNumber(entry.behaviour.value, number)
                && number < (size_t)def::DroneBehaviour::Count
                && (def::DroneBehaviour)number != current)
            {
                current = (def::DroneBehaviour)number;
                changes.push_back({entry.type, current});
            }
        }
        if (!changes.empty())
        {
            dronePendingUntil = now + kMaxDelay;
            showDrones();
        }
        return changes;
    }

    /** The player has changed a combat setting, false if nothing is new */
    bool updateCombat(long now)
    {
        const auto settings = combat.read(values.combat);
        if (!values.canFight || settings == values.combat)
        {
            return false;
        }
        values.combat = settings;
        combatPendingUntil = now + kMaxDelay;
        combat.show(values.combat, values.canFight);
        return true;
    }

    /**
     * The player has clicked a cell of the table, each turret has one group
     * @return empty if nothing has changed
     */
    std::optional<Assignment>
    selectGroup(const string& turretIdx, const string& groupIdx, long now)
    {
        size_t turret = 0;
        size_t group = 0;
        if (!values.canArm || !readNumber(turretIdx, turret)
            || !readNumber(groupIdx, group) || turret >= values.turrets.size()
            || group >= turretGroups.size()
            || values.turrets[turret].group == group)
        {
            return std::nullopt;
        }
        values.turrets[turret].group = group;
        pendingUntil = now + kMaxDelay;
        showTurretValues();
        return Assignment{values.turrets[turret].module, group};
    }

    /** Has to be called after the settings of a group have been changed */
    GroupChanges takeGroupChanges(long now)
    {
        GroupChanges changes;
        if (!values.canArm)
        {
            return changes;
        }
        for (size_t i = 0; i < turretGroups.size(); ++i)
        {
            const auto& widgets = turretGroups[i];
            auto group = values.turretGroups[i];
            size_t number = 0;
            if (readNumber(widgets.behaviour.value, number))
            {
                group.behaviour = (ecs::TurretBehaviour)number;
            }
            if (readNumber(widgets.priority.value, number))
            {
                group.priority = (ecs::TargetPriority)number;
            }
            if (readNumber(widgets.range.value, number))
            {
                group.range = (uint8_t)number;
            }
            if (group.isValid() && group != values.turretGroups[i])
            {
                values.turretGroups[i] = group;
                changes.emplace_back(i, group);
            }
        }
        if (!changes.empty())
        {
            pendingUntil = now + kMaxDelay;
            showTurretValues();
        }
        return changes;
    }

    /** Widget types have to be registered before, see DmWindow */
    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        constructor.RegisterArray<vector<string>>();
        CheckButton::RegisterType(constructor);
        CombatSettings::RegisterType(constructor);
        ShipInfoValues::RegisterType(constructor);
        ShipTurret::RegisterType(constructor);
        ShipTurretGroup::RegisterType(constructor);
        ShipDroneBehaviour::RegisterType(constructor);
        ShipDrones::RegisterType(constructor);
        if (auto handle = constructor.RegisterStruct<DmShipInfo>())
        {
            handle.RegisterMember("values", &DmShipInfo::values);
            handle.RegisterMember("config", &DmShipInfo::config);
            handle.RegisterMember("filter", &DmShipInfo::filter);
            handle.RegisterMember("groupNumbers", &DmShipInfo::groupNumbers);
            handle.RegisterMember("turrets", &DmShipInfo::turrets);
            handle.RegisterMember("turretGroups", &DmShipInfo::turretGroups);
            handle.RegisterMember("combat", &DmShipInfo::combat);
            handle.RegisterMember("drones", &DmShipInfo::drones);
            handle.RegisterMember("hangarSpace", &DmShipInfo::hangarSpace);
            handle.RegisterMember("droneBehaviours",
                                  &DmShipInfo::droneBehaviours);
        }
    }

  private:
    static constexpr long kMaxDelay = 1500000;  // of the server [us]

    long pendingUntil = 0;  // shows the changes of the player until then [us]
    long combatPendingUntil = 0;
    long dronePendingUntil = 0;

    void showDrones()
    {
        struct Texts
        {
            const char* label;
            const char* work;
            const char* info;
        };
        static constexpr std::array<Texts,
                                    (size_t)def::DroneType::NumDroneTypes>
            texts = {Texts{"[shipinfo.drones.mining]",
                           "[shipinfo.behaviour.mine]",
                           "[shipinfo.drones.mining.info]"},
                     Texts{"[shipinfo.drones.salvage]",
                           "[shipinfo.behaviour.salvage]",
                           "[shipinfo.drones.salvage.info]"},
                     Texts{"[shipinfo.drones.combat]",
                           "[shipinfo.behaviour.attack]",
                           "[shipinfo.drones.combat.info]"},
                     Texts{"[shipinfo.drones.freight]",
                           "[shipinfo.behaviour.collect]",
                           "[shipinfo.drones.freight.info]"},
                     Texts{"[shipinfo.drones.repair]",
                           "[shipinfo.behaviour.repair]",
                           "[shipinfo.drones.repair.info]"}};
        drones.clear();
        float used = 0.0f;
        vector<def::DroneType> types;
        for (const auto& drone : values.drones)
        {
            const float volume =
                float(drone.active + drone.docked) * drone.volume;
            used += volume;
            drones.push_back({.label = drone.name,
                              .active = drone.active,
                              .docked = drone.docked,
                              .charging = drone.charging,
                              .volume = fmt::format("{:.0f}", volume)});
            if (!std::ranges::contains(types, drone.type))
            {
                types.push_back(drone.type);
            }
        }
        hangarSpace =
            values.hangarCapacity > 0.0f
                ? fmt::format("{:.0f} / {:.0f}", used, values.hangarCapacity)
                : "";
        // An open list of options must not be rebuilt all the time
        if (!std::ranges::equal(
                types, droneBehaviours, {}, {}, &ShipDroneBehaviour::type))
        {
            droneBehaviours.clear();
            for (const auto type : types)
            {
                const auto& text = texts[(size_t)type];
                droneBehaviours.push_back(
                    {.type = type,
                     .label = text.label,
                     .behaviour = {
                         .id = kDroneId,
                         .options = {{"0", text.work},
                                     {"1", "[shipinfo.behaviour.docked]"}}}});
            }
        }
        for (auto& entry : droneBehaviours)
        {
            const auto behaviour = values.droneBehaviour[(size_t)entry.type];
            entry.behaviour.value = std::to_string((int)behaviour);
            entry.behaviour.disabled = !values.canDrone;
            entry.info = behaviour == def::DroneBehaviour::Work
                             ? texts[(size_t)entry.type].info
                             : "[shipinfo.behaviour.docked.info]";
        }
    }

    void showTurretValues()
    {
        for (size_t i = 0; i < turrets.size(); ++i)
        {
            auto& cells = turrets[i].cells;
            for (size_t group = 0; group < cells.size(); ++group)
            {
                cells[group].checked = group == values.turrets[i].group;
            }
        }
        static constexpr std::array<const char*,
                                    (size_t)ecs::TurretBehaviour::Count>
            infos = {"[shipinfo.behaviour.auto.info]",
                     "[shipinfo.behaviour.attack.info]",
                     "[shipinfo.behaviour.mine.info]",
                     "[shipinfo.behaviour.hold.info]",
                     "[shipinfo.behaviour.salvage.info]"};
        for (size_t i = 0; i < turretGroups.size(); ++i)
        {
            const auto& group = values.turretGroups[i];
            auto& widgets = turretGroups[i];
            // Only groups which are used
            widgets.visible = std::ranges::contains(
                values.turrets, i, &ShipTurretValues::group);
            widgets.hasPriority =
                group.behaviour == ecs::TurretBehaviour::Attack;
            widgets.hasRange =
                widgets.hasPriority
                || group.behaviour == ecs::TurretBehaviour::Mine
                || group.behaviour == ecs::TurretBehaviour::Salvage;
            widgets.info = infos[(size_t)group.behaviour];
            widgets.behaviour.value = std::to_string((int)group.behaviour);
            widgets.priority.value = std::to_string((int)group.priority);
            widgets.range.value = std::to_string((int)group.range);
            for (auto* select :
                 {&widgets.behaviour, &widgets.priority, &widgets.range})
            {
                select->disabled = !values.canArm;
            }
        }
    }

    void buildWidgets()
    {
        groupNumbers.clear();
        turretGroups.clear();
        for (size_t i = 0; i < values.turretGroups.size(); ++i)
        {
            const string label = fmt::format("[shipinfo.group] {}", i + 1);
            groupNumbers.push_back(std::to_string(i + 1));
            turretGroups.push_back(
                {.label = label,
                 .behaviour = {.id = kTurretId,
                               .options = {{"0", "[shipinfo.behaviour.auto]"},
                                           {"1", "[shipinfo.behaviour.attack]"},
                                           {"2", "[shipinfo.behaviour.mine]"},
                                           {"4", "[shipinfo.behaviour.salvage]"},
                                           {"3", "[shipinfo.behaviour.hold]"}}},
                 .priority = {.id = kTurretId,
                              .options = {{"0", "[shipinfo.priority.nearest]"},
                                          {"1", "[shipinfo.priority.weakest]"},
                                          {"2",
                                           "[shipinfo.priority.strongest]"}}},
                 .range = {.id = kTurretId,
                           .options = {{"25", "25 %"},
                                       {"50", "50 %"},
                                       {"75", "75 %"},
                                       {"100", "100 %"}}}});
        }
        turrets.clear();
        for (size_t i = 0; i < values.turrets.size(); ++i)
        {
            auto& turret = turrets.emplace_back();
            turret.label = fmt::format("{}. {}", i + 1, values.turrets[i].name);
            for (size_t group = 0; group < turretGroups.size(); ++group)
            {
                turret.cells.push_back(
                    {.id = kGroupId, .args = fmt::format("{},{}", i, group)});
            }
        }
    }
};

}  // namespace ui

#endif
