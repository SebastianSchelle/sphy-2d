#include <control-def.hpp>
#include <crosshair.hpp>
#include <gamepad.hpp>
#include <gtest/gtest.h>
#include <right-stick.hpp>
#include <task.hpp>

using Env = ui::InputEvent::Environment;
using Tpc = def::ThirdPersonControl;

namespace
{

struct GamepadTest : testing::Test
{
    GamepadTest()
    {
        gamepad.setConfig({.leftStick = {.deadband = 0.2f, .curve = 1.0f},
                           .triggerThreshold = 0.5f});
        state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = -1.0f;
        state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = -1.0f;
    }

    void addFire(ui::UserInput& in, int& presses, int& releases)
    {
        in.addAction(
            {Env::ThirdPerson},
            {.id = "fire",
             .name = "Fire",
             .description = "",
             .bindings = {ui::InputAction::KeyBinding{.key = GLFW_KEY_SPACE},
                          ui::GamepadInput::A},
             .onPress = [&presses]() { ++presses; },
             .onRelease = [&releases]() { ++releases; }});
    }

    void process()
    {
        gamepad.process(state, input, Env::ThirdPerson);
    }

    ui::UserInput input;
    ui::Gamepad gamepad;
    GLFWgamepadstate state{};
};

}  // namespace

TEST_F(GamepadTest, ButtonCallsActionOnce)
{
    int presses = 0;
    int releases = 0;
    addFire(input, presses, releases);
    state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
    process();
    process();
    EXPECT_EQ(presses, 1);
    EXPECT_EQ(releases, 0);
    state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_RELEASE;
    process();
    EXPECT_EQ(releases, 1);
}

TEST_F(GamepadTest, ConfiguredButtonReplacesTheDefault)
{
    int presses = 0;
    int releases = 0;
    input.setButtonConfig(
        [](const std::string& id, std::optional<ui::GamepadBinding>)
        {
            EXPECT_EQ(id, "fire");
            return ui::GamepadBinding::parse("right-trigger");
        });
    addFire(input, presses, releases);
    state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
    process();
    EXPECT_EQ(presses, 0);
    state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = 0.3f;
    process();
    EXPECT_EQ(presses, 1);
}

TEST_F(GamepadTest, BumperIsModifierForOtherButtons)
{
    int plain = 0;
    int combined = 0;
    int released = 0;
    input.addAction({Env::ThirdPerson},
                    {.id = "plain",
                     .bindings = {ui::GamepadInput::A},
                     .onPress = [&]() { ++plain; }});
    input.addAction({Env::ThirdPerson},
                    {.id = "combined",
                     .bindings = {ui::GamepadBinding(
                         ui::GamepadInput::A, ui::GamepadBinding::LEFT_BUMPER)},
                     .onPress = [&]() { ++combined; },
                     .onRelease = [&]() { ++released; }});
    state.buttons[GLFW_GAMEPAD_BUTTON_LEFT_BUMPER] = GLFW_PRESS;
    state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
    process();
    EXPECT_EQ(combined, 1);
    EXPECT_EQ(plain, 0);
    // The bumper is released first
    state.buttons[GLFW_GAMEPAD_BUTTON_LEFT_BUMPER] = GLFW_RELEASE;
    process();
    EXPECT_EQ(released, 0);
    state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_RELEASE;
    process();
    EXPECT_EQ(released, 1);
    // Without an own action for the modifier, the button works as usual
    state.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER] = GLFW_PRESS;
    state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
    process();
    EXPECT_EQ(plain, 1);
    EXPECT_EQ(combined, 1);
}

TEST(Gamepad, ParsesBindingWithModifier)
{
    using ui::GamepadBinding;
    using ui::GamepadInput;
    EXPECT_EQ(GamepadBinding::parse("a"), GamepadBinding(GamepadInput::A));
    EXPECT_EQ(GamepadBinding::parse("left-bumper"),
              GamepadBinding(GamepadInput::LeftBumper));
    EXPECT_EQ(GamepadBinding::parse("left-bumper+right-bumper+y"),
              GamepadBinding(GamepadInput::Y, GamepadBinding::ALL));
    EXPECT_FALSE(GamepadBinding::parse("x+y"));
    EXPECT_FALSE(GamepadBinding::parse("left-bumper+"));
}

TEST_F(GamepadTest, LeavingTheViewReleasesPressedActions)
{
    int presses = 0;
    int releases = 0;
    addFire(input, presses, releases);
    state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
    process();
    input.releaseAll(Env::ThirdPerson);
    EXPECT_EQ(releases, 1);
}

TEST(Gamepad, StickHasDeadbandAndFullRange)
{
    constexpr ui::Gamepad::StickConfig kStick{.deadband = 0.2f};
    EXPECT_EQ(ui::Gamepad::filterStick({0.1f, 0.1f}, kStick), vec2(0.0f, 0.0f));
    const vec2 full = ui::Gamepad::filterStick({1.0f, 0.0f}, kStick);
    EXPECT_NEAR(full.x, 1.0f, 1e-5);
    const vec2 corner = ui::Gamepad::filterStick({1.0f, 1.0f}, kStick);
    EXPECT_LE(glm::length(corner), 1.0f + 1e-5f);
}

TEST(Gamepad, StickIsPreciseAndKeepsTheOtherAxisStill)
{
    constexpr ui::Gamepad::StickConfig cfg{
        .deadband = 0.15f, .axisDeadband = 0.1f, .curve = 1.8f};
    // No jump at the border of the deadband, little effect of small movements
    EXPECT_LT(ui::Gamepad::filterStick({0.25f, 0.0f}, cfg).x, 0.01f);
    EXPECT_LT(ui::Gamepad::filterStick({0.5f, 0.0f}, cfg).x, 0.2f);
    // Forward, but not exactly
    const vec2 forward = ui::Gamepad::filterStick({0.08f, 1.0f}, cfg);
    EXPECT_EQ(forward.x, 0.0f);
    EXPECT_NEAR(forward.y, 1.0f, 0.01f);
    EXPECT_LT(ui::Gamepad::filterStick({-0.8f, 0.0f}, cfg).x, 0.0f);
}

TEST(RightStick, ZoomsOnlyWhileTheButtonIsHeld)
{
    ui::RightStick stick;
    stick.setY(0.5f);
    EXPECT_EQ(stick.getAim(), vec2(0.0f, 0.5f));
    EXPECT_EQ(stick.getZoom(), 0.0f);
    stick.setZoomMode(true);
    EXPECT_EQ(stick.getAim(), vec2(0.0f, 0.0f));
    EXPECT_EQ(stick.getZoom(), 0.5f);
    // The crosshair stays still until the stick is centered
    stick.setZoomMode(false);
    stick.setY(0.4f);
    EXPECT_EQ(stick.getAim(), vec2(0.0f, 0.0f));
    EXPECT_EQ(stick.getZoom(), 0.0f);
    stick.setY(0.0f);
    stick.setX(1.0f);
    EXPECT_EQ(stick.getAim(), vec2(1.0f, 0.0f));
}

TEST_F(GamepadTest, IsUsedOutsideOfTheDeadband)
{
    process();
    EXPECT_FALSE(gamepad.isUsed());
    state.axes[GLFW_GAMEPAD_AXIS_RIGHT_X] = 0.05f;
    process();
    EXPECT_FALSE(gamepad.isUsed());
    state.axes[GLFW_GAMEPAD_AXIS_RIGHT_X] = 0.9f;
    process();
    EXPECT_TRUE(gamepad.isUsed());
}

TEST_F(GamepadTest, StickWithConstantOffsetIsNotUsed)
{
    state.axes[GLFW_GAMEPAD_AXIS_LEFT_X] = 0.31f;
    state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = 0.49f;
    process();
    EXPECT_TRUE(gamepad.isUsed());
    process();
    EXPECT_FALSE(gamepad.isUsed());
    // Noise
    state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = 0.52f;
    process();
    EXPECT_FALSE(gamepad.isUsed());
    state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = -0.8f;
    process();
    EXPECT_TRUE(gamepad.isUsed());
}

struct CrosshairTest : testing::Test
{
    using Target = ui::Crosshair::Target;

    void move(const vec2& stick, int frames)
    {
        for (int i = 0; i < frames; ++i)
        {
            crosshair.update(ship,
                             {0.0f, 1.0f},
                             stick,
                             {.center = ship, .half = {160.0f, 100.0f}},
                             targets,
                             0.01f);
        }
    }
    static Target createTarget(uint32_t id, double x, double y, bool preferred)
    {
        return {.id = {id, 1},
                .pos = {1000.0 + x, y},
                .vel = {0.0f, 0.0f},
                .radius = 5.0f,
                .preferred = preferred};
    }

    ui::Crosshair crosshair;  // speed: 1.2 m per frame
    glm::dvec2 ship{1000.0, 0.0};
    std::vector<Target> targets;
};

TEST_F(CrosshairTest, MovesRelativeToTheShipInsideTheView)
{
    move({0.0f, 0.0f}, 1);
    EXPECT_NEAR(crosshair.getPos().y, 45.0, 1e-3);
    ship.x += 50.0;
    move({1.0f, 0.0f}, 10);
    EXPECT_NEAR(crosshair.getPos().x, ship.x + 12.0, 1e-3);
    move({1.0f, 0.0f}, 1000);
    EXPECT_LT(crosshair.getPos().x, ship.x + 160.0);
}

TEST_F(CrosshairTest, SnapsFollowsAndReleases)
{
    targets = {createTarget(1, 60.0, 45.0, true)};
    move({1.0f, 0.0f}, 20);
    EXPECT_FALSE(crosshair.getTarget());
    move({1.0f, 0.0f}, 25);
    ASSERT_TRUE(crosshair.getTarget());
    EXPECT_EQ(crosshair.getPos(), targets[0].pos);
    // The target moves
    targets[0].pos.y += 20.0;
    move({0.0f, 0.0f}, 100);
    EXPECT_EQ(crosshair.getPos(), targets[0].pos);
    // Away from it
    move({1.0f, 0.0f}, 30);
    EXPECT_FALSE(crosshair.getTarget());
    EXPECT_GT(crosshair.getPos().x, targets[0].pos.x + 20.0);
    // The target disappears
    move({-1.0f, 0.0f}, 20);
    ASSERT_TRUE(crosshair.getTarget());
    const auto last = crosshair.getPos();
    targets.clear();
    move({0.0f, 0.0f}, 10);
    EXPECT_FALSE(crosshair.getTarget());
    EXPECT_NEAR(crosshair.getPos().x, last.x, 1e-3);
}

TEST_F(CrosshairTest, PrefersShipsAndCanBeDisabled)
{
    targets = {createTarget(1, 8.0, 45.0, true),
               createTarget(2, 0.0, 45.0, false)};
    move({0.0f, 0.0f}, 1);
    ASSERT_TRUE(crosshair.getTarget());
    EXPECT_EQ(crosshair.getTarget()->id, targets[0].id);
    crosshair.setConfig({.autoAim = false});
    move({0.0f, 0.0f}, 1);
    EXPECT_FALSE(crosshair.getTarget());
}

TEST_F(CrosshairTest, LeadHitsMovingTarget)
{
    auto target = createTarget(1, 0.0, 300.0, true);
    target.vel = {30.0f, 10.0f};
    const vec2 shipVel(5.0f, 0.0f);
    const auto aim = ui::Crosshair::calcLead(ship, shipVel, target, 200.0f);
    const double time = glm::length(aim - ship) / 200.0;
    const auto projectile = aim + glm::dvec2(shipVel) * time;
    const auto hit = target.pos + glm::dvec2(target.vel) * time;
    EXPECT_LT(glm::length(projectile - hit), 0.5);
}

TEST(Gamepad, MappingForUnknownControllers)
{
    const auto create = ui::Gamepad::createMapping;
    // Turtle Beach Recon: 11 buttons and the hat
    const auto mapping = create("guid", "Name, with comma", 6, 15, 1);
    EXPECT_TRUE(mapping.starts_with("guid,Name  with comma,a:b0,"));
    // Gaming mouse
    EXPECT_TRUE(create("guid", "Mouse", 1, 75, 0).empty());
    EXPECT_TRUE(create("guid", "Mouse", 1, 0, 0).empty());
}

TEST(Gamepad, UnknownButtonName)
{
    EXPECT_FALSE(ui::parseGamepadInput("nothing"));
    EXPECT_EQ(ui::parseGamepadInput("dpad-up"), ui::GamepadInput::DpadUp);
}

TEST(DriveStick, TurnsOrStrafes)
{
    Tpc ctrl;
    Tpc key;
    def::DriveStick stick(ctrl);
    stick.setMaxTurnRate(2.0f);
    key.rotateCW();
    stick.setX(0.5f);
    // Same direction, but a constant speed
    EXPECT_GT(key.torque, 0.0f);
    EXPECT_EQ(ctrl.turnRate, 1.0f);
    EXPECT_TRUE(ctrl.flags & Tpc::FLG_TURN_RATE);
    EXPECT_EQ(ctrl.thrust.x, 0.0f);

    // Strafe mode while the stick is held
    key.strafeRight();
    stick.setStrafe(true);
    EXPECT_EQ(ctrl.turnRate, 0.0f);
    EXPECT_EQ(ctrl.thrust.x, 0.5f * key.thrust.x);
    stick.setStrafe(false);
    EXPECT_EQ(ctrl.turnRate, 1.0f);
    EXPECT_EQ(ctrl.thrust.x, 0.0f);

    // The keys still use the torque
    ctrl.rotateCW();
    EXPECT_FALSE(ctrl.flags & Tpc::FLG_TURN_RATE);
}

TEST(DriveStick, ReleasedByTheServer)
{
    Tpc ctrl;
    def::DriveStick stick(ctrl);
    stick.setY(1.0f);
    stick.setX(0.5f);
    ctrl.fire();
    ctrl.ptrPos = vec2(3.0f, 4.0f);
    ctrl.release(1);
    EXPECT_EQ(ctrl.flags, 0u);
    EXPECT_EQ(ctrl.thrust, vec2(0.0f, 0.0f));
    EXPECT_EQ(ctrl.ptrPos, vec2(3.0f, 4.0f));
    // Still held
    stick.setY(0.9f);
    stick.setX(0.4f);
    stick.setX(0.0f);
    EXPECT_EQ(ctrl.flags, 0u);
    stick.setY(0.0f);
    EXPECT_EQ(ctrl.flags, 0u);
    // Used again
    stick.setY(0.5f);
    EXPECT_TRUE(ctrl.flags & Tpc::FLG_DRIVE_MANUAL);
    EXPECT_EQ(ctrl.thrust.y, 0.5f);
}

TEST(DriveStick, CenteredStickWorksAtOnceAfterRelease)
{
    Tpc ctrl;
    def::DriveStick stick(ctrl);
    stick.setY(1.0f);
    stick.setY(0.0f);
    ctrl.release(1);
    stick.setY(0.7f);
    EXPECT_TRUE(ctrl.flags & Tpc::FLG_DRIVE_MANUAL);
    EXPECT_EQ(ctrl.thrust.y, 0.7f);
}

TEST(DriveStick, CenteredStickDoesNotTakeControl)
{
    Tpc ctrl;
    def::DriveStick stick(ctrl);
    const auto flags = ctrl.flags;
    stick.setX(0.0f);
    stick.setY(0.0f);
    EXPECT_EQ(ctrl.flags, flags);
}

TEST(TaskWatchdog, TimeoutOnlyWithoutProgress)
{
    ai::TaskWatchdog dog;
    EXPECT_TRUE(dog.update({.value = -100.0f}, 0, 10));
    EXPECT_TRUE(dog.update({.value = -50.0f}, 9, 10));
    EXPECT_TRUE(dog.update({.value = -49.9f}, 19, 10));
    EXPECT_FALSE(dog.update({.value = -49.9f}, 20, 10));
    // The next waypoint is further away, this is progress too
    EXPECT_TRUE(dog.update({.step = 1, .value = -500.0f}, 21, 10));
    dog.reset();
    EXPECT_TRUE(dog.update({.step = 1, .value = -500.0f}, 99, 10));
}
