#ifndef UI_GAMEPAD_HPP
#define UI_GAMEPAD_HPP

#include "user-input.hpp"
#include <array>

namespace ui
{

/** Translates the state of a controller into input events */
class Gamepad
{
  public:
    struct StickConfig
    {
        float deadband = 0.15f;  // around the center, 0..1
        // For each axis, so the other one is not moved by accident
        float axisDeadband = 0.0f;
        float curve = 1.5f;  // 1: linear, higher: finer close to the center
    };
    struct Config
    {
        StickConfig leftStick;
        StickConfig rightStick;
        float triggerThreshold = 0.5f;  // pressed from here on, 0..1
    };

    void setConfig(const Config& cfg)
    {
        config = cfg;
    }
    /** Reads the first connected controller and processes its state */
    void poll(UserInput& userInput,
              InputEvent::Environment environment,
              bool windowFocused);
    /** Calls the events of all changed buttons and axes */
    void process(const GLFWgamepadstate& state,
                 UserInput& userInput,
                 InputEvent::Environment environment);

    /**
     * Any button is pressed or a stick was moved in the last update.
     *
     * A constant offset does not count: worn sticks do not return to the
     * center and would take the control from the mouse all the time.
     */
    bool isUsed() const;

    /** Without the deadbands, the remaining range is scaled to 0..1 */
    static vec2 filterStick(const vec2& raw, const StickConfig& config);

    /**
     * Mapping in the format of SDL for controllers which GLFW does not know.
     *
     * Only for Linux: nearly all controllers have the layout of the Xbox
     * controller there, as the drivers report it. Empty for other devices.
     */
    static string createMapping(const string& guid,
                                const string& name,
                                int numAxes,
                                int numButtons,
                                int numHats);

  private:
    /** Makes unknown controllers usable, each device is checked only once */
    void addMissingMapping(int joystick);

    bool isPressed(const GLFWgamepadstate& state, GamepadInput input) const;

    Config config;
    int joystick = -1;
    std::array<string, GLFW_JOYSTICK_LAST + 1> checkedGuids;
    InputEvent::Environment lastEnvironment = InputEvent::Environment::General;
    std::array<bool, size_t(GamepadInput::Count)> buttons{};
    std::array<float, size_t(GamepadStickAxis::Count)> axes{};
    // Position at the last detected movement
    std::array<float, size_t(GamepadStickAxis::Count)> lastMovedAxes{};
    bool sticksMoved = false;
};

}  // namespace ui

#endif
