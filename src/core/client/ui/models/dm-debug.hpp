#ifndef DM_DEBUG_HPP
#define DM_DEBUG_HPP

#include "widgets.hpp"
#include <RmlUi/Core/DataModelHandle.h>
#include <debug-draw.hpp>
#include <std-inc.hpp>

namespace ui
{

/** One displayed value */
struct DebugRow
{
    string label;
    string value;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<DebugRow>())
        {
            handle.RegisterMember("label", &DebugRow::label);
            handle.RegisterMember("value", &DebugRow::value);
        }
        constructor.RegisterArray<vector<DebugRow>>();
    }
};

struct DebugSection
{
    string title;
    vector<DebugRow> rows;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        DebugRow::RegisterType(constructor);
        if (auto handle = constructor.RegisterStruct<DebugSection>())
        {
            handle.RegisterMember("title", &DebugSection::title);
            handle.RegisterMember("rows", &DebugSection::rows);
        }
        constructor.RegisterArray<vector<DebugSection>>();
    }
};

/** Everything that is refreshed each frame while it is visible */
struct DebugValues
{
    vector<DebugRow> info;  // info widget
    // Pages of the debug panel
    vector<DebugSection> object;
    vector<DebugSection> input;
    vector<DebugSection> view;
    vector<DebugSection> game;
    vector<DebugSection> connection;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        DebugSection::RegisterType(constructor);
        if (auto handle = constructor.RegisterStruct<DebugValues>())
        {
            handle.RegisterMember("info", &DebugValues::info);
            handle.RegisterMember("object", &DebugValues::object);
            handle.RegisterMember("input", &DebugValues::input);
            handle.RegisterMember("view", &DebugValues::view);
            handle.RegisterMember("game", &DebugValues::game);
            handle.RegisterMember("connection", &DebugValues::connection);
        }
    }
};

/** Checkbox that enables an overlay in the game world */
struct DebugOverlayToggle
{
    widget::Checkbox checkbox;
    dbgdraw::Overlays overlay = dbgdraw::NoOverlays;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<DebugOverlayToggle>())
        {
            handle.RegisterMember("checkbox", &DebugOverlayToggle::checkbox);
        }
        constructor.RegisterArray<vector<DebugOverlayToggle>>();
    }
};

struct DmDebug
{
    widget::Checkbox info{.id = "dbg-info", .label = "[debug.info]"};
    widget::Checkbox rmlDebugger{.id = "dbg-rml",
                                 .label = "[debug.rmldebugger]"};
    vector<DebugOverlayToggle> overlays{
        {{.id = "dbg-aabb", .label = "[debug.aabbtree]"},
         dbgdraw::BroadphaseTree},
        {{.id = "dbg-colliders", .label = "[debug.colliders]"},
         dbgdraw::Colliders},
        {{.id = "dbg-sweep", .label = "[debug.sweep]"}, dbgdraw::SweepBoxes},
        {{.id = "dbg-prediction", .label = "[debug.prediction]"},
         dbgdraw::CollPrediction},
        {{.id = "dbg-turrets", .label = "[debug.turrets]"},
         dbgdraw::TurretAngles},
    };
    DebugValues values;

    dbgdraw::Overlays getOverlays() const
    {
        dbgdraw::Overlays enabled = dbgdraw::NoOverlays;
        for (const auto& toggle : overlays)
        {
            enabled |= toggle.checkbox.checked ? toggle.overlay
                                               : dbgdraw::NoOverlays;
        }
        return enabled;
    }

    /** Widget types have to be registered before, see DmWindow */
    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        DebugValues::RegisterType(constructor);
        DebugOverlayToggle::RegisterType(constructor);
        if (auto handle = constructor.RegisterStruct<DmDebug>())
        {
            handle.RegisterMember("info", &DmDebug::info);
            handle.RegisterMember("rmlDebugger", &DmDebug::rmlDebugger);
            handle.RegisterMember("overlays", &DmDebug::overlays);
            handle.RegisterMember("values", &DmDebug::values);
        }
    }
};

}  // namespace ui

#endif
