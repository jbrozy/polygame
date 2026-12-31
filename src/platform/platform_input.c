#include "platform_input.h"

#include <math.h>
#include <raylib.h>

#define GAMEPAD_ID 0
#define GAMEPAD_DEADZONE 0.2f
/* Held turning (keys, right stick) in binary angle units per second. Scaled by
 * frame time so the turn rate is the same at any frame rate. */
#define HELD_TURN_SPEED 30000.0f

static i8 quantize_axis(float v)
{
    if (fabsf(v) < GAMEPAD_DEADZONE) return 0;
    if (v > 1.0f) v = 1.0f;
    if (v < -1.0f) v = -1.0f;
    return (i8)lroundf(v * SIM_INPUT_AXIS_MAX);
}

FrameInput platform_gather_input(const InputSettings *settings)
{
    FrameInput in = { 0 };

    int kx = (IsKeyDown(KEY_D) ? 1 : 0) - (IsKeyDown(KEY_A) ? 1 : 0);
    int kz = (IsKeyDown(KEY_W) ? 1 : 0) - (IsKeyDown(KEY_S) ? 1 : 0);
    in.move_x = (i8)(kx * SIM_INPUT_AXIS_MAX);
    in.move_z = (i8)(kz * SIM_INPUT_AXIS_MAX);

    if (IsKeyDown(KEY_SPACE)) in.buttons |= BUTTON_JUMP;
    /* Hold Shift to sprint (fast walk); double-tap Shift within 0.30 s to dash. */
    static double last_shift_tap = -10.0;
    bool shift_pressed = IsKeyPressed(KEY_LEFT_SHIFT) || IsKeyPressed(KEY_RIGHT_SHIFT);
    bool shift_down    = IsKeyDown(KEY_LEFT_SHIFT)    || IsKeyDown(KEY_RIGHT_SHIFT);
    if (shift_down) in.buttons |= BUTTON_SPRINT;
    if (shift_pressed) {
        double now = GetTime();
        if (now - last_shift_tap <= 0.30) {
            in.buttons |= BUTTON_DASH;
            last_shift_tap = -10.0;
        } else {
            last_shift_tap = now;
        }
    }
    /* With the mouse released, clicks belong to the menus, not to spells. */
    if (settings->mouse_captured && IsMouseButtonDown(MOUSE_BUTTON_LEFT))  in.buttons |= BUTTON_PRIMARY;
    if (settings->mouse_captured && IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) in.buttons |= BUTTON_SECONDARY;
    if (IsKeyDown(KEY_F))                      in.buttons |= BUTTON_INTERACT;
    if (IsKeyDown(KEY_ONE))                    in.buttons |= BUTTON_SPELL_3;
    if (IsKeyDown(KEY_TWO))                    in.buttons |= BUTTON_SPELL_4;
    if (IsKeyDown(KEY_THREE))                  in.buttons |= BUTTON_SPELL_5;
    if (IsKeyDown(KEY_V))                      in.buttons |= BUTTON_SHOULDER;
    if (settings->mouse_captured && IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) in.buttons |= BUTTON_SHOULDER;

    if (settings->mouse_captured) {
        /* Mouse right turns the camera right, which is a negative yaw step. */
        in.yaw_delta = -(i32)lroundf(GetMouseDelta().x * settings->mouse_sensitivity);
        /* mouse up tilts the view up; screen y grows downwards */
        in.pitch_delta = -(i32)lroundf(GetMouseDelta().y * settings->mouse_sensitivity);
    }
    float held_pitch = 0.0f;
    float held_turn = (IsKeyDown(KEY_Q) ? 1.0f : 0.0f) - (IsKeyDown(KEY_E) ? 1.0f : 0.0f);

    if (IsGamepadAvailable(GAMEPAD_ID)) {
        i8 gx = quantize_axis(GetGamepadAxisMovement(GAMEPAD_ID, GAMEPAD_AXIS_LEFT_X));
        i8 gz = quantize_axis(-GetGamepadAxisMovement(GAMEPAD_ID, GAMEPAD_AXIS_LEFT_Y));
        if (gx || gz) { in.move_x = gx; in.move_z = gz; }
        float stick = GetGamepadAxisMovement(GAMEPAD_ID, GAMEPAD_AXIS_RIGHT_X);
        if (fabsf(stick) > GAMEPAD_DEADZONE) held_turn -= stick;
        float stick_y = GetGamepadAxisMovement(GAMEPAD_ID, GAMEPAD_AXIS_RIGHT_Y);
        if (fabsf(stick_y) > GAMEPAD_DEADZONE) held_pitch -= stick_y * 0.6f;
        if (IsGamepadButtonDown(GAMEPAD_ID, GAMEPAD_BUTTON_RIGHT_THUMB))     in.buttons |= BUTTON_SHOULDER;
        if (IsGamepadButtonDown(GAMEPAD_ID, GAMEPAD_BUTTON_RIGHT_FACE_DOWN)) in.buttons |= BUTTON_DASH;
        if (IsGamepadButtonDown(GAMEPAD_ID, GAMEPAD_BUTTON_RIGHT_TRIGGER_2)) in.buttons |= BUTTON_PRIMARY;
        if (IsGamepadButtonDown(GAMEPAD_ID, GAMEPAD_BUTTON_LEFT_TRIGGER_2))  in.buttons |= BUTTON_SECONDARY;
        if (IsGamepadButtonDown(GAMEPAD_ID, GAMEPAD_BUTTON_RIGHT_TRIGGER_1)) in.buttons |= BUTTON_SPELL_3;
        if (IsGamepadButtonDown(GAMEPAD_ID, GAMEPAD_BUTTON_LEFT_TRIGGER_1))  in.buttons |= BUTTON_SPELL_4;
        if (IsGamepadButtonDown(GAMEPAD_ID, GAMEPAD_BUTTON_RIGHT_FACE_UP))   in.buttons |= BUTTON_SPELL_5;
    }
    in.yaw_delta += (i32)lroundf(held_turn * HELD_TURN_SPEED * GetFrameTime());
    in.pitch_delta += (i32)lroundf(held_pitch * HELD_TURN_SPEED * GetFrameTime());
    return in;
}
