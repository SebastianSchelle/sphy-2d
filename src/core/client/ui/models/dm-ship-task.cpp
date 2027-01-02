#include "dm-ship-task.hpp"
#include <charconv>
#include <magic_enum/magic_enum.hpp>

namespace ui
{

using shipdetails::TaskKind;
using shipdetails::TaskSettings;

namespace
{

int toInt(const string& text, int fallback)
{
    int number = fallback;
    const auto result =
        std::from_chars(text.data(), text.data() + text.size(), number);
    return result.ec == std::errc() ? number : fallback;
}

string toLower(std::string_view text)
{
    string lower(text);
    std::ranges::transform(
        lower, lower.begin(), [](unsigned char c) { return std::tolower(c); });
    return lower;
}

/** The current value is always one of the options */
void setDistances(widget::Select& select,
                  std::initializer_list<int> distances,
                  float value)
{
    const int current = (int)std::lround(value);
    vector<int> all(distances);
    if (!std::ranges::contains(all, current))
    {
        all.insert(std::ranges::upper_bound(all, current), current);
    }
    select.options.clear();
    for (const int distance : all)
    {
        select.options.push_back(
            {.value = std::to_string(distance),
             .label = distance == 0 ? "[shiptask.radius.sector]"
                                    : fmt::format("{} m", distance)});
    }
    select.value = std::to_string(current);
}

void setItems(widget::Select& select,
              vector<widget::SelectOption>&& options,
              const string& value)
{
    select.options = std::move(options);
    select.options.insert(select.options.begin(),
                          {.value = "all", .label = "[shiptask.item.all]"});
    select.value = std::ranges::contains(
                       select.options, value, &widget::SelectOption::value)
                       ? value
                       : "all";
}

}  // namespace

string DmShipTask::getTaskTitle(TaskKind kind)
{
    return "[shipinfo.task." + toLower(magic_enum::enum_name(kind)) + "]";
}

void DmShipTask::setValues(Values&& values)
{
    shipName = std::move(values.shipName);
    last = values.settings;

    kind.options.clear();
    for (const auto option : shipdetails::kDefaultTaskKinds)
    {
        // The current one is always shown
        if (option != last.kind
            && ((option == TaskKind::SectorMine && !values.canMine)
                || (option == TaskKind::SectorSalvage && !values.canSalvage)
                || (option == TaskKind::SectorRepair && !values.canRepair)
                || (option == TaskKind::SectorResupply && !values.canResupply)))
        {
            continue;
        }
        kind.options.push_back({.value = std::to_string((int)option),
                                .label = getTaskTitle(option)});
    }
    // Others can not be selected, e.g. patrols with waypoints
    kind.value = std::to_string((int)(shipdetails::isDefaultTaskKind(last.kind)
                                          ? last.kind
                                          : TaskKind::Idle));
    setDistances(radius, {0, 500, 1000, 2000, 3000, 5000, 10000}, last.radius);
    center.options = {{"ship", "[shiptask.center.ship]"},
                      {"keep", "[shiptask.center.keep]"}};
    center.value = last.radius > 0.0f ? "keep" : "ship";
    setDistances(posError,
                 {25, 50, 100, 200, 500, 1000},
                 std::max(last.posError, TaskSettings::kMinPosError));
    tactics.options.clear();
    for (const auto& [option, name] :
         magic_enum::enum_entries<ecs::AttackTactics>())
    {
        tactics.options.push_back(
            {.value = std::to_string((int)option),
             .label = "[shiptask.tactics." + toLower(name) + "]"});
    }
    tactics.value = std::to_string((int)last.tactics);
    setItems(ore, std::move(values.ores), toValue(last.item));
    items = std::move(values.items);
    shipFilter = std::move(values.shipFilter);
    filter = last.ownFilter ? last.filter : shipFilter;
    filterRows = buildFilterRows(filter, items, kFilterId);
    fuel.checked = last.fuel;
    update();
}

void DmShipTask::toggleFilter(const vector<string>& args)
{
    ui::toggleFilter(filter, items, args);
    filterRows = buildFilterRows(filter, items, kFilterId);
}

void DmShipTask::toggleSupply(const vector<string>& args)
{
    if (!args.empty() && args[0] == fuel.args)
    {
        fuel.checked = !fuel.checked;
    }
}

TaskKind DmShipTask::getKind() const
{
    return (TaskKind)toInt(kind.value, (int)TaskKind::Idle);
}

void DmShipTask::update()
{
    const auto selected = getKind();
    showRadius = TaskSettings::hasRadius(selected);
    // There has to be an area which can be kept
    showCenter = showRadius && last.radius > 0.0f && toInt(radius.value, 0) > 0;
    showPosError = TaskSettings::hasPosError(selected);
    showTactics = TaskSettings::hasTactics(selected);
    showOre = selected == TaskKind::SectorMine;
    showFilter = TaskSettings::hasFilter(selected);
    showSupplies = TaskSettings::hasSupplies(selected);
}

TaskSettings DmShipTask::getSettings() const
{
    TaskSettings settings = last;
    settings.kind = getKind();
    settings.radius = showRadius ? (float)toInt(radius.value, 0) : 0.0f;
    settings.recenter = !showCenter || center.value != "keep";
    settings.posError = (float)toInt(posError.value, 100);
    settings.tactics =
        (ecs::AttackTactics)toInt(tactics.value, (int)last.tactics);
    settings.fuel = fuel.checked;
    settings.item = GenericHandle::Invalid();
    if (const auto comma = ore.value.find(',');
        showOre && comma != string::npos)
    {
        settings.item = {(uint16_t)toInt(ore.value.substr(0, comma), 0),
                         (uint16_t)toInt(ore.value.substr(comma + 1), 0)};
    }
    // The task follows the filter of the ship until the player changes it here
    settings.ownFilter =
        showFilter
        && std::ranges::any_of(items,
                               [this](const ShipCollectItem& item)
                               {
                                   return filter.accepts(item.item)
                                          != shipFilter.accepts(item.item);
                               });
    settings.filter = settings.ownFilter ? filter : ecs::CollectFilter{};
    return settings;
}

}  // namespace ui
