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
    _putenv("ALICEHUB_WINDOWS_INPUT=");
    if (!failures)
        puts("WINDOWS CONTROLLER AND SIMULATED TOUCH TESTS PASSED");
    return failures;
}
