#include "gamepad.hpp"
#include <algorithm>

namespace ui
{

namespace
{

// Smaller changes of a stick are noise, 0..1
constexpr float MIN_STICK_MOVEMENT = 0.1f;

/** Nothing is pressed, the triggers are -1 in this state */
GLFWgamepadstate getIdleState()
{
    GLFWgamepadstate state{};
    state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = -1.0f;
    state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = -1.0f;
    return state;
}

}  // namespace

vec2 Gamepad::filterStick(const vec2& raw, const StickConfig& config)
{
    // 0 at the border of the deadband, so there is no jump
    const auto scale = [](float value, float deadband)
    {
        return std::clamp(
            (value - deadband) / std::max(1e-3f, 1.0f - deadband), 0.0f, 1.0f);
    };
    const float length = glm::length(raw);
    const float scaled = scale(length, config.deadband);
    if (length <= 0.0f || scaled <= 0.0f)
    {
        return vec2(0.0f, 0.0f);
    }
    const vec2 stick = raw * (std::pow(scaled, config.curve) / length);
    return {
        std::copysign(scale(std::abs(stick.x), config.axisDeadband), stick.x),
        std::copysign(scale(std::abs(stick.y), config.axisDeadband), stick.y)};
}

bool Gamepad::isUsed() const
{
    return std::ranges::any_of(buttons, [](bool pressed) { return pressed; })
           || sticksMoved;
}

string Gamepad::createMapping(const string& guid,
                              const string& name,
                              int numAxes,
                              int numButtons,
                              int numHats)
{
    // Mice and keyboards are joysticks for GLFW, too. They do not have the same
    // number of axes. The buttons include 4 for the hat.
    if (numAxes != 6 || numHats != 1 || numButtons < 11 + 4 || numButtons > 20)
    {
        return "";
    }
    string safeName = name;
    std::ranges::replace(safeName, ',', ' ');
    return guid + "," + safeName
           + ",a:b0,b:b1,x:b2,y:b3,leftshoulder:b4,rightshoulder:b5,back:b6,"
             "start:b7,guide:b8,leftstick:b9,rightstick:b10,leftx:a0,lefty:a1,"
             "lefttrigger:a2,rightx:a3,righty:a4,righttrigger:a5,dpup:h0.1,"
             "dpright:h0.2,dpdown:h0.4,dpleft:h0.8,platform:Linux,";
}

void Gamepad::addMissingMapping(int joystick)
{
    string& checked = checkedGuids[joystick];
    const char* guid = glfwGetJoystickGUID(joystick);
    if (!guid)
    {
        checked.clear();
        return;
    }
    if (checked == guid)
    {
        return;
    }
    checked = guid;
    if (glfwJoystickIsGamepad(joystick))
    {
        return;
    }
#ifdef __linux__
    int numAxes = 0;
    int numButtons = 0;
    int numHats = 0;
    glfwGetJoystickAxes(joystick, &numAxes);
    glfwGetJoystickButtons(joystick, &numButtons);
    glfwGetJoystickHats(joystick, &numHats);
    const char* name = glfwGetJoystickName(joystick);
    const string mapping = createMapping(
        checked, name ? name : "Controller", numAxes, numButtons, numHats);
    if (!mapping.empty())
    {
        LG_I("Unknown controller {} ({}), using the default layout",
             name ? name : "",
             checked);
        glfwUpdateGamepadMappings(mapping.c_str());
        return;
    }
#endif
    LG_D("Joystick without mapping: {}", checked);
}

bool Gamepad::isPressed(const GLFWgamepadstate& state, GamepadInput input) const
{
    int axis = 0;
    switch (input)
    {
        case GamepadInput::LeftTrigger:
            axis = GLFW_GAMEPAD_AXIS_LEFT_TRIGGER;
            break;
        case GamepadInput::RightTrigger:
            axis = GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER;
            break;
        default:
            return state.buttons[size_t(input)] == GLFW_PRESS;
    }
    const float value = 0.5f * (state.axes[axis] + 1.0f);
    // Hysteresis, a finger is never completely still
    const float threshold = buttons[size_t(input)]
                                ? 0.8f * config.triggerThreshold
                                : config.triggerThreshold;
    return value > threshold;
}

void Gamepad::poll(UserInput& userInput,
                   InputEvent::Environment environment,
                   bool windowFocused)
{
    GLFWgamepadstate state;
    if (joystick < 0 || !glfwGetGamepadState(joystick, &state))
    {
        joystick = -1;
        state = getIdleState();
        for (int i = GLFW_JOYSTICK_1; i <= GLFW_JOYSTICK_LAST; ++i)
        {
            addMissingMapping(i);
            if (glfwJoystickIsGamepad(i) && glfwGetGamepadState(i, &state))
            {
                joystick = i;
                LG_I("Controller connected: {}", glfwGetGamepadName(i));
                break;
            }
        }
    }
    if (!windowFocused)
    {
        // Controllers also send their state to windows in the background
        state = getIdleState();
    }
    process(state, userInput, environment);
}

void Gamepad::process(const GLFWgamepadstate& state,
                      UserInput& userInput,
                      InputEvent::Environment environment)
{
    if (environment != lastEnvironment)
    {
        // The new environment does not know the position of the sticks yet
        axes.fill(0.0f);
        lastEnvironment = environment;
    }

    // First the specific event, then the general one
    const auto send = [&](const auto& encode, const InputEvent::EventData& data)
    {
        return userInput.processEvent(encode(environment), data)
               || userInput.processEvent(
                   encode(InputEvent::Environment::General), data);
    };
    uint8_t held = 0;  // modifiers
    if (isPressed(state, GamepadInput::LeftBumper))
    {
        held |= GamepadBinding::LEFT_BUMPER;
    }
    if (isPressed(state, GamepadInput::RightBumper))
    {
        held |= GamepadBinding::RIGHT_BUMPER;
    }

    for (size_t i = 0; i < buttons.size(); ++i)
    {
        const auto button = static_cast<GamepadInput>(i);
        const bool pressed = isPressed(state, button);
        if (pressed != buttons[i])
        {
            buttons[i] = pressed;
            // The action with most of the held modifiers. They may be released
            // before the button, so the release is sent to all.
            for (int modifiers = GamepadBinding::ALL; modifiers >= 0;
                 --modifiers)
            {
                if (pressed && (modifiers & ~held) != 0)
                {
                    continue;
                }
                const bool used = send(
                    [&](InputEvent::Environment env)
                    {
                        return InputEvent::GamepadButton::encodeIdentifier(
                            env,
                            {button, uint8_t(modifiers)},
                            pressed ? GLFW_PRESS : GLFW_RELEASE);
                    },
                    InputEvent::GamepadButtonData{});
                if (pressed && used)
                {
                    break;
                }
            }
        }
    }

    // Up is negative in the state
    const vec2 left = filterStick({state.axes[GLFW_GAMEPAD_AXIS_LEFT_X],
                                   -state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y]},
                                  config.leftStick);
    const vec2 right = filterStick({state.axes[GLFW_GAMEPAD_AXIS_RIGHT_X],
                                    -state.axes[GLFW_GAMEPAD_AXIS_RIGHT_Y]},
                                   config.rightStick);
    const float values[] = {left.x, left.y, right.x, right.y};
    static_assert(std::size(values) == size_t(GamepadStickAxis::Count));
    for (size_t i = 0; i < axes.size(); ++i)
    {
        if (values[i] != axes[i])
        {
            axes[i] = values[i];
            send(
                [i](InputEvent::Environment env)
                {
                    return InputEvent::GamepadAxis::encodeIdentifier(
                        env, static_cast<GamepadStickAxis>(i));
                },
                InputEvent::GamepadAxisData{.value = values[i]});
        }
    }

    sticksMoved = false;
    for (size_t i = 0; i < axes.size(); ++i)
    {
        sticksMoved |=
            std::abs(axes[i] - lastMovedAxes[i]) > MIN_STICK_MOVEMENT;
    }
    if (sticksMoved)
    {
        lastMovedAxes = axes;
    }
}

}  // namespace ui
