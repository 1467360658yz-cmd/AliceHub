#include "controller_runtime.h"

#include <stdio.h>
#include <stdlib.h>

static const char payload[] =
    "ALICEHUB_WINDOWS_INPUT=1 1 20 100 "
    "0 1 2 3 5 5 6 7 8 9 10 11 12 13 14 15 "
    "17 2 6 18 7 8 3 4 6 2 0 6 4 14 6 5 13 7 6 13 5 7 12 6";

static unsigned failures;

static void check(bool result, const char *message)
{
    if (!result) {
        fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

static void test_virtual_controller(void)
{
    SDL_SetMainReady();
    int initialized = SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
    check(initialized == 0, "initialize SDL game controller subsystem");
    if (initialized != 0)
        return;
    int device = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,
                                           SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
    SDL_GameController *pad = device >= 0 ? SDL_GameControllerOpen(device) : NULL;
    check(pad != NULL, "hot-plug a virtual standard controller");
    if (pad) {
        SDL_Joystick *stick = SDL_GameControllerGetJoystick(pad);
        SDL_JoystickSetVirtualButton(stick, SDL_CONTROLLER_BUTTON_A, 1);
        SDL_GameControllerUpdate();
        check(switch_controls_buttons(switch_controls_gamecontroller(pad)) == (1u << CP_B),
              "SDL controller input uses the configured Windows mapping");
        SDL_JoystickDetachVirtual(device);
        SDL_GameControllerUpdate();
        check(!SDL_GameControllerGetAttached(pad) && switch_controls_gamecontroller(pad) == 0,
              "unplugged virtual controller no longer produces input");
        SDL_GameControllerClose(pad);
    }
    SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
}

int test_windows_input(void)
{
    _putenv(payload);
    switch_controls_load("xsystem4", "games/test");
    check(windows_controls_profile() && switch_controls_remapping() && switch_controls_touch_enabled(),
          "Windows launch payload enables native controller profile and overlay");
    check(switch_controls_buttons(1u << CP_A) == (1u << CP_B), "physical button remapped to B");
    check(windows_controls_stick(6000, 0) == 0 && windows_controls_stick(18000, 0) == (1u << CP_RIGHT),
          "configured stick deadzone suppresses drift");

    SDL_Event finger = { .tfinger = {.type = SDL_FINGERDOWN, .touchId = 1, .fingerId = 1,
                                    .x = 14.5f / CP_COLUMNS, .y = 6.5f / CP_ROWS} };
    check(switch_controls_touch(&finger), "overlay consumes a touch button");
    finger.tfinger.type = SDL_FINGERUP;
    check(switch_controls_touch(&finger) && switch_controls_buttons(0) == (1u << CP_A) &&
          switch_controls_buttons(0) == 0, "touch tap is observed once, independent of physical remapping");
    finger.tfinger.type = SDL_FINGERDOWN;
    finger.tfinger.x = 2.5f / CP_COLUMNS;
    check(switch_controls_touch(&finger), "overlay captures virtual stick");
    finger.tfinger.type = SDL_FINGERMOTION;
    finger.tfinger.x = 3.2f / CP_COLUMNS;
    check(switch_controls_touch(&finger) && switch_controls_buttons(0) == (1u << CP_RIGHT),
          "dragging virtual stick generates a direction");
    SDL_Event focus = {.window = {.type = SDL_WINDOWEVENT, .event = SDL_WINDOWEVENT_FOCUS_LOST}};
    check(!switch_controls_touch(&focus) && switch_controls_buttons(0) == 0,
          "loss of focus releases the virtual stick without consuming window event");

    char swapped_payload[sizeof(payload) + 3];
    snprintf(swapped_payload, sizeof(swapped_payload), "%s 1", payload);
    _putenv(swapped_payload);
    switch_controls_load("xsystem4", "games/test");
    SDL_Event swapped = { .tfinger = {.type = SDL_FINGERDOWN, .touchId = 2, .fingerId = 2,
                                     .x = 14.5f / CP_COLUMNS, .y = 6.5f / CP_ROWS} };
    check(switch_controls_touch(&swapped) && switch_controls_buttons(0) == (1u << CP_B),
          "Xbox ABXY layout makes the overlay slot send B");
    swapped.tfinger.type = SDL_FINGERUP;
    check(switch_controls_touch(&swapped) && switch_controls_buttons(0) == 0,
          "Xbox ABXY layout releases the swapped action once");
    test_virtual_controller();
    _putenv("ALICEHUB_WINDOWS_INPUT=");
    if (!failures)
        puts("WINDOWS CONTROLLER AND SIMULATED TOUCH TESTS PASSED");
    return failures;
}
