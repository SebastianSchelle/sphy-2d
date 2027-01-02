#ifndef DM_SHIP_TASK_HPP
#define DM_SHIP_TASK_HPP

#include "dm-collect-filter.hpp"
#include "widgets.hpp"
#include <RmlUi/Core/DataModelHandle.h>
#include <ship-details.hpp>
#include <std-inc.hpp>

namespace ui
{

/** Window for the settings of the default task of a ship */
struct DmShipTask
{
    static constexpr const char* kChangeId = "ship-task-change";
    static constexpr const char* kFilterId = "ship-task-filter";
    static constexpr const char* kSupplyId = "ship-task-supply";
    static constexpr const char* kOkId = "ship-task-ok";
    static constexpr const char* kCancelId = "ship-task-cancel";

    struct Values
    {
        string shipName;
        shipdetails::TaskSettings settings;  // current ones
        vector<widget::SelectOption> ores;   // which can be mined
        vector<ShipCollectItem> items;       // which can be collected, sorted
        ecs::CollectFilter shipFilter;       // used without an own filter
        bool canMine = false;                // has turrets for it
        bool canSalvage = false;
        bool canRepair = false;
        bool canResupply = false;
    };

    string shipName;
    widget::Select kind{.id = kChangeId};
    widget::Select radius{.id = kChangeId};
    widget::Select center{.id = kChangeId};
    widget::Select posError{.id = kChangeId};
    widget::Select tactics{.id = kChangeId};
    widget::Select ore{.id = kChangeId};
    vector<ShipFilterRow> filterRows;  // which items are collected
    bool showRadius = false;
    bool showCenter = false;
    bool showPosError = false;
    bool showTactics = false;
    bool showOre = false;
    bool showFilter = false;
    bool showSupplies = false;
    CheckButton fuel{.id = kSupplyId, .args = "fuel"};
    widget::Button ok{.id = kOkId, .label = "[shiptask.ok]"};
    widget::Button cancel{.id = kCancelId, .label = "[shiptask.cancel]"};

    void setValues(Values&& values);
    /** Shows only settings which are used by the selected task */
    void update();
    shipdetails::TaskSettings getSettings() const;
    /** The player has clicked a checkbox of the filter, see ui::toggleFilter */
    void toggleFilter(const vector<string>& args);
    /** As toggleFilter(), what is delivered to other ships */
    void toggleSupply(const vector<string>& args);

    static string toValue(const GenericHandle& item)
    {
        return item == GenericHandle::Invalid()
                   ? "all"
                   : fmt::format("{},{}", item.idx, item.gen);
    }
    static string getTaskTitle(shipdetails::TaskKind kind);

    /** Widget types have to be registered before, see DmWindow */
    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        CheckButton::RegisterType(constructor);
        ShipFilterRow::RegisterType(constructor);
        if (auto handle = constructor.RegisterStruct<DmShipTask>())
        {
            handle.RegisterMember("shipName", &DmShipTask::shipName);
            handle.RegisterMember("kind", &DmShipTask::kind);
            handle.RegisterMember("radius", &DmShipTask::radius);
            handle.RegisterMember("center", &DmShipTask::center);
            handle.RegisterMember("posError", &DmShipTask::posError);
            handle.RegisterMember("tactics", &DmShipTask::tactics);
            handle.RegisterMember("ore", &DmShipTask::ore);
            handle.RegisterMember("filterRows", &DmShipTask::filterRows);
            handle.RegisterMember("showRadius", &DmShipTask::showRadius);
            handle.RegisterMember("showCenter", &DmShipTask::showCenter);
            handle.RegisterMember("showPosError", &DmShipTask::showPosError);
            handle.RegisterMember("showTactics", &DmShipTask::showTactics);
            handle.RegisterMember("showOre", &DmShipTask::showOre);
            handle.RegisterMember("showFilter", &DmShipTask::showFilter);
            handle.RegisterMember("showSupplies", &DmShipTask::showSupplies);
            handle.RegisterMember("fuel", &DmShipTask::fuel);
            handle.RegisterMember("ok", &DmShipTask::ok);
            handle.RegisterMember("cancel", &DmShipTask::cancel);
        }
    }

  private:
    shipdetails::TaskSettings last;
    vector<ShipCollectItem> items;
    ecs::CollectFilter shipFilter;
    ecs::CollectFilter filter;  // as shown

    shipdetails::TaskKind getKind() const;
};

}  // namespace ui

#endif
