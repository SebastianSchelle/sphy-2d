#ifndef UI_USER_INPUT_HPP
#define UI_USER_INPUT_HPP

#include <GLFW/glfw3.h>
#include <initializer_list>
#include <memory>
#include <optional>
#include <std-inc.hpp>

namespace ui
{

/** Buttons as in GLFW_GAMEPAD_BUTTON_*, the triggers are buttons as well */
enum class GamepadInput : uint8_t
{
    A,
    B,
    X,
    Y,
    LeftBumper,
    RightBumper,
    Back,
    Start,
    Guide,
    LeftThumb,
    RightThumb,
    DpadUp,
    DpadRight,
    DpadDown,
    DpadLeft,
    LeftTrigger,
    RightTrigger,
    Count,
};
/** Name in the config, e.g. "left-trigger" */
std::optional<GamepadInput> parseGamepadInput(const string& name);

/** A button, optionally only while bumpers are held */
struct GamepadBinding
{
    enum Modifier : uint8_t
    {
        LEFT_BUMPER = 1 << 0,
        RIGHT_BUMPER = 1 << 1,
        ALL = LEFT_BUMPER | RIGHT_BUMPER,
    };
    GamepadBinding(GamepadInput button, uint8_t modifiers = 0)
        : button(button), modifiers(modifiers)
    {
    }
    /** As in the config, e.g. "a" or "left-bumper+a" */
    static std::optional<GamepadBinding> parse(const string& name);
    bool operator==(const GamepadBinding&) const = default;

    GamepadInput button;
    uint8_t modifiers;
};

enum class GamepadStickAxis : uint8_t
{
    LeftX,  // right is positive
    LeftY,  // up is positive
    RightX,
    RightY,
    Count,
};

struct InputEvent
{
    typedef uint32_t Identifier;
    static constexpr Identifier INVALID_ID = 0xFFFFFFFF;
    enum class Type
    {
        Key,
        Scroll,
        MouseButton,
        MouseAxis,
        MouseWheel,
        GamepadButton,
        GamepadAxis,
    };
    enum class Environment
    {
        General,
        Menu,
        ThirdPerson,
        Strategic,
        Tactical,
        ModdingTools,
        AtlasDebug,
    };

    struct KeyData
    {
    };
    struct MouseWheelData
    {
        double offset;
    };
    struct MouseButtonData
    {
        int button;
    };
    struct MouseAxisData
    {
        float value;
    };
    struct GamepadButtonData
    {
    };
    struct GamepadAxisData
    {
        float value;  // -1..1, without the deadzone
    };
    typedef std::variant<KeyData,
                         MouseWheelData,
                         MouseButtonData,
                         MouseAxisData,
                         GamepadButtonData,
                         GamepadAxisData>
        EventData;
    typedef std::function<bool(const EventData& eventData)> EventCallback;

    struct Key
    {
        static Identifier encodeIdentifier(Environment environment,
                                           uint16_t key,
                                           uint8_t modifiers,
                                           uint8_t action);
        Identifier encodeIdentifier(Environment environment) const;
        static void decodeIdentifier(Identifier identifier,
                                     Environment& environment,
                                     uint16_t& key,
                                     uint8_t& modifiers,
                                     uint8_t& action);
        void decodeIdentifier(Identifier identifier, Environment& environment);
        uint16_t key;
        uint8_t modifiers = 0;
        uint8_t action = GLFW_PRESS;
        EventCallback callback;
    };
    struct MouseWheel
    {
        Identifier createIdentifier(Environment environment) const;
        void decodeIdentifier(Identifier identifier, Environment& environment);
        uint8_t axis;
        EventCallback callback;
    };
    struct MouseButton
    {
        Identifier createIdentifier(Environment environment) const;
        void decodeIdentifier(Identifier identifier, Environment& environment);
        uint8_t action;
        EventCallback callback;
    };
    struct MouseAxis
    {
        Identifier createIdentifier(Environment environment) const;
        void decodeIdentifier(Identifier identifier, Environment& environment);
        uint8_t axis;
        EventCallback callback;
    };
    struct GamepadButton
    {
        static Identifier encodeIdentifier(Environment environment,
                                           const GamepadBinding& binding,
                                           uint8_t action);
        Identifier encodeIdentifier(Environment environment) const;
        GamepadBinding binding;
        uint8_t action = GLFW_PRESS;
        EventCallback callback;
    };
    /** Called with GamepadAxisData each time the value changes */
    struct GamepadAxis
    {
        static Identifier encodeIdentifier(Environment environment,
                                           GamepadStickAxis axis);
        Identifier encodeIdentifier(Environment environment) const;
        GamepadStickAxis axis;
        EventCallback callback;
    };
    typedef std::variant<Key,
                         GamepadButton,
                         GamepadAxis /*, MouseWheel, MouseButton, MouseAxis*/>
        Event;

    Identifier identifier = INVALID_ID;
    Identifier master = INVALID_ID;
    string name;
    string description;
    Event event;

    InputEvent(Identifier id,
               Identifier masterId,
               string name_,
               string description_,
               Event event_)
        : identifier(id), master(masterId), name(std::move(name_)),
          description(std::move(description_)), event(std::move(event_))
    {
    }
};

/**
 * Something the user can do with any of its bindings (keys or buttons of the
 * controller). It ends when none of them is pressed anymore.
 */
struct InputAction
{
    struct KeyBinding
    {
        uint16_t key;
        uint8_t modifiers = 0;
    };
    typedef std::variant<KeyBinding, GamepadBinding> Binding;
    typedef std::function<void()> Callback;

    string id;  // to change the controller button in the config
    string name;
    string description;
    vector<Binding> bindings;
    Callback onPress;
    Callback onRelease = nullptr;
};

class UserInput
{
  public:
    /**
     * Returns the controller button for the action, nullopt if it has none.
     * @param def  button which is set in the code
     */
    typedef std::function<std::optional<GamepadBinding>(
        const string& actionId,
        std::optional<GamepadBinding> def)>
        ButtonConfig;

    UserInput();
    ~UserInput();
    InputEvent::Identifier
    addEvent(const InputEvent::Environment& environment,
             const string& name,
             const std::string& description,
             const InputEvent::Event& event,
             const InputEvent::Identifier& master = InputEvent::INVALID_ID);
    void
    addEvents(std::initializer_list<InputEvent::Environment> environments,
              const string& name,
              const std::string& description,
              const InputEvent::Event& event,
              const InputEvent::Identifier& master = InputEvent::INVALID_ID);
    /** Adds the press and release events for all bindings of the action */
    void addAction(std::initializer_list<InputEvent::Environment> environments,
                   const InputAction& action);
    /** Has to be set before the actions are added */
    void setButtonConfig(ButtonConfig config)
    {
        buttonConfig = std::move(config);
    }
    /**
     * Ends all pressed actions of the environment and centers the axes. To be
     * called when it is left, because it does not get the release events.
     */
    void releaseAll(InputEvent::Environment environment);
    bool processEvent(const InputEvent::Identifier& identifier,
                      const InputEvent::EventData& eventData);

  private:
    struct ActionState
    {
        InputEvent::Environment environment;
        uint32_t pressed = 0;  // one bit for each binding
        InputAction::Callback onRelease;
    };
    void addBinding(const std::shared_ptr<ActionState>& state,
                    const InputAction& action,
                    size_t idx);

    std::unordered_map<InputEvent::Identifier, InputEvent> events;
    vector<std::shared_ptr<ActionState>> actions;
    ButtonConfig buttonConfig;
};

}  // namespace ui

#endif