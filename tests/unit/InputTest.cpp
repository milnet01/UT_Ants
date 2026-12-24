// UTA-0018: uinput, devices to one action set. Keys, buttons and sticks are
// hand-made state, as the client would read it from SDL. UTA-0167's gamepad
// tests moved here from ClientFlyCameraTest.cpp with the code they test.
//
// NO TEST NAME CONTAINS A COMMA -- BakeCliTest.cpp says why.

#include "uinput/Input.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

using Catch::Matchers::WithinAbs;
using uta::uinput::Action;
using uta::uinput::Frame;
using uta::uinput::Input;
using uta::uinput::Key;
using uta::uinput::MouseButton;
using uta::uinput::PadButton;
using uta::uinput::PadState;

namespace {

constexpr float DEAD_ZONE = uta::uinput::Settings{}.stickDeadZone;

/// A keyboard with `held` down.
std::array<bool, 512> keyboard(std::initializer_list<Key> held) {
    std::array<bool, 512> keys{};
    for (const Key key : held) keys[static_cast<std::size_t>(key)] = true;
    return keys;
}

/// One frame of `pad` alone, held for `seconds`.
Frame padFrame(const PadState& pad, double seconds = 1, const uta::uinput::Settings& settings = {}) {
    Input input(uta::uinput::defaultBindings(), settings);
    const std::vector<PadState> pads{pad};
    return input.frame({}, pads, seconds);
}

PadState holding(PadButton button) {
    PadState pad;
    pad.held.set(static_cast<std::size_t>(button));
    return pad;
}

} // namespace

TEST_CASE("UTA-0018: a key and a pad button ask for the same action", "[uinput]") {
    Input input;
    const auto keys = keyboard({Key::Space});
    CHECK(input.frame(keys, {}, 1).up == 1);
    const std::vector<PadState> cross{holding(PadButton::South)};
    CHECK(input.frame({}, cross, 1).up == 1);

    input.keyDown(Key::F, false);
    CHECK(input.frame({}, {}, 1).wasPressed(Action::Flashlight));
    input.padButtonDown(PadButton::North);
    CHECK(input.frame({}, {}, 1).wasPressed(Action::Flashlight));
}

TEST_CASE("UTA-0018: a press lasts one frame and a repeat presses only what sweeps", "[uinput]") {
    Input input;
    input.keyDown(Key::G, false);
    CHECK(input.frame({}, {}, 1).wasPressed(Action::ToggleWalking));
    CHECK_FALSE(input.frame({}, {}, 1).wasPressed(Action::ToggleWalking));

    input.keyDown(Key::G, true); // held down: toggling again would flicker
    CHECK_FALSE(input.frame({}, {}, 1).wasPressed(Action::ToggleWalking));
    input.keyDown(Key::RightBracket, true); // held down: the field of view sweeps
    CHECK(input.frame({}, {}, 1).wasPressed(Action::FovWider));

    // A held action is never a press, however it arrives.
    input.keyDown(Key::W, false);
    CHECK(input.frame({}, {}, 1).pressed.none());
}

TEST_CASE("UTA-0018: two keys for one action count once and the axes stay within one", "[uinput]") {
    Input input;
    const auto bothCtrls = keyboard({Key::LeftCtrl, Key::RightCtrl});
    CHECK(input.frame(bothCtrls, {}, 1).up == -1);

    PadState pushed;
    pushed.leftY = -1; // forward on the stick too
    const std::vector<PadState> pads{pushed};
    CHECK(input.frame(keyboard({Key::W}), pads, 1).forward == 1);

    CHECK(input.frame(keyboard({Key::W, Key::S}), {}, 1).forward == 0);
}

TEST_CASE("UTA-0018: the mouse and the right stick each turn by their own sensitivity", "[uinput]") {
    Input input(uta::uinput::defaultBindings(), {.mouseSensitivity = 2, .stickLookSensitivity = 0.5});
    input.mouseMoved(10, -5); // right, and up: SDL's y grows downward
    const Frame mouse = input.frame({}, {}, 1);
    CHECK(mouse.lookRight == 10 * uta::uinput::MOUSE_UNITS_PER_PIXEL * 2);
    CHECK(mouse.lookUp == 5 * uta::uinput::MOUSE_UNITS_PER_PIXEL * 2);

    PadState right;
    right.rightX = 1;
    const Frame stick = padFrame(right, 0.25, input.settings());
    CHECK_THAT(stick.lookRight, WithinAbs(uta::uinput::STICK_LOOK_RATE * 0.5 * 0.25, 1e-6));
}

TEST_CASE("UTA-0167: a stick resting inside the dead zone moves nothing", "[uinput]") {
    const float inside = DEAD_ZONE * 0.9f;
    const Frame frame = padFrame(PadState{.leftX = inside, .rightY = -inside, .rightTrigger = inside});
    CHECK(frame.forward == 0);
    CHECK(frame.right == 0);
    CHECK(frame.up == 0);
    CHECK(frame.lookRight == 0);
    CHECK(frame.lookUp == 0);
}

TEST_CASE("UTA-0167: the left stick moves as W A S and D do", "[uinput]") {
    const Frame forward = padFrame(PadState{.leftY = -1}); // pushed away from the player
    CHECK_THAT(forward.forward, WithinAbs(1, 1e-6));
    CHECK_THAT(forward.right, WithinAbs(0, 1e-6));
    CHECK_THAT(padFrame(PadState{.leftX = 1}).right, WithinAbs(1, 1e-6));

    // Past the dead zone the move grows from nothing rather than jumping.
    CHECK_THAT(padFrame(PadState{.leftY = (1 + DEAD_ZONE) / 2}).forward, WithinAbs(-0.5, 1e-6));

    // A diagonal pushed into the stick's square corner is no longer than straight.
    const Frame corner = padFrame(PadState{.leftX = 1, .leftY = -1});
    CHECK_THAT(std::hypot(corner.forward, corner.right), WithinAbs(1, 1e-6));
}

TEST_CASE("UTA-0167: the right stick turns at STICK_LOOK_RATE and slower with its square", "[uinput]") {
    const Frame turn = padFrame(PadState{.rightX = 1}, 0.25);
    CHECK_THAT(turn.lookRight, WithinAbs(uta::uinput::STICK_LOOK_RATE * 0.25, 1e-6));
    const Frame tip = padFrame(PadState{.rightY = -1}, 0.25); // pushed away: the view tips up
    CHECK_THAT(tip.lookUp, WithinAbs(uta::uinput::STICK_LOOK_RATE * 0.25, 1e-6));

    // Halfway past the dead zone: a quarter of the rate, four times as long.
    const Frame half = padFrame(PadState{.rightX = (1 + DEAD_ZONE) / 2}, 1);
    CHECK_THAT(half.lookRight, WithinAbs(turn.lookRight, 1e-3)); // the float half-push rounds
}

TEST_CASE("UTA-0167: the triggers and the left shoulder are Up and Down and the stick press walks", "[uinput]") {
    CHECK_THAT(padFrame(PadState{.rightTrigger = 1}).up, WithinAbs(1, 1e-6));
    CHECK_THAT(padFrame(PadState{.leftTrigger = 1, .rightTrigger = 1}).up, WithinAbs(0, 1e-6));
    // The right shoulder holds the weapon wheel instead (UTA-0020 INV-9).
    CHECK(padFrame(holding(PadButton::LeftShoulder)).up == -1);
    CHECK(padFrame(holding(PadButton::LeftStick)).walk);

    // A pad at rest leaves the keyboard's input as it was.
    Input input;
    const std::vector<PadState> rest{PadState{}};
    const Frame keys = input.frame(keyboard({Key::W, Key::LeftCtrl, Key::LeftShift}), rest, 1);
    CHECK(keys.forward == 1);
    CHECK(keys.up == -1);
    CHECK(keys.walk);
}

TEST_CASE("UTA-0019 SS 4.8: the mouse buttons fire while held and the wheel steps the weapon", "[uinput]") {
    Input input;
    CHECK_FALSE(input.frame({}, {}, 1).fire);
    input.mouseButton(uta::uinput::MouseButton::Left, true);
    Frame held = input.frame({}, {}, 1);
    CHECK(held.fire);
    CHECK_FALSE(held.altFire);
    CHECK(input.frame({}, {}, 1).fire); // still down: no event, still held
    input.mouseButton(uta::uinput::MouseButton::Right, true);
    input.mouseButton(uta::uinput::MouseButton::Left, false);
    held = input.frame({}, {}, 1);
    CHECK_FALSE(held.fire);
    CHECK(held.altFire);

    input.mouseWheel(1);
    Frame wheel = input.frame({}, {}, 1);
    CHECK(wheel.wasPressed(Action::NextWeapon));
    CHECK_FALSE(wheel.wasPressed(Action::PrevWeapon));
    input.mouseWheel(-1);
    wheel = input.frame({}, {}, 1);
    CHECK(wheel.wasPressed(Action::PrevWeapon));
    CHECK_FALSE(wheel.wasPressed(Action::NextWeapon));
    CHECK_FALSE(input.frame({}, {}, 1).wasPressed(Action::PrevWeapon));
}

TEST_CASE("UTA-0716: a released mouse no longer fires", "[uinput]") {
    uta::uinput::Input input;
    input.mouseButton(uta::uinput::MouseButton::Left, true);
    CHECK(input.frame({}, {}, 1).fire);
    input.releaseMouse();
    CHECK_FALSE(input.frame({}, {}, 1).fire);
}

TEST_CASE("UTA-0019 SS 4.8: a number key picks its weapon once a press and T drops a dummy", "[uinput]") {
    Input input;
    input.keyDown(Key::N1, false);
    input.keyDown(Key::N0, false);
    input.keyDown(Key::N5, true); // auto-repeat: not a press
    input.keyDown(Key::T, false);
    input.keyDown(Key::Y, false);
    const Frame frame = input.frame({}, {}, 1);
    CHECK(frame.wasPressed(Action::Weapon1));
    CHECK(frame.wasPressed(Action::Weapon0));
    CHECK_FALSE(frame.wasPressed(Action::Weapon5));
    CHECK(frame.wasPressed(Action::DropDummy));
    CHECK(frame.wasPressed(Action::SecondGun)); // UTA-0468
    CHECK_FALSE(input.frame({}, {}, 1).wasPressed(Action::Weapon1));
}

TEST_CASE("UTA-0019 SS 4.8: the triggers rise and sink or fire by the setting", "[uinput]") {
    PadState pad;
    pad.rightTrigger = 1;
    const Frame flying = padFrame(pad);
    CHECK(flying.up == 1);
    CHECK_FALSE(flying.fire);

    uta::uinput::Settings settings;
    settings.triggersFire = true;
    const Frame walking = padFrame(pad, 1, settings);
    CHECK(walking.up == 0);
    CHECK(walking.fire);
    CHECK_FALSE(walking.altFire);
    pad.rightTrigger = DEAD_ZONE / 2; // resting inside the dead zone
    pad.leftTrigger = 1;
    const Frame alt = padFrame(pad, 1, settings);
    CHECK_FALSE(alt.fire);
    CHECK(alt.altFire);
}

TEST_CASE("UTA-0020 INV-9: Q and the right shoulder hold the wheel and the shoulder no longer jumps", "[uinput]") {
    Input input;
    const auto q = keyboard({Key::Q});
    CHECK(input.frame(q, {}, 1).wheel);
    const Frame shoulder = padFrame(holding(PadButton::RightShoulder));
    CHECK(shoulder.wheel);
    CHECK(shoulder.up == 0); // every open would jump
    // The right shoulder asks for the wheel and nothing else.
    for (const auto& [button, action] : uta::uinput::defaultBindings().padButtons)
        if (button == PadButton::RightShoulder) CHECK(action == Action::Wheel);
    CHECK(padFrame(holding(PadButton::South)).up == 1);
    const auto space = keyboard({Key::Space});
    CHECK(input.frame(space, {}, 1).up == 1);
    CHECK_FALSE(input.frame(space, {}, 1).wheel);
}

TEST_CASE("UTA-0020 INV-9: the right stick points past its dead zone inside the unit circle at any frame time",
          "[uinput]") {
    // Full over to the right and down: the direction, at length one.
    const Frame corner = padFrame(PadState{.rightX = 1, .rightY = 1}, 1.0 / 60);
    CHECK_THAT(std::hypot(corner.pointRight, corner.pointDown), WithinAbs(1, 1e-6));
    CHECK_THAT(corner.pointRight, WithinAbs(corner.pointDown, 1e-9));
    // Halfway past the dead zone, straight up, at half length; the same held a second.
    const PadState half{.rightY = -(1 + DEAD_ZONE) / 2};
    const Frame quick = padFrame(half, 1.0 / 144);
    CHECK_THAT(quick.pointDown, WithinAbs(-0.5, 1e-6));
    CHECK(quick.pointRight == 0);
    CHECK(padFrame(half, 1).pointDown == quick.pointDown);
    // Inside the dead zone it points nowhere.
    const Frame rest = padFrame(PadState{.rightX = DEAD_ZONE / 2});
    CHECK(rest.pointRight == 0);
    CHECK(rest.pointDown == 0);
    // With two pads, the one pushed furthest, whichever comes first.
    Input input;
    const std::vector<PadState> lastFurthest{PadState{.rightX = 0.6f}, PadState{.rightX = -1}};
    CHECK_THAT(input.frame({}, lastFurthest, 1).pointRight, WithinAbs(-1, 1e-6));
    const std::vector<PadState> firstFurthest{PadState{.rightX = -1}, PadState{.rightX = 0.6f}};
    CHECK_THAT(input.frame({}, firstFurthest, 1).pointRight, WithinAbs(-1, 1e-6));
}

TEST_CASE("UTA-0564: a dead zone of one or more still gives a finite full push", "[uinput]") {
    // At a zone of 1 the rescale divided 0 by 0, and NaN reached the frame.
    const uta::uinput::Settings whole{.stickDeadZone = 1, .triggerDeadZone = 1};
    const Frame full = padFrame(PadState{.leftX = 1, .rightX = 1, .rightTrigger = 1}, 1, whole);
    CHECK_THAT(full.right, WithinAbs(1, 1e-6));
    CHECK_THAT(full.up, WithinAbs(1, 1e-6));
    CHECK_THAT(full.lookRight, WithinAbs(uta::uinput::STICK_LOOK_RATE, 1e-3));
    CHECK_THAT(full.pointRight, WithinAbs(1, 1e-6));

    // Past 1 the sign flipped, so a stick barely pushed moved in full.
    const uta::uinput::Settings beyond{.stickDeadZone = 1.5f, .triggerDeadZone = 1.5f};
    const Frame slight = padFrame(PadState{.leftX = 0.5f, .leftTrigger = 0.5f, .rightTrigger = 1}, 1, beyond);
    CHECK(slight.right == 0);
    CHECK_THAT(slight.up, WithinAbs(1, 1e-6)); // the half-pulled trigger still inside its zone
}

TEST_CASE("UTA-0564: a dead zone below zero reads as none", "[uinput]") {
    const uta::uinput::Settings negative{.stickDeadZone = -0.5f, .triggerDeadZone = -0.5f};
    const Frame half = padFrame(PadState{.leftX = 0.5f, .rightTrigger = 0.5f}, 1, negative);
    CHECK_THAT(half.right, WithinAbs(0.5, 1e-6));
    CHECK_THAT(half.up, WithinAbs(0.5, 1e-6));
}

TEST_CASE("UTA-0696: a press let go before the next frame is still held for that frame", "[uinput]") {
    Input input;
    input.mouseButton(MouseButton::Left, true);
    input.mouseButton(MouseButton::Left, false);
    input.keyDown(Key::Space, false); // no key reads as held by the frame
    const Frame tapped = input.frame({}, {}, 1.0 / 60);
    CHECK(tapped.fire);
    CHECK(tapped.up == 1);
    const Frame after = input.frame({}, {}, 1.0 / 60);
    CHECK_FALSE(after.fire);
    CHECK(after.up == 0);
    // A held key's auto-repeat is no press.
    input.keyDown(Key::Space, true);
    CHECK(input.frame({}, {}, 1.0 / 60).up == 0);
}
