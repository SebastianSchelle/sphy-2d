#include "dm-combat.hpp"
#include <charconv>
#include <magic_enum/magic_enum.hpp>

namespace ui
{

namespace
{

string toLower(std::string_view text)
{
    string lower(text);
    std::ranges::transform(
        lower, lower.begin(), [](unsigned char c) { return std::tolower(c); });
    return lower;
}

int toInt(const string& text, int fallback)
{
    int number = fallback;
    const auto* end = text.data() + text.size();
    return std::from_chars(text.data(), end, number).ec == std::errc()
               ? number
               : fallback;
}

/** @param prefix  of the translations, followed by the name of the value */
template <typename E>
void setEnum(widget::Select& select, const string& prefix, E value)
{
    if (select.options.empty())
    {
        for (const auto& [option, name] : magic_enum::enum_entries<E>())
        {
            if (name != "Count")
            {
                select.options.push_back(
                    {.value = std::to_string((int)option),
                     .label = "[" + prefix + "." + toLower(name) + "]"});
            }
        }
    }
    select.value = std::to_string((int)value);
}

/** The current value is always one of the options */
template <typename F>
void setNumber(widget::Select& select, vector<int> all, int value, F&& label)
{
    if (!std::ranges::contains(all, value))
    {
        all.insert(std::ranges::upper_bound(all, value), value);
    }
    if (select.options.size() != all.size()
        || !std::ranges::contains(select.options,
                                  std::to_string(value),
                                  &widget::SelectOption::value))
    {
        select.options.clear();
        for (const int number : all)
        {
            select.options.push_back(
                {.value = std::to_string(number), .label = label(number)});
        }
    }
    select.value = std::to_string(value);
}

}  // namespace

void CombatSettings::show(const ecs::Combat& combat, bool enabled)
{
    hasDistance = combat.tactics != ecs::AttackTactics::HitAndRun;
    hasRadius = combat.reaction == ecs::EnemyReaction::Attack
                || combat.reaction == ecs::EnemyReaction::Flee
                || combat.retreatHull > 0;
    info = "[shipinfo.reaction."
           + toLower(magic_enum::enum_name(combat.reaction)) + ".info]";
    setEnum(tactics, "shiptask.tactics", combat.tactics);
    setEnum(distance, "shipinfo.distance", combat.distance);
    setEnum(priority, "shipinfo.priority", combat.priority);
    setEnum(reaction, "shipinfo.reaction", combat.reaction);
    setNumber(radius,
              {500, 1000, 2000, 3000, 5000},
              (int)std::lround(combat.radius),
              [](int number) { return fmt::format("{} m", number); });
    setNumber(retreat,
              {0, 25, 50, 75},
              combat.retreatHull,
              [](int number)
              {
                  return number == 0 ? string("[shipinfo.retreat.never]")
                                     : fmt::format("< {} %", number);
              });
    for (auto* select :
         {&tactics, &distance, &priority, &reaction, &radius, &retreat})
    {
        select->disabled = !enabled;
    }
}

ecs::Combat CombatSettings::read(const ecs::Combat& last) const
{
    const ecs::Combat combat{
        .tactics = (ecs::AttackTactics)toInt(tactics.value, (int)last.tactics),
        .distance =
            (ecs::AttackDistance)toInt(distance.value, (int)last.distance),
        .priority =
            (ecs::TargetPriority)toInt(priority.value, (int)last.priority),
        .reaction =
            (ecs::EnemyReaction)toInt(reaction.value, (int)last.reaction),
        .radius = (float)toInt(radius.value, (int)last.radius),
        .retreatHull = (uint8_t)toInt(retreat.value, last.retreatHull)};
    return combat.isValid() ? combat : last;
}

void CombatSettings::RegisterType(Rml::DataModelConstructor& constructor)
{
    if (auto handle = constructor.RegisterStruct<CombatSettings>())
    {
        handle.RegisterMember("hasDistance", &CombatSettings::hasDistance);
        handle.RegisterMember("hasRadius", &CombatSettings::hasRadius);
        handle.RegisterMember("info", &CombatSettings::info);
        handle.RegisterMember("tactics", &CombatSettings::tactics);
        handle.RegisterMember("distance", &CombatSettings::distance);
        handle.RegisterMember("priority", &CombatSettings::priority);
        handle.RegisterMember("reaction", &CombatSettings::reaction);
        handle.RegisterMember("radius", &CombatSettings::radius);
        handle.RegisterMember("retreat", &CombatSettings::retreat);
    }
}

}  // namespace ui
