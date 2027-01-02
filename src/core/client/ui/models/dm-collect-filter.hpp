#ifndef DM_COLLECT_FILTER_HPP
#define DM_COLLECT_FILTER_HPP

#include "dm-check-button.hpp"
#include <comp-collect-filter.hpp>

namespace ui
{

/** Type of item which can be collected */
struct ShipCollectItem
{
    GenericHandle item;
    int type = 0;  // items with the same type have to be adjacent
    string typeLabel;
    string name;
    string icon;

    bool operator==(const ShipCollectItem&) const = default;
};

/** Row of the collect filter: a category or one of its items */
struct ShipFilterRow
{
    bool isCategory = false;
    string label;
    string icon;  // only items
    string info;  // only categories, number of collected types
    CheckButton check;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<ShipFilterRow>())
        {
            handle.RegisterMember("isCategory", &ShipFilterRow::isCategory);
            handle.RegisterMember("label", &ShipFilterRow::label);
            handle.RegisterMember("icon", &ShipFilterRow::icon);
            handle.RegisterMember("info", &ShipFilterRow::info);
            handle.RegisterMember("check", &ShipFilterRow::check);
        }
        constructor.RegisterArray<vector<ShipFilterRow>>();
    }
};

/** A row for each category, followed by its items */
inline vector<ShipFilterRow>
buildFilterRows(const ecs::CollectFilter& filter,
                const vector<ShipCollectItem>& items,
                const string& id)
{
    vector<ShipFilterRow> rows;
    for (auto it = items.begin(); it != items.end();)
    {
        const auto end = std::ranges::find_if(
            it,
            items.end(),
            [type = it->type](int other) { return other != type; },
            &ShipCollectItem::type);
        const auto num = std::distance(it, end);
        const auto numCollected =
            std::count_if(it,
                          end,
                          [&](const ShipCollectItem& item)
                          { return filter.accepts(item.item); });
        rows.push_back({.isCategory = true,
                        .label = it->typeLabel,
                        .info = fmt::format("{} / {}", numCollected, num),
                        .check = {.id = id,
                                  .args = fmt::format("type,{}", it->type),
                                  .checked = numCollected == num}});
        for (; it != end; ++it)
        {
            rows.push_back(
                {.label = it->name,
                 .icon = it->icon,
                 .check = {.id = id,
                           .args = fmt::format(
                               "item,{},{}", it->item.idx, it->item.gen),
                           .checked = filter.accepts(it->item)}});
        }
    }
    return rows;
}

/**
 * The player has clicked a checkbox of the list
 * @param args  beam | drones | type,<type> | item,<idx>,<gen>
 */
inline void toggleFilter(ecs::CollectFilter& filter,
                         const vector<ShipCollectItem>& items,
                         const vector<string>& args)
{
    if (args.empty())
    {
        return;
    }
    size_t type = 0;
    if (args[0] == "type" && args.size() == 2 && readNumber(args[1], type))
    {
        const auto isInType = [&](const ShipCollectItem& item)
        { return item.type == (int)type; };
        // All, or none if all are selected
        const bool collect = std::ranges::any_of(
            items,
            [&](const ShipCollectItem& item)
            { return isInType(item) && !filter.accepts(item.item); });
        for (const auto& item : items)
        {
            if (isInType(item))
            {
                filter.set(item.item, collect);
            }
        }
    }
    else if (args[0] == "item" && args.size() == 3)
    {
        for (const auto& item : items)
        {
            if (args[1] == std::to_string(item.item.idx)
                && args[2] == std::to_string(item.item.gen))
            {
                filter.set(item.item, !filter.accepts(item.item));
            }
        }
    }
    else if (args[0] == "beam")
    {
        filter.beam = !filter.beam;
    }
    else if (args[0] == "drones")
    {
        filter.drones = !filter.drones;
    }
}

/** Window with the collect filter of a ship, all changes are applied at once */
struct DmCollectFilter
{
    static constexpr const char* kToggleId = "ship-collect-filter";

    struct Values
    {
        uint64_t shipId = 0;
        string shipName;
        vector<ShipCollectItem> items;  // all types, sorted
        ecs::CollectFilter filter;
        bool canChange = false;
    };

    Values values;
    CheckButton beam{.id = kToggleId, .args = "beam"};
    CheckButton drones{.id = kToggleId, .args = "drones"};
    vector<ShipFilterRow> rows;

    /** @param now  [us] */
    void setValues(Values&& newValues, long now)
    {
        // The server needs some time for the changes of the player
        if (values.shipId == newValues.shipId && now < pendingUntil)
        {
            newValues.filter = std::move(values.filter);
        }
        values = std::move(newValues);
        show();
    }

    /**
     * The player has clicked a checkbox
     * @param args  see toggleFilter()
     * @return false if nothing has changed
     */
    bool toggle(const vector<string>& args, long now)
    {
        if (!values.canChange || args.empty())
        {
            return false;
        }
        auto filter = values.filter;
        toggleFilter(filter, values.items, args);
        if (filter == values.filter)
        {
            return false;
        }
        values.filter = std::move(filter);
        pendingUntil = now + kMaxDelay;
        show();
        return true;
    }

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        CheckButton::RegisterType(constructor);
        ShipFilterRow::RegisterType(constructor);
        if (auto handle = constructor.RegisterStruct<Values>())
        {
            handle.RegisterMember("shipName", &Values::shipName);
            handle.RegisterMember("canChange", &Values::canChange);
        }
        if (auto handle = constructor.RegisterStruct<DmCollectFilter>())
        {
            handle.RegisterMember("values", &DmCollectFilter::values);
            handle.RegisterMember("beam", &DmCollectFilter::beam);
            handle.RegisterMember("drones", &DmCollectFilter::drones);
            handle.RegisterMember("rows", &DmCollectFilter::rows);
        }
    }

  private:
    static constexpr long kMaxDelay = 1500000;  // of the server [us]

    long pendingUntil = 0;  // shows the changes of the player until then [us]

    void show()
    {
        const auto& filter = values.filter;
        beam.checked = filter.beam;
        drones.checked = filter.drones;
        rows = buildFilterRows(filter, values.items, kToggleId);
    }
};

}  // namespace ui

#endif
