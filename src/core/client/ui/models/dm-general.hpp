#ifndef DM_GENERAL_HPP
#define DM_GENERAL_HPP

#include "RmlUi/Core/DataModelHandle.h"
#include "save-manager.hpp"
#include "widgets.hpp"
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <functional>
#include <std-inc.hpp>

namespace ui
{

struct DmTips
{
    string tip;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<DmTips>())
        {
            handle.RegisterMember("tip", &DmTips::tip);
        }
    }
};

/** One entry of the interaction context menu. */
struct InteractEntry
{
    string label;
    std::function<void()> action;
};

struct DmInteract
{
    vector<widget::Button> entries;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        widget::Button::RegisterType(constructor);
        constructor.RegisterArray<vector<widget::Button>>();
        if (auto handle = constructor.RegisterStruct<DmInteract>())
        {
            handle.RegisterMember("entries", &DmInteract::entries);
        }
    }
};

struct DmSaveInfo
{
    widget::Button button;
    string path;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        widget::Button::RegisterType(constructor);
        if (auto handle = constructor.RegisterStruct<DmSaveInfo>())
        {
            handle.RegisterMember("button", &DmSaveInfo::button);
        }
    }
};

struct DmLoadGame
{
    vector<DmSaveInfo> saves;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        DmSaveInfo::RegisterType(constructor);
        constructor.RegisterArray<vector<DmSaveInfo>>();
        if (auto handle = constructor.RegisterStruct<DmLoadGame>())
        {
            handle.RegisterMember("saves", &DmLoadGame::saves);
        }
    }
};

struct DmScenario
{
    widget::Button button;
    string description;
    string path;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        widget::Button::RegisterType(constructor);
        if (auto handle = constructor.RegisterStruct<DmScenario>())
        {
            handle.RegisterMember("button", &DmScenario::button);
            handle.RegisterMember("description", &DmScenario::description);
        }
    }
};

struct DmMenu
{
    bool inGame = false;
    DmLoadGame load;
    vector<DmScenario> scenarios;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        DmLoadGame::RegisterType(constructor);
        DmScenario::RegisterType(constructor);
        constructor.RegisterArray<vector<DmScenario>>();
        if (auto handle = constructor.RegisterStruct<DmMenu>())
        {
            handle.RegisterMember("load", &DmMenu::load);
            handle.RegisterMember("ingame", &DmMenu::inGame);
            handle.RegisterMember("scenarios", &DmMenu::scenarios);
        }
    }
};

}  // namespace ui

#endif