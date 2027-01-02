#ifndef DM_IF_HPP
#define DM_IF_HPP

#include "RmlUi/Core/Context.h"
#include "RmlUi/Core/Core.h"
#include "RmlUi/Core/DataModelHandle.h"
#include "ptr-handle.hpp"
#include <dm-collect-filter.hpp>
#include <dm-debug.hpp>
#include <dm-general.hpp>
#include <dm-object-info.hpp>
#include <dm-ship-info.hpp>
#include <dm-ship-task.hpp>
#include <dm-tooltip.hpp>
#include <dm-window.hpp>

namespace ui
{
class DmIf
{
  public:
    DmIf(ecs::PtrHandle* ptrHandle)
        : ptrHandle(ptrHandle)
    {
    }
    void init(Rml::Context* context)
    {
        ui = ptrHandle->userInterface;
        rmlContext = context;
    }

    void setupDataModels();
    void postInit();

    // Data models
    DmWindow<DmMenu> menu;
    DmWindow<DmTips> tips;
    DmWindow<DmInteract> interact;
    DmWindow<DmDebug> debug;
    DmWindow<DmShipInfo> shipInfo;
    DmWindow<DmShipTask> shipTask;
    DmWindow<DmCollectFilter> collectFilter;
    DmWindow<DmObjectInfo> objectInfo;
    DmTooltip tooltip;
    // DmWindow<DmLoadGame> loadGame;
    // Rml models
    Rml::DataModelHandle hMenu;
    Rml::DataModelHandle hTips;
    Rml::DataModelHandle hInteract;
    Rml::DataModelHandle hDebug;
    Rml::DataModelHandle hShipInfo;
    Rml::DataModelHandle hShipTask;
    Rml::DataModelHandle hCollectFilter;
    Rml::DataModelHandle hObjectInfo;
    Rml::DataModelHandle hTooltip;
    // Rml::DataModelHandle hLoadGame;

  private:
    Rml::Context* rmlContext;
    ui::UserInterface* ui;
    ecs::PtrHandle* ptrHandle;

    PageEventListener evLoadGame;
    PageEventListener evScenarios;

    void setupMenu();
    void startScenario(const vector<string>& args);
    void setupTips();
    void setupInteract();
    void setupDebug();
    void setupShipInfo();
    void applyGroupChanges();
    void setupShipTask();
    void setupCollectFilter();
    void setupObjectInfo();
    void setupTooltip();
    // void setupLoadGame();
};

}  // namespace ui

#endif