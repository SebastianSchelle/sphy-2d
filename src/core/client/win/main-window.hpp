#ifndef MAIN_WINDOW_HPP
#define MAIN_WINDOW_HPP

#include "atlas-debug-view.hpp"
#include "gamepad.hpp"
#include "localisation.hpp"
#include "process.hpp"
#include "ptr-handle.hpp"
#include "right-stick.hpp"
#include "save-manager.hpp"
#include "spine-integration.hpp"
#include "std-inc.hpp"
#include <GLFW/glfw3.h>
#include <audio-engine.hpp>
#include <bgfx/bgfx.h>
#include <boost/process/v1/child.hpp>
#include <bx/math.h>
#include <client.hpp>
#include <cmd-options.hpp>
#include <config-manager/config-manager.hpp>
#include <control-def.hpp>
#include <functional>
#include <future>
#include <mod-manager.hpp>
#include <modding-tools.hpp>
#include <model.hpp>
#include <music-player.hpp>
#include <mutex>
#include <optional>
#include <render/render-engine.hpp>
#include <render/texture.hpp>
#include <ui/rmlui-renderinterface.hpp>
#include <ui/rmlui-systeminterface.hpp>
#include <ui/user-interface.hpp>
#include <vector>
#include <version.hpp>
#include <widgets.hpp>

namespace ui
{

enum class WindowMode
{
    Windowed,
    Fullscreen,
    Borderless
};

struct MouseState
{
    glm::vec2 mousePos;
    int mz = 0;                                   // scroll delta
    bool buttons[3] = {false, false, false};      // left, right, middle
    bool lastButtons[3] = {false, false, false};  // left, right, middle
    tim::Timepoint timePressed[3] = {tim::getCurrentTimeU(),
                                     tim::getCurrentTimeU(),
                                     tim::getCurrentTimeU()};
    tim::Timepoint lastSingleClick[3] = {tim::getCurrentTimeU(),
                                         tim::getCurrentTimeU(),
                                         tim::getCurrentTimeU()};
    bool buttonPressed[3] = {false, false, false};
    bool buttonReleased[3] = {false, false, false};
    bool singleClick[3] = {false, false, false};
    bool doubleClick[3] = {false, false, false};
    bool longClick[3] = {false, false, false};
    bool hold[3] = {false, false, false};
    bool dragFinished[3] = {false, false, false};
    bool dragActive[3] = {false, false, false};
    bool pressedOverUi[3] = {false, false, false};  // last press began on ui
    def::SectorCoords mouseCoordsPressed[3];
    def::SectorCoords mouseCoordsReleased[3];
    def::SectorCoords mouseCoords;
    void processMouseButton(uint8_t i, float zoom, float dragThreshold);
};

struct WindowInfo
{
    glm::ivec2 size;
    float scale = 1.0f;  // display scale
};

// struct UiMenuConnectData
// {
//     std::string token = "1234abcd1234abcd";
//     std::string ipAddress = "127.0.0.1";
//     int udpPortServ = 29201;
//     int tcpPortServ = 29200;
//     int udpPortCli = 29202;
// };

// struct UiMenuData
// {
//     vector<mod::MenuDataMod> mods;
//     UiMenuConnectData connectData;
//     bool inGame = false;
// };

class MainWindow
{
  public:
    MainWindow(sphy::CmdLinOptionsClient& options);
    ~MainWindow();
    bool initPre();
    bool initPost();
    bool createWindow();
    bool setupRenderEngine();
    bool setupRmlUi();
    void winLoop();
    void startLocalGame(
        const string& path,
        sphyc::AfterConnectState after = sphyc::AfterConnectState::Game,
        const string& worldConf = "");
    /** Leaves the current game, if any, and starts the menu world */
    void gotoMainMenu();
    void setDebugOverlays(dbgdraw::Overlays overlays);
    void shutdown();
    void shutdownLocalServer();

  protected:
    sphyc::Client client;

  private:
    void disconnect(); 
    static void errorCallback(int error, const char* description);
    void onKey(int key, int scancode, int action, int mods);
    void onChar(unsigned int codepoint);
    void onScroll(double xoffset, double yoffset);
    static void keyCallback(GLFWwindow* window,
                            int key,
                            int scancode,
                            int action,
                            int mods);

    static void charCallback(GLFWwindow* window, unsigned int codepoint);
    static void
    scrollCallback(GLFWwindow* window, double xoffset, double yoffset);
    void setupMouseState();
    void ProcessMouseStateNoui();
    void handleWinResize();
    void updateClientViewRect();
    void startLoading();
    void loadingLoop();
    void processUiTasks();
    void drainUiTasksForShutdown();
    void updateDebugValues(float deltaTimeSec, bool ptrOverUi);
    vector<DebugSection> describeSelectedObject();
    void setupDataModelMenu();

    void onNewGame(Rml::DataModelHandle handle,
                   Rml::Event& event,
                   const Rml::VariantList& args);
    void onCmd(const std::string& cmd);

    void onClientShutdown();
    void onAfterLoadWorld();
    void connectToServer(const net::ConnectData& connectData,
                         sphyc::AfterConnectState after);
    void drawWorldRectangle(const def::SectorCoords& start,
                            const def::SectorCoords& end,
                            uint32_t colorABGR,
                            float thickness,
                            float rotationRad = 0.0f);

    static Rml::Input::KeyIdentifier glfwToRmlKey(int key);
    void renderMenu();
    void renderUniverse(bool mouseOverUi);
    /** Describes items under the pointer, in space and in the UI */
    void updateTooltip(bool mouseOverUi);
    void renderModdingTools(bool mouseOverUi);
    void renderAtlasDebug(bool mouseOverUi);
    bool isShiftPressed() const;
    void processMouseMap(float zoom);
    void processMouseThirdPerson(float zoom);
    /** Reads the settings of the controller, before the actions are added */
    void setupGamepad();
    void updateControllerUsed();
    void setupThirdPersonCtrl();
    void setupMapCtrl();
    void setupGeneralCtrl();
    void setupMenuCtrl();
    void setupZoomCtrl();
    void determineUiEnvironment();
    /** Creates a new world if worldConf is set, else the save is used */
    void startLocalServer(const string& savedir, const string& worldConf = "");

    GLFWwindow* window;
    /** Reads size and display scale of the window */
    WindowInfo readWindowInfo() const;
    WindowInfo wInfo;
    MouseState mouseState;
    Gamepad gamepad;
    // The controller was used after the mouse, shows the crosshair
    bool controllerUsed = false;
    vec2 lastUsedMousePos = vec2(0.0f, 0.0f);
    RightStick rightStick;
    float gamepadZoomSpeed = 10.0f;  // [zoom-steps/s]
    // Object under the pointer when the right button was pressed (map mode)
    std::optional<sphyc::InteractTarget> interactTarget;
    bool queueMoveCmd = false;  // shift was held at the right click
    gfx::RenderEngine renderEngine;
    gfx::RmlUiRenderInterface rmlUiRenderInterface;
    ui::RmlUiSystemInterface rmlUiSystemInterface;
    cfg::ConfigManager config;
    sphy::CmdLinOptionsClient options;
    mod::ModManager modManager;
    audio::AudioEngine audioEngine;
    audio::MusicPlayer musicPlayer;
    ui::UserInterface userInterface;
    modding::ModdingTools moddingTools;
    AtlasDebugView atlasDebug;
    sphyc::Model model;
    def::DriveStick driveStick{model.getThirdPersonControl()};
    ui::Localisation locale;
    sphyc::SaveManager saveManager;
    gfx::SpineIntegration spineIntegration;

    UiDocHandle modLoadingHandle;

    std::thread loadingThread;
    std::future<bool> loadingFuture;

    std::mutex uiTaskMutex;
    std::vector<std::function<void()>> uiTasks;

    Rml::DataModelHandle rmlModelMenu;
    Rml::DataModelHandle rmlModelHud;


    gfx::PanDirection panX = gfx::PanDirection::Stop;
    gfx::PanDirection panY = gfx::PanDirection::Stop;

    float dragThreshold = 0.0f;
    uint32_t dragBoxColor = 0x20ffffff;
    float dragBoxThickness = 1.0f;
    float maxFps;
    float filteredFps = 60.0f;
    ecs::PtrHandle ptrHandle;
    osh::Process localServerProc;
};

}  // namespace ui


#endif