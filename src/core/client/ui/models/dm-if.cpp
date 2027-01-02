#include "dm-general.hpp"
#include "event-listener.hpp"
#include "ptr-handle.hpp"
#include "save-manager.hpp"
#include "widgets.hpp"
#include <dm-if.hpp>
#include <main-window.hpp>
#include <model.hpp>
#include <user-interface.hpp>

namespace ui
{

void DmIf::setupDataModels()
{
    setupMenu();
    setupTips();
    setupInteract();
    setupDebug();
    setupShipInfo();
    setupShipTask();
    setupCollectFilter();
    setupObjectInfo();
    setupTooltip();
    // setupLoadGame();
}

void DmIf::postInit()
{
    evLoadGame = PageEventListener(
        {.onShow = [this]()
         {
             LG_E("Check save dir");
             menu.data.load.saves.clear();
             vector<sphyc::SaveInfo> saves;
             ptrHandle->saveManager->listSaveInfos(saves);
             for (auto save : saves)
             {
                 menu.data.load.saves.push_back(
                     {.button =
                          widget::Button{
                              .id = "loadgame",
                              .args = save.id,
                              .label = save.name,
                              .tooltip = "btn.options.tooltip",
                          },
                      .path = save.path});
             }
         }});
    ui->addPageEvents("menu-load-game", evLoadGame);

    evScenarios = PageEventListener(
        {.onShow = [this]()
         {
             auto& scenarios = menu.data.scenarios;
             scenarios.clear();
             for (const auto& scenario :
                  ptrHandle->saveManager->listScenarios())
             {
                 scenarios.push_back(
                     {.button = {.id = "scenario",
                                 .args = std::to_string(scenarios.size()),
                                 .label = scenario.name},
                      .path = scenario.path});
             }
             hMenu.DirtyAllVariables();
         }});
    ui->addPageEvents("menu-test-scenarios", evScenarios);
}

void DmIf::setupMenu()
{
    auto constMenu = ui->getDataModel("menu");
    DmWindow<DmMenu>::RegisterType(constMenu);
    menu = DmWindow<DmMenu>{
        .title = "[menu.title]",
        .movable = true,
        .closable = true,
    };
    hMenu = constMenu.GetModelHandle();
    menu.addButton(
        constMenu,
        {.id = "btnExit", .label = "[btn.exit]", .tooltip = "btn.exit.tooltip"},
        [this](const vector<string>& args) { ptrHandle->mainWin->shutdown(); });
    menu.addButton(constMenu,
                   {.id = "btnMainmenu",
                    .label = "[btn.mainmenu]",
                    .tooltip = "btn.mainmenu.tooltip"},
                   [this](const vector<string>& args)
                   { ptrHandle->mainWin->gotoMainMenu(); });
    menu.addButton(constMenu,
                   {.id = "btnOptions",
                    .label = "[btn.options]",
                    .tooltip = "btn.options.tooltip",
                    .disabled = false},
                   [this](const vector<string>& args)
                   {
                       ptrHandle->mainWin->shutdownLocalServer();
                       ptrHandle->client->shutdown();
                       // ui->menuPush("menu-options", "[btn.options]");
                   });
    menu.addButton(constMenu,
                   {.id = "btnNewGame",
                    .label = "[btn.newgame]",
                    .tooltip = "btn.newgame.tooltip"},
                   [this](const vector<string>& args)
                   { ui->menuPush("menu-new-game", "[btn.newgame]"); });
    menu.addButton(constMenu,
                   {.id = "btnContinueGame",
                    .args = "Hello, World",
                    .label = "[btn.continuegame]",
                    .tooltip = "btn.continuegame.tooltip"},
                   [this](const vector<string>& args)
                   {
                       sphyc::SaveInfo save;
                       if (ptrHandle->saveManager->getLastSaved(save))
                       {
                           LG_D("Load save from {}", save.path);
                           ptrHandle->mainWin->startLocalGame(save.path);
                       }
                   });
    menu.addButton(constMenu,
                   {.id = "btnLoadGame",
                    .label = "[btn.loadgame]",
                    .tooltip = "btn.loadgame.tooltip"},
                   [this](const vector<string>& args)
                   { ui->menuPush("menu-load-game", "[btn.loadgame]"); });
    menu.addButton(
        constMenu,
        {.id = "btnTestScenarios",
         .label = "[btn.testscenarios]",
         .tooltip = "btn.testscenarios.tooltip"},
        [this](const vector<string>& args)
        { ui->menuPush("menu-test-scenarios", "[btn.testscenarios]"); });
    // todo: script hook (modding) for registering menu elements in the data
    // model
    menu.setup(constMenu, hMenu, {.onClose = [this]() { ui->menuHide(); }});

    menu.eventListener.registerOnclickFun("scenario",
                                          [this](const vector<string>& args)
                                          { startScenario(args); });
    menu.eventListener.registerOnclickFun(
        "loadgame",
        [this](const vector<string>& args)
        {
            if (args.size())
            {
                const string id = args[0];
                LG_D("Load game with id {}", id);
                for (auto& save : menu.data.load.saves)
                {
                    if (save.button.args.contains(id))
                    {
                        LG_D("Load save from {}", save.path);
                        ptrHandle->mainWin->startLocalGame(
                            save.path, sphyc::AfterConnectState::Game);
                        break;
                    }
                }
            }
        });
}

void DmIf::startScenario(const vector<string>& args)
{
    int idx = -1;
    if (args.empty() || !tryParseInt(args[0], idx) || idx < 0
        || idx >= (int)menu.data.scenarios.size())
    {
        return;
    }
    const string path = menu.data.scenarios[idx].path;
    LG_I("Start test scenario {}", path);
    ptrHandle->mainWin->startLocalGame(
        ptrHandle->saveManager->getScenarioServerDir(),
        sphyc::AfterConnectState::Game,
        path);
}

void DmIf::setupTips()
{
    auto constTips = ui->getDataModel("tips");
    DmWindow<DmTips>::RegisterType(constTips);
    tips = DmWindow<DmTips>{.title = "[tips.title]",
                            .movable = false,
                            .closable = false,
                            .data = {.tip = "[lorem400]"}};
    hTips = constTips.GetModelHandle();
    tips.setup(constTips, hTips, {});
}

void DmIf::setupInteract()
{
    auto constInteract = ui->getDataModel("interact");
    DmWindow<DmInteract>::RegisterType(constInteract);
    interact = DmWindow<DmInteract>{
        .title = "", .movable = false, .closable = false};
    hInteract = constInteract.GetModelHandle();
    interact.setup(constInteract, hInteract, {});
    interact.eventListener.registerOnclickFun(
        UserInterface::kInteractEntryId,
        [this](const vector<string>& args)
        {
            if (args.size())
            {
                ui->interactTrigger(std::stoul(args[0]));
            }
        });
}

void DmIf::setupDebug()
{
    auto constDebug = ui->getDataModel("debug");
    DmWindow<DmDebug>::RegisterType(constDebug);
    debug = DmWindow<DmDebug>{
        .title = "[debug.title]", .movable = true, .closable = true};
    debug.data.rmlDebugger.checked = ui->isRmlDebuggerVisible();
    hDebug = constDebug.GetModelHandle();
    debug.setup(
        constDebug, hDebug, {.onClose = [this]() { ui->toggleDebug(); }});

    auto& events = debug.eventListener;
    events.createOnchange(debug.data.info,
                          [this]() { ui->updateDebugInfoVisibility(); });
    events.createOnchange(
        debug.data.rmlDebugger,
        [this]()
        { ui->setRmlDebuggerVisible(debug.data.rmlDebugger.checked); });
    for (auto& toggle : debug.data.overlays)
    {
        events.createOnchange(toggle.checkbox,
                              [this]()
                              {
                                  ptrHandle->mainWin->setDebugOverlays(
                                      debug.data.getOverlays());
                              });
    }
}

void DmIf::setupShipInfo()
{
    auto constShipInfo = ui->getDataModel("ship-info");
    DmWindow<DmShipInfo>::RegisterType(constShipInfo);
    shipInfo = DmWindow<DmShipInfo>{
        .title = "[shipinfo.title]", .movable = false, .closable = false};
    hShipInfo = constShipInfo.GetModelHandle();
    shipInfo.setup(constShipInfo, hShipInfo, {});

    auto& events = shipInfo.eventListener;
    events.registerOnclickFun(
        DmShipInfo::kEjectId,
        [this](const vector<string>& args)
        {
            int idx = 0;
            int gen = 0;
            if (args.size() == 2 && tryParseInt(args[0], idx)
                && tryParseInt(args[1], gen))
            {
                ptrHandle->model->ejectCargo(
                    GenericHandle{(uint16_t)idx, (uint16_t)gen});
            }
        });
    events.registerOnclickFun(
        DmShipInfo::kConfigId,
        [this](const vector<string>&)
        {
            if (auto values = ptrHandle->model->getShipTaskValues())
            {
                shipTask.data.setValues(std::move(*values));
                hShipTask.DirtyAllVariables();
                ui->shipTaskShow();
            }
        });
    events.registerOnchangeFun(DmShipInfo::kTurretId,
                               [this]() { applyGroupChanges(); });
    events.registerOnclickFun(
        DmShipInfo::kGroupId,
        [this](const vector<string>& args)
        {
            if (args.size() != 2)
            {
                return;
            }
            if (const auto change =
                    shipInfo.data.selectGroup(args[0], args[1], tim::nowU()))
            {
                ptrHandle->model->assignTurret(change->module, change->group);
                hShipInfo.DirtyVariable("win");
            }
        });
    events.registerOnchangeFun(CombatSettings::kId,
                               [this]()
                               {
                                   if (shipInfo.data.updateCombat(tim::nowU()))
                                   {
                                       ptrHandle->model->setCombat(
                                           shipInfo.data.values.combat);
                                       hShipInfo.DirtyVariable("win");
                                   }
                               });
    events.registerOnchangeFun(
        DmShipInfo::kDroneId,
        [this]()
        {
            const auto changes = shipInfo.data.takeDroneChanges(tim::nowU());
            for (const auto& change : changes)
            {
                ptrHandle->model->setDroneBehaviour(change.type,
                                                    change.behaviour);
            }
            if (!changes.empty())
            {
                hShipInfo.DirtyVariable("win");
            }
        });
    events.registerOnclickFun(DmShipInfo::kFilterId,
                              [this](const vector<string>&)
                              { ui->collectFilterShow(); });
}

void DmIf::applyGroupChanges()
{
    const auto changes = shipInfo.data.takeGroupChanges(tim::nowU());
    for (const auto& [group, settings] : changes)
    {
        ptrHandle->model->configureTurretGroup(group, settings);
    }
    if (!changes.empty())
    {
        hShipInfo.DirtyVariable("win");
    }
}

void DmIf::setupShipTask()
{
    auto constShipTask = ui->getDataModel("ship-task");
    DmWindow<DmShipTask>::RegisterType(constShipTask);
    shipTask = DmWindow<DmShipTask>{
        .title = "[shiptask.title]", .movable = true, .closable = true};
    hShipTask = constShipTask.GetModelHandle();
    shipTask.setup(constShipTask,
                   hShipTask,
                   {.onClose = [this]() { ui->shipTaskHide(); }});

    auto& events = shipTask.eventListener;
    events.registerOnchangeFun(DmShipTask::kChangeId,
                               [this]()
                               {
                                   shipTask.data.update();
                                   hShipTask.DirtyVariable("win");
                               });
    events.registerOnclickFun(DmShipTask::kFilterId,
                              [this](const vector<string>& args)
                              {
                                  shipTask.data.toggleFilter(args);
                                  hShipTask.DirtyVariable("win");
                              });
    events.registerOnclickFun(DmShipTask::kSupplyId,
                              [this](const vector<string>& args)
                              {
                                  shipTask.data.toggleSupply(args);
                                  hShipTask.DirtyVariable("win");
                              });
    events.registerOnclickFun(DmShipTask::kCancelId,
                              [this](const vector<string>&)
                              { ui->shipTaskHide(); });
    events.registerOnclickFun(DmShipTask::kOkId,
                              [this](const vector<string>&)
                              {
                                  ptrHandle->model->setDefaultTask(
                                      shipTask.data.getSettings());
                                  ui->shipTaskHide();
                              });
}

void DmIf::setupCollectFilter()
{
    auto constFilter = ui->getDataModel("collect-filter");
    DmWindow<DmCollectFilter>::RegisterType(constFilter);
    collectFilter = DmWindow<DmCollectFilter>{
        .title = "[shipinfo.collect]", .movable = true, .closable = true};
    hCollectFilter = constFilter.GetModelHandle();
    collectFilter.setup(constFilter,
                        hCollectFilter,
                        {.onClose = [this]() { ui->collectFilterHide(); }});
    collectFilter.eventListener.registerOnclickFun(
        DmCollectFilter::kToggleId,
        [this](const vector<string>& args)
        {
            if (collectFilter.data.toggle(args, tim::nowU()))
            {
                ptrHandle->model->setCollectFilter(
                    collectFilter.data.values.filter);
                hCollectFilter.DirtyVariable("win");
            }
        });
}

void DmIf::setupObjectInfo()
{
    auto constObjectInfo = ui->getDataModel("object-info");
    DmWindow<DmObjectInfo>::RegisterType(constObjectInfo);
    objectInfo = DmWindow<DmObjectInfo>{.movable = false, .closable = false};
    hObjectInfo = constObjectInfo.GetModelHandle();
    objectInfo.setup(constObjectInfo, hObjectInfo, {});
}

void DmIf::setupTooltip()
{
    auto constTooltip = ui->getDataModel("tooltip");
    constTooltip.RegisterArray<vector<string>>();
    constTooltip.Bind("lines", &tooltip.lines);
    hTooltip = constTooltip.GetModelHandle();
}

// void DmIf::setupLoadGame()
// {
//     // auto constLoadGame = ui->getDataModel("loadgame");
//     // DmWindow<DmLoadGame>::RegisterType(constLoadGame);
//     // loadGame = DmWindow<DmLoadGame>{.title = "[loadgame.title]",
//     //                                 .movable = false,
//     //                                 .closable = false,
//     //                                 .data = DmLoadGame{}};
//     // hLoadGame = constLoadGame.GetModelHandle();
// loadGame.setup(constLoadGame, hLoadGame, {});

// }

}  // namespace ui
