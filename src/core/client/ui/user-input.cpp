#include "user-input.hpp"

namespace ui
{

std::optional<GamepadInput> parseGamepadInput(const string& name)
{
    static constexpr const char* names[] = {"a",
                                            "b",
                                            "x",
                                            "y",
                                            "left-bumper",
                                            "right-bumper",
                                            "back",
                                            "start",
                                            "guide",
                                            "left-thumb",
                                            "right-thumb",
                                            "dpad-up",
                                            "dpad-right",
                                            "dpad-down",
                                            "dpad-left",
                                            "left-trigger",
                                            "right-trigger"};
    static_assert(std::size(names) == size_t(GamepadInput::Count));
    for (size_t i = 0; i < std::size(names); ++i)
    {
        if (name == names[i])
        {
            return static_cast<GamepadInput>(i);
        }
    }
    return std::nullopt;
}

std::optional<GamepadBinding> GamepadBinding::parse(const string& name)
{
    uint8_t modifiers = 0;
    string button = name;
    for (size_t end; (end = button.find('+')) != string::npos;)
    {
        const auto modifier = parseGamepadInput(button.substr(0, end));
        if (modifier == GamepadInput::LeftBumper)
        {
            modifiers |= LEFT_BUMPER;
        }
        else if (modifier == GamepadInput::RightBumper)
        {
            modifiers |= RIGHT_BUMPER;
        }
        else
        {
            return std::nullopt;
        }
        button = button.substr(end + 1);
    }
    const auto input = parseGamepadInput(button);
    return input ? std::optional(GamepadBinding(*input, modifiers))
                 : std::nullopt;
}

InputEvent::Identifier
InputEvent::Key::encodeIdentifier(Environment environment,
                                  uint16_t key,
                                  uint8_t modifiers,
                                  uint8_t action)
{
    return Identifier(
        (static_cast<uint32_t>(environment) & 0x3f) |       // 6 bit environment
        ((static_cast<uint32_t>(Type::Key) & 0x1f) << 6) |  // 5 bits for type
        ((key & 0x1ff) << 11) |                             // 9 bits for key
        ((modifiers & 0x3f) << 20) |  // 6 bits for modifiers
        ((action & 0x3) << 26));      // 2 bits for action
}

InputEvent::Identifier
InputEvent::Key::encodeIdentifier(const Environment environment) const
{
    return encodeIdentifier(environment, key, modifiers, action);
}

void InputEvent::Key::decodeIdentifier(Identifier identifier,
                                       Environment& environment,
                                       uint16_t& key,
                                       uint8_t& modifiers,
                                       uint8_t& action)
{
    environment = static_cast<Environment>(identifier & 0x3f);
    key = (identifier >> 11) & 0x1ff;
    modifiers = (identifier >> 20) & 0x3f;
    action = (identifier >> 26) & 0x3;
}

void InputEvent::Key::decodeIdentifier(Identifier identifier,
                                       Environment& environment)
{
    decodeIdentifier(identifier, environment, key, modifiers, action);
}

InputEvent::Identifier
InputEvent::GamepadButton::encodeIdentifier(Environment environment,
                                            const GamepadBinding& binding,
                                            uint8_t action)
{
    // Same layout as for the keys
    return Identifier(
        (static_cast<uint32_t>(environment) & 0x3f)
        | ((static_cast<uint32_t>(Type::GamepadButton) & 0x1f) << 6)
        | (static_cast<uint32_t>(binding.button) << 11)
        | ((binding.modifiers & 0x3f) << 20) | ((action & 0x3) << 26));
}

InputEvent::Identifier
InputEvent::GamepadButton::encodeIdentifier(Environment environment) const
{
    return encodeIdentifier(environment, binding, action);
}

InputEvent::Identifier
InputEvent::GamepadAxis::encodeIdentifier(Environment environment,
                                          GamepadStickAxis axis)
{
    return Identifier((static_cast<uint32_t>(environment) & 0x3f)
                      | ((static_cast<uint32_t>(Type::GamepadAxis) & 0x1f) << 6)
                      | (static_cast<uint32_t>(axis) << 11));
}

InputEvent::Identifier
InputEvent::GamepadAxis::encodeIdentifier(Environment environment) const
{
    return encodeIdentifier(environment, axis);
}

UserInput::UserInput() {}

UserInput::~UserInput() {}

InputEvent::Identifier
UserInput::addEvent(const InputEvent::Environment& environment,
                    const string& name,
                    const std::string& description,
                    const InputEvent::Event& event,
                    const InputEvent::Identifier& master)
{
    InputEvent::Identifier identifier;
    std::visit([&identifier, environment](const auto& event)
               { identifier = event.encodeIdentifier(environment); },
               event);
    const auto [it, added] = events.emplace(
        std::piecewise_construct,
        std::forward_as_tuple(identifier),
        std::forward_as_tuple(identifier, master, name, description, event));
    if (!added)
    {
        LG_W(
            "Input \"{}\" ignored, its key or button is already used by "
            "\"{}\"",
            name,
            it->second.name);
        return identifier;
    }
    LG_D("Added event: {}:{}", identifier, name);
    return identifier;
}

void UserInput::addEvents(std::initializer_list<InputEvent::Environment> environments,
                          const string& name,
                          const std::string& description,
                          const InputEvent::Event& event,
                          const InputEvent::Identifier& master)
{
    for (const auto& environment : environments)
    {
        addEvent(environment, name, description, event, master);
    }
}

void UserInput::addAction(
    std::initializer_list<InputEvent::Environment> environments,
    const InputAction& action)
{
    InputAction configured = action;
    if (buttonConfig)
    {
        std::optional<GamepadBinding> button;
        std::erase_if(configured.bindings,
                      [&button](const InputAction::Binding& binding)
                      {
                          const auto* pad =
                              std::get_if<GamepadBinding>(&binding);
                          if (pad && !button)
                          {
                              button = *pad;
                          }
                          return pad != nullptr;
                      });
        button = buttonConfig(action.id, button);
        if (button)
        {
            configured.bindings.push_back(*button);
        }
    }
    for (const auto& environment : environments)
    {
        auto state = std::make_shared<ActionState>(ActionState{
            .environment = environment, .onRelease = action.onRelease});
        actions.push_back(state);
        for (size_t i = 0; i < configured.bindings.size(); ++i)
        {
            addBinding(state, configured, i);
        }
    }
}

void UserInput::addBinding(const std::shared_ptr<ActionState>& state,
                           const InputAction& action,
                           size_t idx)
{
    const uint32_t bit = 1u << idx;
    const auto onPress =
        [state, bit, clb = action.onPress](const InputEvent::EventData&)
    {
        const bool first = state->pressed == 0;
        state->pressed |= bit;
        if (first && clb)
        {
            clb();
        }
        return true;
    };
    const auto onRelease = [state, bit](const InputEvent::EventData&)
    {
        if ((state->pressed & bit) == 0)
        {
            return false;  // was pressed in another environment
        }
        state->pressed &= ~bit;
        if (state->pressed == 0 && state->onRelease)
        {
            state->onRelease();
        }
        return true;
    };
    const auto makeEvent = [&](uint8_t act, InputEvent::EventCallback clb)
    {
        if (const auto* key =
                std::get_if<InputAction::KeyBinding>(&action.bindings[idx]))
        {
            return InputEvent::Event(
                InputEvent::Key{.key = key->key,
                                .modifiers = key->modifiers,
                                .action = act,
                                .callback = std::move(clb)});
        }
        return InputEvent::Event(InputEvent::GamepadButton{
            .binding = std::get<GamepadBinding>(action.bindings[idx]),
            .action = act,
            .callback = std::move(clb)});
    };
    const auto masterId = addEvent(state->environment,
                                   action.name,
                                   action.description,
                                   makeEvent(GLFW_PRESS, onPress));
    addEvent(state->environment,
             "Stop: " + action.name,
             "Stop: " + action.description,
             makeEvent(GLFW_RELEASE, onRelease),
             masterId);
}

void UserInput::releaseAll(InputEvent::Environment environment)
{
    for (const auto& state : actions)
    {
        if (state->environment == environment && state->pressed != 0)
        {
            state->pressed = 0;
            if (state->onRelease)
            {
                state->onRelease();
            }
        }
    }
    for (int i = 0; i < int(GamepadStickAxis::Count); ++i)
    {
        processEvent(InputEvent::GamepadAxis::encodeIdentifier(
                         environment, static_cast<GamepadStickAxis>(i)),
                     InputEvent::GamepadAxisData{.value = 0.0f});
    }
}

bool UserInput::processEvent(const InputEvent::Identifier& identifier,
                             const InputEvent::EventData& eventData)
{
    auto it = events.find(identifier);
    if (it == events.end())
    {
        return false;
    }
    return std::visit([&eventData, &it](const auto& event)
                      { return event.callback(eventData); },
                      it->second.event);
}

}  // namespace ui
