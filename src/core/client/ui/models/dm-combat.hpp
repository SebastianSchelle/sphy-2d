#ifndef DM_COMBAT_HPP
#define DM_COMBAT_HPP

#include "widgets.hpp"
#include <RmlUi/Core/DataModelHandle.h>
#include <comp-combat.hpp>
#include <std-inc.hpp>

namespace ui
{

/** Combat settings of a ship, part of its info window */
struct CombatSettings
{
    static constexpr const char* kId = "ship-combat";

    bool hasDistance = false;
    bool hasRadius = false;
    string info;  // explains the reaction
    widget::Select tactics{.id = kId};
    widget::Select distance{.id = kId};
    widget::Select priority{.id = kId};
    widget::Select reaction{.id = kId};
    widget::Select radius{.id = kId};
    widget::Select retreat{.id = kId};

    void show(const ecs::Combat& combat, bool enabled);
    /** @param last  for values which are not valid */
    ecs::Combat read(const ecs::Combat& last) const;

    /** Widget types have to be registered before, see DmWindow */
    static void RegisterType(Rml::DataModelConstructor& constructor);
};

}  // namespace ui

#endif
