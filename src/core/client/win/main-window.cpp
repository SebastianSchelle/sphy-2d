#include "GLFW/glfw3.h"
#include "RmlUi/Core/Core.h"
#include "bgfx/defines.h"
#include "client-def.hpp"
#include "control-def.hpp"
#include "logging.hpp"
#include "magic_enum/magic_enum.hpp"
#include "model.hpp"
#include "net-shared.hpp"
#include "process.hpp"
#include "ptr-handle.hpp"
#include "rand-gen.hpp"
#include "rmlui-systeminterface.hpp"
#include "save-manager.hpp"
#include "spine-integration.hpp"
#include "std-inc.hpp"
#include "user-input.hpp"
#include "world-def.hpp"
#include <RmlUi/Debugger.h>
#include <bgfx/platform.h>
#include <bx/bx.h>
#include <chrono>
#include <comp-ident.hpp>
#include <main-window.hpp>
#include <memory>
#include <os-helper.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/norm.hpp>

#if BX_PLATFORM_LINUX
#define GLFW_EXPOSE_NATIVE_X11
#elif BX_PLATFORM_WINDOWS
#define GLFW_EXPOSE_NATIVE_WIN32
#elif BX_PLATFORM_OSX
#define GLFW_EXPOSE_NATIVE_COCOA
#endif
#include <GLFW/glfw3native.h>


namespace ui
{


void MouseState::processMouseButton(uint8_t i, float zoom, float dragThreshold)
{
    buttonReleased[i] = false;
    singleClick[i] = false;
    doubleClick[i] = false;
    longClick[i] = false;
    buttonPressed[i] = false;
    hold[i] = false;
    bool dragActiveLast = dragActive[i];
    dragActive[i] = false;
    dragFinished[i] = false;

    if (buttons[i] && !lastButtons[i])
    {
        timePressed[i] = tim::getCurrentTimeU();
        mouseCoordsPressed[i] = mouseCoords;
        buttonPressed[i] = true;
    }
    else if (!buttons[i] && lastButtons[i])
    {
        auto now = tim::getCurrentTimeU();
        buttonReleased[i] = true;
        mouseCoordsReleased[i] = mouseCoords;
        long clickDuration = tim::durationU(timePressed[i], now);
        if (dragActiveLast)
        {
            dragFinished[i] = true;
        }
        else if (clickDuration > 300000U)
        {
            longClick[i] = true;
        }
        else
        {
            singleClick[i] = true;
            lastSingleClick[i] = now;
        }
    }
    else if (buttons[i]
             && (mouseCoords.pos != mouseCoordsPressed[i].pos
                 || glm::length2(mouseCoords.sectorPos
                                 - mouseCoordsPressed[i].sectorPos)
                        >= dragThreshold / (zoom * zoom)))
    {
        dragActive[i] = true;
    }
}

MainWindow::MainWindow(sphy::CmdLinOptionsClient& options)
    : options(options),
      config(options.workingdir + "/modules/core/config/client.yaml"),
      renderEngine(config), rmlUiRenderInterface(&renderEngine),
      client(config, model.sendQueue, model.receiveQueue),
      modManager(config, options), audioEngine(config, modManager.getSfxLib()),
      musicPlayer(config, audioEngine),
      modLoadingHandle(UiDocHandle::Invalid()),
      userInterface(config, &ptrHandle),
      model(&userInterface,
            config,
            &modManager,
            &renderEngine,
            std::bind(&MainWindow::onAfterLoadWorld, this),
            &ptrHandle),
      rmlUiSystemInterface(&ptrHandle), saveManager(config, options),
      spineIntegration(&renderEngine)
{
    auto path(options.workingdir);
    std::filesystem::current_path(path);

    ptrHandle.mainWin = this;
    ptrHandle.modManager = &modManager;
    ptrHandle.locale = &locale;
    ptrHandle.userInterface = &userInterface;
    ptrHandle.saveManager = &saveManager;
    ptrHandle.client = &client;
    ptrHandle.audio = &audioEngine;

    uint8_t logLevel = CFG_UINT(config, 1.0f, "loglevel");
    debug::createLogger("logs/logClient.txt", logLevel);
    maxFps = CFG_FLOAT(config, 60.0f, "gfx", "max-fps");
    dragThreshold =
        CFG_FLOAT(config, 300.0f, "input", "drag-threshold", "world");
    dragBoxColor = CFG_UINT(
        config, (float)0x2085e085, "theme", "input", "drag-box", "color");
    dragBoxThickness =
        CFG_FLOAT(config, 1.0f, "theme", "input", "drag-box", "thickness");
    const unsigned chatCmdHistoryEntries =
        CFG_UINT(config, 50.0f, "chat", "cmd-history-entries");
    userInterface.setChatCmdHistoryMax(chatCmdHistoryEntries);

    LG_I("drag threshold: 0x{:x}", dragBoxColor);

    glfwSetErrorCallback(errorCallback);
}

MainWindow::~MainWindow()
{
    // Wait for loading thread to finish before destroying resources
    shutdownLocalServer();
    if (loadingThread.joinable())
    {
        drainUiTasksForShutdown();
        loadingThread.join();
    }
    audioEngine.shutdown();
    renderEngine.shutdown();
    Rml::Shutdown();
    bgfx::shutdown();
    glfwDestroyWindow(window);
    glfwTerminate();
}

bool MainWindow::initPre()
{
    if (!glfwInit())
    {
        LG_E("GLFW initialization failed");
        return false;
    }

    if (!createWindow())
    {
        LG_E("Could not create GLFW window");
        return false;
    }

    if (!renderEngine.initPre())
    {
        LG_E("Failed to initialize render engine");
        return false;
    }
    renderEngine.setWindowSize(wInfo.size.x, wInfo.size.y, wInfo.scale);

    if (!Rml::Initialise())
    {
        LG_E("RmlUI initialization failed");
        return false;
    }

    // Set render interface before creating context
    Rml::SetSystemInterface(&rmlUiSystemInterface);
    Rml::SetRenderInterface(&rmlUiRenderInterface);
    if (!userInterface.init(wInfo.size, wInfo.scale))
    {
        LG_E("Could not initialize user interface");
        return false;
    }

    // The game is playable without sound
    if (!audioEngine.init())
    {
        LG_W("Audio is disabled");
    }

    setupDataModelMenu();
    model.setupDataModelConnecting();
    moddingTools.setupDataModel(userInterface);
    atlasDebug.bind(&userInterface, &model, &renderEngine);
    atlasDebug.setupDataModel(userInterface);

    setupGamepad();
    setupGeneralCtrl();
    setupMenuCtrl();
    setupThirdPersonCtrl();
    setupMapCtrl();
    setupZoomCtrl();

    return true;
}

bool MainWindow::initPost()
{
    // todo: populate mod data in menu
    // modManager.populateMenuData(menuData.mods);
    renderEngine.initPost();
    userInterface.postInit();
    userInterface.menuShow();
    userInterface.tipsShow();
    return true;
}

/** @param screen  0: primary screen. nullptr if there is no screen at all */
static GLFWmonitor* selectMonitor(uint32_t screen)
{
    int num = 0;
    GLFWmonitor** monitors = glfwGetMonitors(&num);  // the primary one is first
    for (int i = 0; i < num; ++i)
    {
        LG_I("Screen {}: {}", i, glfwGetMonitorName(monitors[i]));
    }
    if (screen < (uint32_t)num)
    {
        return monitors[screen];
    }
    LG_W("Screen {} does not exist, use the primary one", screen);
    return glfwGetPrimaryMonitor();
}

bool MainWindow::createWindow()
{
    uint32_t wWidth = CFG_UINT(config, 0.0f, "win", "width");
    uint32_t wHeight = CFG_UINT(config, 0.0f, "win", "height");
    const uint32_t screen = CFG_UINT(config, 0.0f, "win", "screen");
    string wModeStr = CFG_STRING(config, "Borderless", "win", "win-mode");
    WindowMode winMode = magic_enum::enum_cast<WindowMode>(wModeStr).value_or(
        WindowMode::Borderless);

    GLFWmonitor* const selected = selectMonitor(screen);
    if (!selected)
    {
        LG_E("No screen found");
        return false;
    }
    GLFWmonitor* monitor = nullptr;  // only if it covers the whole screen
    switch (winMode)
    {
        case WindowMode::Windowed:
        {
            if (wWidth == 0 || wHeight == 0)
            {
                wWidth = 1080;
                wHeight = 720;
            }
            glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
        }
        break;
        case WindowMode::Borderless:
        {
            monitor = selected;
            const GLFWvidmode* mode = glfwGetVideoMode(monitor);
            glfwWindowHint(GLFW_RED_BITS, mode->redBits);
            glfwWindowHint(GLFW_GREEN_BITS, mode->greenBits);
            glfwWindowHint(GLFW_BLUE_BITS, mode->blueBits);
            glfwWindowHint(GLFW_REFRESH_RATE, mode->refreshRate);
            if (wWidth == 0 || wHeight == 0)
            {
                wWidth = mode->width;
                wHeight = mode->height;
            }
            break;
        }
        case WindowMode::Fullscreen:
        {
            monitor = selected;
            if (wWidth == 0 || wHeight == 0)
            {
                const GLFWvidmode* mode = glfwGetVideoMode(monitor);
                wWidth = mode->width;
                wHeight = mode->height;
            }
            break;
        }
    }

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    window = glfwCreateWindow(wWidth, wHeight, "window", monitor, nullptr);
    if (!window)
    {
        LG_E("Could not create GLFW window");
        return false;
    }
    if (!monitor && screen != 0)
    {
        // Center of the screen, otherwise the window manager decides
        int x, y, width, height, winWidth, winHeight;
        glfwGetMonitorWorkarea(selected, &x, &y, &width, &height);
        glfwGetWindowSize(window, &winWidth, &winHeight);
        glfwSetWindowPos(window,
                         x + std::max(0, (width - winWidth) / 2),
                         y + std::max(0, (height - winHeight) / 2));
    }
    glfwSetWindowUserPointer(window, this);
    glfwSetKeyCallback(window, keyCallback);
    glfwSetCharCallback(window, charCallback);

    // Call bgfx::renderFrame before bgfx::init to signal to bgfx not to create
    // a render thread. Most graphics APIs must be used on the same thread that
    // created the window.
    bgfx::renderFrame();

    // Initialize bgfx using the native window handle and window resolution.
    bgfx::Init init;
#if BX_PLATFORM_OSX
    init.type = bgfx::RendererType::Metal;
#elif BX_PLATFORM_LINUX || BX_PLATFORM_BSD
    init.type = bgfx::RendererType::Vulkan;
#elif BX_PLATFORM_WINDOWS
    init.type = bgfx::RendererType::Vulkan;
#else
    init.type = bgfx::RendererType::Count;
#endif
    init.debug = true;
#if BX_PLATFORM_LINUX || BX_PLATFORM_BSD
    init.platformData.ndt = glfwGetX11Display();
    init.platformData.nwh = (void*)(uintptr_t)glfwGetX11Window(window);
#elif BX_PLATFORM_OSX
    init.platformData.nwh = glfwGetCocoaWindow(window);
#elif BX_PLATFORM_WINDOWS
    init.platformData.nwh = glfwGetWin32Window(window);
#endif
    wInfo = readWindowInfo();
    init.resolution.width = (uint32_t)wInfo.size.x;
    init.resolution.height = (uint32_t)wInfo.size.y;
    init.resolution.reset = BGFX_RESET_VSYNC;
    // Instance data and transient geometry of a frame, default: 6 MB
    init.limits.maxTransientVbSize = 16 << 20;
    if (!bgfx::init(init))
    {
        LG_E("bgfx initialization failed");
        return false;
    }

    glfwSetScrollCallback(window, scrollCallback);

    return true;
}

void MainWindow::winLoop()
{
    using Clock = std::chrono::steady_clock;
    const auto frameDuration =
        std::chrono::microseconds((uint32_t)(1000000 / maxFps));
    auto lastFrame = Clock::now();
    auto nextFrame = lastFrame + frameDuration;

    while (!glfwWindowShouldClose(window))
    {
        std::this_thread::sleep_until(nextFrame);
        const auto now = Clock::now();
        const auto nowU = tim::nowU();
        const float dt = std::chrono::duration<float>(now - lastFrame).count();
        lastFrame = now;
        nextFrame += frameDuration;
        if (nextFrame < now)
            nextFrame = now;
        filteredFps = 0.9f * filteredFps + 0.1f * (1.0f / dt);

        determineUiEnvironment();
        processUiTasks();

        mouseState.mz = 0;
        glfwPollEvents();
        gamepad.poll(userInterface.getUserInput(),
                     userInterface.getUiEnvironment(),
                     glfwGetWindowAttrib(window, GLFW_FOCUSED) == GLFW_TRUE);
        setupMouseState();
        updateControllerUsed();
        handleWinResize();

        const bool mouseOverUi =
            userInterface.processMouseMove(mouseState.mousePos, 0);
        bool mouseWheelInteract =
            userInterface.processMouseWheel(mouseState.mz, 0);


        ProcessMouseStateNoui();

        for (int i = 0; i < 3; ++i)
        {
            if (mouseState.buttonPressed[i])
            {
                mouseState.pressedOverUi[i] = mouseOverUi;
                userInterface.processMouseButtonDown(i, 0);
            }
            if (mouseState.buttonReleased[i])
            {
                userInterface.processMouseButtonUp(i, 0);
            }
        }

        if (!mouseOverUi && !mouseWheelInteract
            && (model.getGameState() == ClientGameState::GameLoop
                || model.getGameState() == ClientGameState::ModdingTools))
        {
            if (mouseState.mz != 0)
            {
                renderEngine.zoom(mouseState.mz, mouseState.mousePos);
            }
        }
        if (rightStick.getZoom() != 0.0f)
        {
            renderEngine.zoom(rightStick.getZoom() * gamepadZoomSpeed * dt,
                              0.5f * vec2(wInfo.size));
        }
        musicPlayer.update(nowU);
        model.setCurrentTime(renderEngine, nowU);
        model.modelLoop(dt);
        renderEngine.updateWorldView(dt);
        updateClientViewRect();

        if (userInterface.needsDebugValues())
        {
            updateDebugValues(dt, mouseOverUi);
        }

        userInterface.update();

        renderEngine.startFrame();

        switch (model.getGameState())
        {
            case ClientGameState::Init:
                renderEngine.drawLoadingBackground();
                startLoading();
                break;
            case ClientGameState::LoadingMods:
                renderEngine.drawLoadingBackground();
                loadingLoop();
                break;
            case ClientGameState::MainMenu:
                renderUniverse(mouseOverUi);
                break;
            case ClientGameState::GameLoop:
                renderUniverse(mouseOverUi);
                break;
            case ClientGameState::ModdingTools:
                renderModdingTools(mouseOverUi);
                break;
            case ClientGameState::AtlasDebug:
                renderAtlasDebug(mouseOverUi);
                break;
            case ClientGameState::VersionCheck:
            case ClientGameState::Authenticating:
            case ClientGameState::Authenticated:
            case ClientGameState::LoadWorld:
            case ClientGameState::NotifyServerReady:
                // The server is starting or the world is loading
                renderEngine.drawLoadingBackground();
                break;
        }

        userInterface.render();
        renderEngine.endFrame();
    }
}

void MainWindow::updateClientViewRect()
{
    def::SectorCoords tl, br;
    renderEngine.screenToSectorCoordsRel(vec2(-1.0, 1.0), tl);
    renderEngine.screenToSectorCoordsRel(vec2(1.0, -1.0), br);
    model.setClientViewRect(
        def::ClientViewRect{.viewMode = renderEngine.getViewMode(),
                            .zoom = renderEngine.getWorldZoom(),
                            .tl = tl,
                            .br = br});
}

void MainWindow::renderMenu()
{
    renderEngine.drawFullScreenTriangles(
        0, renderEngine.getShaderHandle("distantstars"));
}

void MainWindow::renderUniverse(bool mouseOverUi)
{
    if (model.getGameState() == ClientGameState::GameLoop && !mouseOverUi
        && !userInterface.isMenuOpen())
    {
        if (!model.hoverCrosshairTarget())
        {
            model.updateHover(renderEngine, mouseState.mouseCoords);
        }
    }
    else
    {
        model.clearHoveredEntity();
    }
    updateTooltip(mouseOverUi);
    float zoom = renderEngine.getWorldZoom();
    smath::Rect viewportRect;
    renderEngine.getViewportRect(viewportRect);
    renderEngine.drawFullScreenTriangles(
        0, renderEngine.getShaderHandle("distantstars"));
    renderEngine.drawDistantAsteroids();
    renderEngine.drawSpaceDust(false);
    // renderEngine.drawDebugCheckerboard(
    //     0, renderEngine.getShaderHandle("debuggrid"), 50.0f, 0.02f);
    switch (renderEngine.getViewMode())
    {
        case gfx::GameViewMode::Map:
            processMouseMap(zoom);
            model.drawMap(renderEngine);
            renderEngine.panWorld(panX, panY);
            break;
        case gfx::GameViewMode::ThirdPerson:
            processMouseThirdPerson(zoom);
            model.drawThirdPerson(renderEngine);
            break;
        default:
            break;
    }
    renderEngine.flushQueuedTexRects();
    renderEngine.drawSpaceDust(true);
}

void MainWindow::updateTooltip(bool mouseOverUi)
{
    vector<string> lines;
    if (model.getGameState() == ClientGameState::GameLoop
        && !userInterface.isMenuOpen())
    {
        if (!mouseOverUi)
        {
            lines =
                model.describeObjectsAt(renderEngine, mouseState.mouseCoords);
        }
        else if (auto text = userInterface.getHoveredTooltip(); !text.empty())
        {
            lines.push_back(std::move(text));
        }
    }
    userInterface.setTooltip(vec2(mouseState.mousePos), std::move(lines));
}

void MainWindow::renderAtlasDebug(bool /*mouseOverUi*/)
{
    renderEngine.drawFullScreenTriangles(
        0, renderEngine.getShaderHandle("distantstars"));
    atlasDebug.draw();
}

void MainWindow::renderModdingTools(bool mouseOverUi)
{
    renderEngine.panWorld(panX, panY);
    const glm::vec2 world =
        renderEngine.screenToWorldPixel(mouseState.mousePos);
    const float zoom = renderEngine.getWorldZoom();
    const bool shiftTextureAlign = isShiftPressed();

    if (!mouseOverUi && mouseState.buttonPressed[0])
    {
        moddingTools.onLeftMouseDown(
            world, zoom, dragThreshold, &renderEngine, shiftTextureAlign);
    }
    if (!mouseOverUi && mouseState.buttons[0])
    {
        moddingTools.onLeftMouseDrag(world, zoom, mouseState.dragActive[0]);
    }
    if (mouseState.buttonReleased[0])
    {
        moddingTools.onLeftMouseUp(
            world, zoom, &renderEngine, shiftTextureAlign);
    }

    if (!mouseOverUi && mouseState.buttonPressed[1])
    {
        moddingTools.onRightMouseDown(world, dragThreshold);
    }
    if (!mouseOverUi && mouseState.buttons[1])
    {
        moddingTools.onRightMouseDrag(world, zoom, mouseState.dragActive[1]);
    }
    if (mouseState.buttonReleased[1])
    {
        moddingTools.onRightMouseUp();
    }
    renderEngine.panWorld(panX, panY);
    moddingTools.draw(renderEngine);
    renderEngine.flushQueuedTexRects();
}

bool MainWindow::isShiftPressed() const
{
    return glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS
           || glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
}

void MainWindow::processMouseMap(float zoom)
{
    // Mouse gestures which started on the ui (e.g. a click on a context menu
    // entry) must not reach the map.
    if (!mouseState.pressedOverUi[0])
    {
        if (mouseState.buttonPressed[0])
        {
            userInterface.interactHide();
        }
        if (mouseState.dragActive[0])
        {
            drawWorldRectangle(mouseState.mouseCoordsPressed[0],
                               mouseState.mouseCoords,
                               dragBoxColor,
                               dragBoxThickness / zoom,
                               0.0f);
        }
        if (mouseState.dragFinished[0])
        {
            model.selectEntitiesInsideRect(mouseState.mouseCoordsPressed[0],
                                           mouseState.mouseCoordsReleased[0]);
        }
        else if (mouseState.singleClick[0])
        {
            model.clickEntityAtWorldPos(
                renderEngine, mouseState.mouseCoords, isShiftPressed());
        }
    }

    if (!mouseState.pressedOverUi[1])
    {
        const bool ctrlPressed =
            glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS
            || glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS;

        if (mouseState.buttonPressed[1])
        {
            userInterface.interactHide();
            // Shift may be released before the button
            queueMoveCmd = isShiftPressed();
            // Ctrl forces a move command, even if an object is clicked
            interactTarget.reset();
            if (!ctrlPressed)
            {
                interactTarget = model.pickInteractTarget(
                    renderEngine, mouseState.mouseCoords);
            }
        }

        if (!interactTarget)
        {
            // The target follows the mouse while the button is held, but only
            // one is added to the queue per click
            if (queueMoveCmd ? mouseState.buttonPressed[1]
                             : mouseState.buttons[1])
            {
                model.selectedEntitiesMoveCmd(mouseState.mouseCoords,
                                              queueMoveCmd);
            }
        }
        else if (mouseState.singleClick[1] || mouseState.longClick[1])
        {
            userInterface.interactShow(
                mouseState.mousePos, model.buildInteractMenu(*interactTarget));
        }
    }
}

void MainWindow::processMouseThirdPerson(float zoom)
{
    if (!controllerUsed)
    {
        model.getThirdPersonControl().ptrPos = mouseState.mouseCoords.sectorPos;
    }
}

void MainWindow::drawWorldRectangle(const def::SectorCoords& A,
                                    const def::SectorCoords& B,
                                    uint32_t colorABGR,
                                    float thickness,
                                    float rotationRad)
{
    vec2 offsA = model.getWorld().getWorldPosSectorOffset(
        A.pos.x,
        A.pos.y,
        renderEngine.getSectorOffsetX(),
        renderEngine.getSectorOffsetY());
    vec2 offsB = model.getWorld().getWorldPosSectorOffset(
        B.pos.x,
        B.pos.y,
        renderEngine.getSectorOffsetX(),
        renderEngine.getSectorOffsetY());
    vec2 a = offsA + A.sectorPos;
    vec2 b = offsB + B.sectorPos;
    vec2 pos = (a + b) / 2.0f;
    vec2 size = glm::abs(b - a);
    renderEngine.drawShapeRectangle(
        pos, size, colorABGR, thickness, rotationRad);
}

void MainWindow::processUiTasks()
{
    std::vector<std::function<void()>> batch;
    {
        std::lock_guard<std::mutex> lock(uiTaskMutex);
        batch.swap(uiTasks);
    }
    for (auto& task : batch)
    {
        task();
    }
}

void MainWindow::drainUiTasksForShutdown()
{
    for (;;)
    {
        std::vector<std::function<void()>> batch;
        {
            std::lock_guard<std::mutex> lock(uiTaskMutex);
            batch.swap(uiTasks);
        }
        if (batch.empty())
        {
            return;
        }
        for (auto& task : batch)
        {
            task();
        }
    }
}

void MainWindow::startLoading()
{
    // Prevent multiple calls
    if (model.getGameState() != ClientGameState::Init
        || loadingThread.joinable())
    {
        LG_W("Loading already started, ignoring duplicate call");
        return;
    }

    userInterface.showDocument(userInterface.getDocumentHandle("mod-loading"));

    LG_I("Start loading mods...");
    std::promise<bool> loadingPromise;
    loadingFuture = loadingPromise.get_future();
    loadingThread = std::thread(
        [this](std::promise<bool> succ)
        {
            std::vector<std::string> modList;
            if (!modManager.parseModList(options.moddir + "/modlist.txt",
                                         modList))
            {
                LG_E("Failed to parse mod list");
                succ.set_value(false);
                return;
            }
            if (!modManager.checkDependencies(modList, "modules"))
            {
                LG_E("Failed to check dependencies");
                succ.set_value(false);
                return;
            }
            mod::PtrHandles ptrHandles{
                .renderEngine = &renderEngine,
                .spineIntegration = &spineIntegration,
                .userInterface = &userInterface,
                .locale = &locale,
                .runUiBool = [this](std::function<bool()> fn) -> bool
                {
                    auto p = std::make_shared<std::promise<bool>>();
                    std::future<bool> fut = p->get_future();
                    {
                        std::lock_guard<std::mutex> lock(uiTaskMutex);
                        uiTasks.push_back(
                            [fn = std::move(fn), p]()
                            {
                                try
                                {
                                    p->set_value(fn());
                                }
                                catch (...)
                                {
                                    p->set_exception(std::current_exception());
                                }
                            });
                    }
                    try
                    {
                        return fut.get();
                    }
                    catch (...)
                    {
                        return false;
                    }
                },
            };
            if (!modManager.loadMods(ptrHandles))
            {
                LG_E("Failed to load mods");
                succ.set_value(false);
                return;
            }
            succ.set_value(true);
        },
        std::move(loadingPromise));

    // Set state immediately to prevent calling startLoading() again
    model.startLoadingMods();
}

void MainWindow::loadingLoop()
{
    if (loadingFuture.valid()
        && loadingFuture.wait_for(std::chrono::seconds(0))
               == std::future_status::ready)
    {
        userInterface.hideDocument(
            userInterface.getDocumentHandle("mod-loading"));
        if (loadingFuture.get())
        {
            LG_I("Mods loaded successfully");
            if (loadingThread.joinable())
            {
                loadingThread.join();
            }

            initPost();
            musicPlayer.setTracks(modManager.getMusicFiles());
            gotoMainMenu();
        }
        else
        {
            LG_E("Failed to load mods");
            exit(1);
        }
    }
}

void MainWindow::startLocalGame(const string& path,
                                sphyc::AfterConnectState after,
                                const string& worldConf)
{
    userInterface.setInGame(after == sphyc::AfterConnectState::Game);
    startLocalServer(path, worldConf);
    connectToServer(net::ConnectDataMenu, after);
}

void MainWindow::gotoMainMenu()
{
    userInterface.setupViewModeUi(gfx::GameViewMode::Menu);
    userInterface.tipsShow();
    startLocalGame(options.bindir + "/data/menu-server",
                   sphyc::AfterConnectState::Menu);
}

void MainWindow::shutdownLocalServer()
{
    // if (localServerProc.IsRunning())
    {
        model.shutdownLocalServer();
        localServerProc.Wait();
        LG_E("Server process shut down successfully");
    }
}

void MainWindow::startLocalServer(const string& savedir,
                                  const string& worldConf)
{
    shutdownLocalServer();
    // todo: Abstract file names for apple and windows cross compatibility
    std::vector<std::string> args = {"-s", savedir};
    if (!worldConf.empty())
    {
        args.insert(args.end(), {"-f", worldConf});
    }
    localServerProc.Start(options.bindir + "/game-server", args);
}

void MainWindow::setupMouseState()
{
    double mx, my;
    glfwGetCursorPos(window, &mx, &my);
    mouseState.mousePos = glm::vec2(mx, my);

    mouseState.buttons[0] =
        glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    mouseState.buttons[1] =
        glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
    mouseState.buttons[2] =
        glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_MIDDLE) == GLFW_PRESS;
}

void MainWindow::updateControllerUsed()
{
    constexpr float minMovement = 4.0f;  // [px], a mouse is never quite still
    const bool mousePressed =
        mouseState.buttons[0] || mouseState.buttons[1] || mouseState.buttons[2];
    // Not during a click, the menu would move the focus and scroll away
    if (gamepad.isUsed() && !mousePressed)
    {
        controllerUsed = true;
        lastUsedMousePos = mouseState.mousePos;
    }
    else if (glm::distance(mouseState.mousePos, lastUsedMousePos) > minMovement
             || mousePressed)
    {
        controllerUsed = false;
        lastUsedMousePos = mouseState.mousePos;
    }
    userInterface.setNavigationActive(controllerUsed);
    // y of the world goes down
    model.setAimStick(controllerUsed ? std::optional<vec2>(rightStick.getAim()
                                                           * vec2(1.0f, -1.0f))
                                     : std::nullopt);
}

void MainWindow::ProcessMouseStateNoui()
{
    renderEngine.screenToSectorCoords(mouseState.mousePos,
                                      mouseState.mouseCoords);

    float zoom = renderEngine.getWorldZoom();
    mouseState.processMouseButton(0, zoom, dragThreshold);
    mouseState.processMouseButton(1, zoom, dragThreshold);
    mouseState.processMouseButton(2, zoom, dragThreshold);

    mouseState.lastButtons[0] = mouseState.buttons[0];
    mouseState.lastButtons[1] = mouseState.buttons[1];
    mouseState.lastButtons[2] = mouseState.buttons[2];
}

WindowInfo MainWindow::readWindowInfo() const
{
    WindowInfo info;
    glfwGetWindowSize(window, &info.size.x, &info.size.y);
    // Where the window size is not in pixels (macOS), the system already
    // scales the window
    int fbWidth = 0;
    int fbHeight = 0;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    glfwGetFramebufferSize(window, &fbWidth, &fbHeight);
    glfwGetWindowContentScale(window, &scaleX, &scaleY);
    if (fbWidth > 0 && info.size.x > 0 && scaleX > 0.0f)
    {
        info.scale = scaleX * float(info.size.x) / float(fbWidth);
    }
    return info;
}

void MainWindow::handleWinResize()
{
    const WindowInfo old = wInfo;
    wInfo = readWindowInfo();
    if (wInfo.size != old.size || wInfo.scale != old.scale)
    {
        bgfx::reset(
            (uint32_t)wInfo.size.x, (uint32_t)wInfo.size.y, BGFX_RESET_VSYNC);
        renderEngine.setWindowSize(wInfo.size.x, wInfo.size.y, wInfo.scale);
        userInterface.setDimensions(wInfo.size, wInfo.scale);
    }
}

void MainWindow::errorCallback(int error, const char* description)
{
    LG_E("GLFW error {}: {}", error, description);
}

void MainWindow::keyCallback(GLFWwindow* window,
                             int key,
                             int scancode,
                             int action,
                             int mods)
{
    // Retrieve the user pointer and call the instance method
    MainWindow* self =
        static_cast<MainWindow*>(glfwGetWindowUserPointer(window));
    if (self)
    {
        self->onKey(key, scancode, action, mods);
    }
}

void MainWindow::onKey(int key, int scancode, int action, int mods)
{
    if (action == GLFW_PRESS && key == GLFW_KEY_ENTER
        && mods == GLFW_MOD_CONTROL)
    {
        userInterface.toggleChat();
        return;
    }

    if (action == GLFW_PRESS && key == GLFW_KEY_P && mods == GLFW_MOD_CONTROL)
    {
        userInterface.toggleDebug();
        return;
    }

    if (model.getGameState() == ClientGameState::AtlasDebug)
    {
        if ((action == GLFW_PRESS || action == GLFW_REPEAT)
            && key == GLFW_KEY_LEFT)
        {
            atlasDebug.onKeyPrevMip();
            return;
        }
        if ((action == GLFW_PRESS || action == GLFW_REPEAT)
            && key == GLFW_KEY_RIGHT)
        {
            atlasDebug.onKeyNextMip();
            return;
        }
    }

    if (action == GLFW_PRESS
        && !userInterface.processKeyDown(glfwToRmlKey(key)))
    {
        return;
    }
    else if (action == GLFW_REPEAT
             && !userInterface.processKeyDown(glfwToRmlKey(key)))
    {
        return;
    }
    else if (action == GLFW_RELEASE
             && !userInterface.processKeyUp(glfwToRmlKey(key)))
    {
        return;
    }

    if (action == GLFW_PRESS
        && model.getGameState() == ClientGameState::ModdingTools)
    {
        const bool accel =
            (mods & GLFW_MOD_CONTROL) != 0 || (mods & GLFW_MOD_SUPER) != 0;
        if (accel && key == GLFW_KEY_C
            && moddingTools.onEditorKey(modding::ModdingEditorKey::Copy))
        {
            return;
        }
        if (accel && key == GLFW_KEY_V
            && moddingTools.onEditorKey(modding::ModdingEditorKey::Paste))
        {
            return;
        }
        if (key == GLFW_KEY_DELETE
            && moddingTools.onEditorKey(modding::ModdingEditorKey::Delete))
        {
            return;
        }
    }

    // Check specific event types
    InputEvent::Identifier identifier = InputEvent::Key::encodeIdentifier(
        userInterface.getUiEnvironment(), key, mods, action);
    if (userInterface.getUserInput().processEvent(identifier, {}))
    {
        return;
    }
    // Check general event type
    identifier = InputEvent::Key::encodeIdentifier(
        ui::InputEvent::Environment::General, key, mods, action);
    if (userInterface.getUserInput().processEvent(identifier, {}))
    {
        return;
    }
}

void MainWindow::charCallback(GLFWwindow* window, unsigned int codepoint)
{
    MainWindow* self =
        static_cast<MainWindow*>(glfwGetWindowUserPointer(window));
    if (self)
    {
        self->onChar(codepoint);
    }
}

void MainWindow::onChar(unsigned int codepoint)
{
    userInterface.processTextInput(static_cast<Rml::Character>(codepoint));
}

void MainWindow::scrollCallback(GLFWwindow* window,
                                double xoffset,
                                double yoffset)
{
    MainWindow* self =
        static_cast<MainWindow*>(glfwGetWindowUserPointer(window));
    if (self)
    {
        self->onScroll(xoffset, yoffset);
    }
}

void MainWindow::onScroll(double xoffset, double yoffset)
{
    mouseState.mz = static_cast<int>(yoffset);
}

Rml::Input::KeyIdentifier MainWindow::glfwToRmlKey(int key)
{
    using namespace Rml::Input;

    switch (key)
    {
        case GLFW_KEY_LEFT:
            return KI_LEFT;
        case GLFW_KEY_RIGHT:
            return KI_RIGHT;
        case GLFW_KEY_UP:
            return KI_UP;
        case GLFW_KEY_DOWN:
            return KI_DOWN;

        case GLFW_KEY_BACKSPACE:
            return KI_BACK;
        case GLFW_KEY_DELETE:
            return KI_DELETE;
        case GLFW_KEY_KP_ENTER:
            return KI_NUMPADENTER;
        case GLFW_KEY_ENTER:
            return KI_RETURN;
        case GLFW_KEY_TAB:
            return KI_TAB;
        case GLFW_KEY_ESCAPE:
            return KI_ESCAPE;

        case GLFW_KEY_HOME:
            return KI_HOME;
        case GLFW_KEY_END:
            return KI_END;
        case GLFW_KEY_PAGE_UP:
            return KI_PRIOR;
        case GLFW_KEY_PAGE_DOWN:
            return KI_NEXT;
    }

    return KI_UNKNOWN;
}

void MainWindow::setDebugOverlays(dbgdraw::Overlays overlays)
{
    model.setOverlays(overlays);
}

void MainWindow::updateDebugValues(float deltaTimeSec, bool ptrOverUi)
{
    const auto num = [](float value) { return fmt::format("{:.2f}", value); };
    const auto position = [](const vec2& pos)
    { return fmt::format("{:.1f} / {:.1f}", pos.x, pos.y); };

    const string fps = fmt::format("{:.0f}", filteredFps);
    const string frameTime = fmt::format("{:.1f} ms", deltaTimeSec * 1000.0f);
    const string gameState(magic_enum::enum_name(model.getGameState()));
    const string viewMode(magic_enum::enum_name(renderEngine.getViewMode()));
    const string zoom = fmt::format("{:.3f}", renderEngine.getWorldZoom());
    const auto& timeSync = model.getTimeSyncData();
    const string latency =
        fmt::format("{:.1f} ms", timeSync.serverLatency / 1.0e6f);
    const auto& pointer = mouseState.mouseCoords;
    const string pointerSector =
        fmt::format("{} / {}", pointer.pos.x, pointer.pos.y);
    const string pointerPos = position(pointer.sectorPos);
    const vec2 camera = renderEngine.getWorldCameraPosition();

    DebugValues values;
    values.info = {{"FPS", fps},
                   {"Frame", frameTime},
                   {"Latency", latency},
                   {"View", viewMode},
                   {"Zoom", zoom},
                   {"Sector", pointerSector},
                   {"Pointer", pointerPos}};
    values.object = describeSelectedObject();
    values.input = {
        {"Pointer",
         {{"Screen",
           fmt::format(
               "{} / {}", mouseState.mousePos.x, mouseState.mousePos.y)},
          {"Over UI", ptrOverUi ? "yes" : "no"},
          {"Sector", pointerSector},
          {"Sector position", pointerPos}}}};
    values.view = {
        {"Window",
         {{"Size", fmt::format("{} x {}", wInfo.size.x, wInfo.size.y)},
          {"Scale", fmt::format("{:.2f}", wInfo.scale)}}},
        {"Timing", {{"FPS (smoothed)", fps}, {"Frame", frameTime}}},
        {"World camera",
         {{"Zoom", zoom},
          {"Position", position(camera)},
          {"Sector offset",
           fmt::format("{} / {}",
                       renderEngine.getSectorOffsetX(),
                       renderEngine.getSectorOffsetY())}}}};
    values.game = {{"Client",
                    {{"Version", version::VERSION_STRING},
                     {"Game state", gameState},
                     {"View mode", viewMode}}}};
    values.connection = {
        {"Timing",
         {{"Latency", latency},
          {"Time offset", num(timeSync.serverOffset / 1.0e6f) + " ms"}}}};
    userInterface.setDebugValues(std::move(values));
}

vector<DebugSection> MainWindow::describeSelectedObject()
{
    const auto num = [](float value) { return fmt::format("{:.2f}", value); };
    const auto vec = [](const vec2& value)
    { return fmt::format("{:.2f} / {:.2f}", value.x, value.y); };

    const ecs::EntityId id = model.getSelectedEntity();
    auto& reg = model.getRegistry();
    const game_entity entity = model.getClientRegistry()->enttFromServerId(id);
    if (entity == entt::null || !reg.valid(entity))
    {
        return {{"Selection", {{"Entity", "none"}}}};
    }

    vector<DebugSection> sections = {
        {"Selection",
         {{"Entity", fmt::format("{}", id.index)},
          {"Generation", fmt::format("{}", id.generation)}}}};
    if (const auto* sector = reg.try_get<ecs::SectorId>(entity))
    {
        sections[0].rows.push_back(
            {"Sector id", fmt::format("{}", sector->id)});
    }
    if (const auto* transform = reg.try_get<ecs::Transform>(entity))
    {
        sections.push_back({"Transform",
                            {{"Position", vec(transform->pos)},
                             {"Rotation", num(transform->rot)}}});
    }
    if (const auto* body = reg.try_get<ecs::PhysicsBody>(entity))
    {
        sections.push_back({"Physics body",
                            {{"Mass", num(body->mass)},
                             {"Inertia", num(body->inertia)},
                             {"Velocity", vec(body->vel)},
                             {"Rotation velocity", num(body->rotVel)}}});
    }
    if (const auto* thrust = reg.try_get<ecs::PhyThrust>(entity))
    {
        sections.push_back({"Thrust",
                            {{"Global", vec(thrust->thrustGlobal)},
                             {"Local", vec(thrust->thrustLocal)},
                             {"Main max", num(thrust->thrustMainMax)},
                             {"Maneuver max", num(thrust->thrustManeuverMax)},
                             {"Torque", num(thrust->torque)},
                             {"Torque max", num(thrust->maxTorque)},
                             {"Speed max", num(thrust->maxSpd)},
                             {"Rotation max", num(thrust->maxRotVel)}}});
    }
    if (const auto* move = reg.try_get<ecs::MoveCtrl>(entity))
    {
        sections.push_back(
            {"Move control",
             {{"Target sector",
               fmt::format(
                   "{} / {}", move->spPos.pos.x, move->spPos.pos.y)},
              {"Target position", vec(move->spPos.sectorPos)},
              {"Target rotation", num(move->spRot)},
              {"Turn mode", string(magic_enum::enum_name(move->turnMode))},
              {"Look at", vec(move->lookAt)}}});
    }
    return sections;
}


void MainWindow::disconnect()
{
    client.shutdown();
}

void MainWindow::setupDataModelMenu()
{
    // auto menuConstructor = userInterface.getDataModel("menu");
    // if (menuConstructor)
    // {
    //     LG_D("Data model 'menu' created");
    //     menuConstructor.BindEventCallback(
    //         "onNavigate", &UserInterface::onMenuNavigate, &userInterface);
    //     menuConstructor.BindEventCallback("onQuit", &MainWindow::onQuit,
    //     this); menuConstructor.BindEventCallback(
    //         "onBack", &UserInterface::onMenuBack, &userInterface);
    //     menuConstructor.BindEventCallback(
    //         "onExitToMenu", &MainWindow::onExitToMenu, this);
    //     menuConstructor.BindEventCallback(
    //         "onNewGame", &MainWindow::onNewGame, this);
    //     menuConstructor.BindEventCallback(
    //         "onStartModdingTools", &MainWindow::onStartModdingTools, this);
    //     menuConstructor.BindEventCallback(
    //         "onStartAtlasDebug", &MainWindow::onStartAtlasDebug, this);
    //     menuConstructor.BindEventCallback(
    //         "connectToServer", &MainWindow::onConnectToServer, this);

    //     if (auto md_handle =
    //     menuConstructor.RegisterStruct<mod::MenuDataMod>())
    //     {
    //         md_handle.RegisterMember("id", &mod::MenuDataMod::id);
    //         md_handle.RegisterMember("name", &mod::MenuDataMod::name);
    //         md_handle.RegisterMember("description",
    //                                  &mod::MenuDataMod::description);
    //         md_handle.RegisterMember("hasModOptions",
    //                                  &mod::MenuDataMod::hasModOptions);
    //     }
    //     menuConstructor.RegisterArray<std::vector<mod::MenuDataMod>>();
    //     menuConstructor.Bind("mods", &menuData.mods);

    //     if (auto md_handle =
    //             menuConstructor.RegisterStruct<UiMenuConnectData>())
    //     {
    //         md_handle.RegisterMember("token", &UiMenuConnectData::token);
    //         md_handle.RegisterMember("ipAddress",
    //                                  &UiMenuConnectData::ipAddress);
    //         md_handle.RegisterMember("udpPortServ",
    //                                  &UiMenuConnectData::udpPortServ);
    //         md_handle.RegisterMember("tcpPortServ",
    //                                  &UiMenuConnectData::tcpPortServ);
    //         md_handle.RegisterMember("udpPortCli",
    //                                  &UiMenuConnectData::udpPortCli);
    //     }
    //     menuConstructor.Bind("connectData", &menuData.connectData);

    //     menuConstructor.Bind("inGame", &menuData.inGame);

    //     rmlModelMenu = menuConstructor.GetModelHandle();
    // }
}

void MainWindow::onNewGame(Rml::DataModelHandle handle,
                           Rml::Event& event,
                           const Rml::VariantList& args)
{
    auto exeDir = osh::getExecutableDir();

#if BX_PLATFORM_WINDOWS
    fs::path serverExe = exeDir / "limes-server.exe";
#else
    fs::path serverExe = exeDir / "limes-server";
#endif
}

// void MainWindow::onStartModdingTools(Rml::DataModelHandle handle,
//                                      Rml::Event& event,
//                                      const Rml::VariantList& args)
// {
//     model.gotoModdingTools();
// }

// void MainWindow::onStartAtlasDebug(Rml::DataModelHandle handle,
//                                    Rml::Event& event,
//                                    const Rml::VariantList& args)
// {
//     (void)handle;
//     (void)event;
//     (void)args;
//     model.gotoAtlasDebug();
//     atlasDebug.refreshAfterGpuArraysChange();
// }

void MainWindow::connectToServer(const net::ConnectData& connectData,
                                 sphyc::AfterConnectState after)
{
    // todo: remove all the AI bullshit and do the connect/reconnect logic
    // myself. It's all garbage. Monke AI, fucking scam

    disconnect();
    for (int i = 0; i < 10; ++i)
    {
        if (client.connectToServer(connectData))
        {
            break;
        }
        disconnect();
        SLEEP_MS(100);
    }
    model.checkVersion(connectData, after);
}

void MainWindow::onCmd(const std::string& cmd)
{
    model.sendCmdToServer(cmd);
}

void MainWindow::shutdown()
{
    shutdownLocalServer();
    userInterface.menuHide();
    client.shutdown();
    glfwSetWindowShouldClose(window, GLFW_TRUE);
}

void MainWindow::onAfterLoadWorld()
{
    renderEngine.setWorldShape(&model.getWorldShape());
}

void MainWindow::setupGamepad()
{
    const auto stickConfig =
        [this](const char* stick, const Gamepad::StickConfig& def)
    {
        const auto get = [&](const char* name, float value, float max)
        {
            return std::clamp(
                CFG_FLOAT(config, value, "input", "gamepad", stick, name),
                0.0f,
                max);
        };
        return Gamepad::StickConfig{
            .deadband = get("deadband", def.deadband, 0.9f),
            .axisDeadband = get("axis-deadband", def.axisDeadband, 0.9f),
            .curve = std::max(0.1f, get("curve", def.curve, 10.0f))};
    };
    gamepad.setConfig(
        {.leftStick =
             stickConfig("left-stick", {.axisDeadband = 0.1f, .curve = 1.4f}),
         .rightStick = stickConfig("right-stick", {}),
         .triggerThreshold =
             CFG_FLOAT(config, 0.5f, "input", "gamepad", "trigger-threshold")});
    driveStick.setMaxTurnRate(
        CFG_FLOAT(config, 1.8f, "input", "gamepad", "turn-rate"));
    gamepadZoomSpeed =
        CFG_FLOAT(config, gamepadZoomSpeed, "input", "gamepad", "zoom-speed");
    userInterface.getUserInput().setButtonConfig(
        [this](const string& actionId, std::optional<GamepadBinding> def)
        {
            const auto value = config.get(
                {"input", "gamepad", "buttons", actionId}, string(""));
            const auto* name = std::get_if<string>(&value);
            if (name && name->empty())
            {
                return def;
            }
            if (name && *name == "none")
            {
                return std::optional<GamepadBinding>();
            }
            const auto button =
                name ? GamepadBinding::parse(*name) : std::nullopt;
            if (!button)
            {
                LG_E("Unknown controller button for {}", actionId);
                return def;
            }
            return button;
        });
}

void MainWindow::setupGeneralCtrl()
{
    UserInput& userInput = userInterface.getUserInput();
    userInput.addAction({InputEvent::Environment::General},
                        {.id = "menu",
                         .name = "Menu",
                         .description = "Open Menu and close windows",
                         .bindings = {InputAction::KeyBinding{GLFW_KEY_ESCAPE},
                                      GamepadInput::Start},
                         .onPress = [this]()
                         {
                             userInterface.processMenuKey(
                                 model.getGameState()
                                 != ClientGameState::MainMenu);
                         }});
    userInput.addAction(
        {InputEvent::Environment::General},
        {.id = "toggle-map",
         .name = "Toggle map",
         .description = "Switch between ship and map",
         .bindings = {InputAction::KeyBinding{GLFW_KEY_M}, GamepadInput::Back},
         .onPress = [this]() { model.toggleMap(); }});
}

void MainWindow::setupMenuCtrl()
{
    UserInput& userInput = userInterface.getUserInput();
    const auto addNavigation = [&](const char* id,
                                   const char* name,
                                   GamepadInput button,
                                   Rml::Input::KeyIdentifier key)
    {
        userInput.addAction(
            {InputEvent::Environment::Menu},
            {.id = id,
             .name = name,
             .description = "Move the focus in the menu",
             .bindings = {button},
             .onPress = [this, key]() { userInterface.startNavigation(key); },
             .onRelease = [this, key]()
             { userInterface.stopNavigation(key); }});
    };
    addNavigation(
        "menu-up", "Menu up", GamepadInput::DpadUp, Rml::Input::KI_UP);
    addNavigation(
        "menu-down", "Menu down", GamepadInput::DpadDown, Rml::Input::KI_DOWN);
    addNavigation(
        "menu-left", "Menu left", GamepadInput::DpadLeft, Rml::Input::KI_LEFT);
    addNavigation("menu-right",
                  "Menu right",
                  GamepadInput::DpadRight,
                  Rml::Input::KI_RIGHT);
    userInput.addAction(
        {InputEvent::Environment::Menu},
        {.id = "menu-confirm",
         .name = "Confirm",
         .description = "Click the focused element of the menu",
         .bindings = {GamepadInput::A},
         .onPress = [this]() { userInterface.confirmNavigation(); }});
    userInput.addAction({InputEvent::Environment::Menu},
                        {.id = "menu-back",
                         .name = "Back",
                         .description = "Previous menu, or close it",
                         .bindings = {GamepadInput::B},
                         .onPress = [this]()
                         {
                             if (userInterface.isMenuOpen())
                             {
                                 userInterface.processMenuKey(
                                     model.getGameState()
                                     != ClientGameState::MainMenu);
                             }
                         }});
}

void MainWindow::setupZoomCtrl()
{
    UserInput& userInput = userInterface.getUserInput();
    const auto environments = {InputEvent::Environment::ThirdPerson,
                               InputEvent::Environment::Strategic,
                               InputEvent::Environment::Tactical,
                               InputEvent::Environment::ModdingTools};
    userInput.addAction(
        environments,
        {.id = "zoom",
         .name = "Zoom",
         .description = "The right stick zooms while the button is held",
         .bindings = {GamepadInput::LeftBumper},
         .onPress = [this]() { rightStick.setZoomMode(true); },
         .onRelease = [this]() { rightStick.setZoomMode(false); }});
    for (const auto axis : {GamepadStickAxis::RightX, GamepadStickAxis::RightY})
    {
        userInput.addEvents(
            environments,
            "Aim or zoom",
            "Move the crosshair of the ship or zoom",
            InputEvent::GamepadAxis{
                .axis = axis,
                .callback = [this, axis](const InputEvent::EventData& data)
                {
                    const float value =
                        std::get<InputEvent::GamepadAxisData>(data).value;
                    if (axis == GamepadStickAxis::RightX)
                    {
                        rightStick.setX(value);
                    }
                    else
                    {
                        rightStick.setY(value);
                    }
                    return true;
                }});
    }
}

void MainWindow::setupThirdPersonCtrl()
{
    using Control = def::ThirdPersonControl;
    UserInput& userInput = userInterface.getUserInput();

    auto add = [&](const char* id,
                   const char* name,
                   const char* description,
                   vector<InputAction::Binding> bindings,
                   void (Control::*onPress)(),
                   void (Control::*onRelease)())
    {
        userInput.addAction(
            {InputEvent::Environment::ThirdPerson},
            {.id = id,
             .name = name,
             .description = description,
             .bindings = std::move(bindings),
             .onPress = [this, onPress]()
             { (model.getThirdPersonControl().*onPress)(); },
             .onRelease = [this, onRelease]()
             { (model.getThirdPersonControl().*onRelease)(); }});
    };
    auto key = [](uint16_t key) { return InputAction::KeyBinding{key}; };

    add("accelerate",
        "Accelerate",
        "Accelerate the third person control",
        {key(GLFW_KEY_W)},
        &Control::acc,
        &Control::stopAcc);
    add("decelerate",
        "Decelerate",
        "Decelerate the third person control",
        {key(GLFW_KEY_S)},
        &Control::dec,
        &Control::stopDec);
    add("rotate-left",
        "Rotate left",
        "Rotate the third person control counter-clockwise",
        {key(GLFW_KEY_Q)},
        &Control::rotateCCW,
        &Control::stopRotateCCW);
    add("rotate-right",
        "Rotate right",
        "Rotate the third person control clockwise",
        {key(GLFW_KEY_E)},
        &Control::rotateCW,
        &Control::stopRotateCW);
    add("strafe-left",
        "Strafe left",
        "Strafe the third person control left",
        {key(GLFW_KEY_A)},
        &Control::strafeLeft,
        &Control::stopStrafeLeft);
    add("strafe-right",
        "Strafe right",
        "Strafe the third person control right",
        {key(GLFW_KEY_D)},
        &Control::strafeRight,
        &Control::stopStrafeRight);
    add("fire",
        "Fire weapons",
        "Fire the third person control's weapons",
        {key(GLFW_KEY_SPACE), GamepadInput::RightTrigger},
        &Control::fire,
        &Control::stopFire);

    // Left stick: forward and turn, or strafe while the button is pressed
    userInput.addAction(
        {InputEvent::Environment::ThirdPerson},
        {.id = "strafe-mode",
         .name = "Strafe mode",
         .description = "The stick strafes instead of turning",
         .bindings = {GamepadInput::LeftTrigger},
         .onPress = [this]() { driveStick.setStrafe(true); },
         .onRelease = [this]() { driveStick.setStrafe(false); }});
    auto addAxis = [&](const char* name,
                       const char* description,
                       GamepadStickAxis axis,
                       void (def::DriveStick::*set)(float))
    {
        userInput.addEvent(
            InputEvent::Environment::ThirdPerson,
            name,
            description,
            InputEvent::GamepadAxis{
                .axis = axis,
                .callback = [this, set](const InputEvent::EventData& data)
                {
                    (driveStick
                     .*set)(std::get<InputEvent::GamepadAxisData>(data).value);
                    return true;
                }});
    };
    addAxis("Turn or strafe",
            "Turn or strafe the third person control",
            GamepadStickAxis::LeftX,
            &def::DriveStick::setX);
    addAxis("Thrust",
            "Accelerate or decelerate the third person control",
            GamepadStickAxis::LeftY,
            &def::DriveStick::setY);
}

void MainWindow::determineUiEnvironment()
{
    auto viewMode = renderEngine.getViewMode();
    if (userInterface.isMenuOpen())
    {
        userInterface.setUiEnvironment(ui::InputEvent::Environment::Menu);
        return;
    }
    switch (viewMode)
    {
        case gfx::GameViewMode::ThirdPerson:
            userInterface.setUiEnvironment(
                ui::InputEvent::Environment::ThirdPerson);
            break;
        case gfx::GameViewMode::Map:
            userInterface.setUiEnvironment(
                ui::InputEvent::Environment::Tactical);
            break;
        case gfx::GameViewMode::ModdingTools:
            userInterface.setUiEnvironment(
                ui::InputEvent::Environment::ModdingTools);
            break;
        case gfx::GameViewMode::AtlasDebug:
            userInterface.setUiEnvironment(
                ui::InputEvent::Environment::AtlasDebug);
            break;
        case gfx::GameViewMode::Menu:
            userInterface.setUiEnvironment(ui::InputEvent::Environment::Menu);
            break;
        default:
            userInterface.setUiEnvironment(
                ui::InputEvent::Environment::General);
            break;
    }
}

void MainWindow::setupMapCtrl()
{
    UserInput& userInput = userInterface.getUserInput();
    const auto mapEnvironments = {ui::InputEvent::Environment::Strategic,
                                  ui::InputEvent::Environment::Tactical,
                                  ui::InputEvent::Environment::ModdingTools};

    auto addPan = [&](const char* id,
                      const char* name,
                      const char* description,
                      uint16_t key,
                      GamepadInput button,
                      gfx::PanDirection MainWindow::* pan,
                      gfx::PanDirection direction)
    {
        userInput.addAction(
            mapEnvironments,
            {.id = id,
             .name = name,
             .description = description,
             .bindings = {InputAction::KeyBinding{key}, button},
             .onPress = [this, pan, direction]() { this->*pan = direction; },
             .onRelease =
                 [this, pan, direction]()
             {
                 if (this->*pan == direction)
                 {
                     this->*pan = gfx::PanDirection::Stop;
                 }
             }});
    };

    addPan("pan-up",
           "Pan Up",
           "Pan the map up",
           GLFW_KEY_W,
           GamepadInput::DpadUp,
           &MainWindow::panY,
           gfx::PanDirection::Up);
    addPan("pan-down",
           "Pan Down",
           "Pan the map down",
           GLFW_KEY_S,
           GamepadInput::DpadDown,
           &MainWindow::panY,
           gfx::PanDirection::Down);
    addPan("pan-left",
           "Pan Left",
           "Pan the map left",
           GLFW_KEY_A,
           GamepadInput::DpadLeft,
           &MainWindow::panX,
           gfx::PanDirection::Left);
    addPan("pan-right",
           "Pan Right",
           "Pan the map right",
           GLFW_KEY_D,
           GamepadInput::DpadRight,
           &MainWindow::panX,
           gfx::PanDirection::Right);

    userInput.addAction(
        {InputEvent::Environment::Strategic, InputEvent::Environment::Tactical},
        {.id = "center-on-player",
         .name = "Center on Player",
         .description = "Center the view on the map on the player's position",
         .bindings = {InputAction::KeyBinding{GLFW_KEY_P}, GamepadInput::Y},
         .onPress = [this]() { model.centerViewOnPlayer(); }});
}

}  // namespace ui
