#pragma once

#include <SDL.h>
#include <switch.h>

static inline SDL_GameControllerButton alicehub_switch_face_button(SDL_GameController *controller,
        SDL_JoystickID joystick, SDL_GameControllerButton button)
{
    if ((button != SDL_CONTROLLER_BUTTON_A && button != SDL_CONTROLLER_BUTTON_B) ||
        joystick < HidNpadIdType_No1 || joystick > HidNpadIdType_No8)
        return button;

    // Match devkitPro SDL's sideways Joy-Con test for this joystick slot.
    HidNpadIdType id = (HidNpadIdType)joystick;
    if (!(hidGetNpadStyleSet(id) & HidNpadStyleTag_NpadJoyDual) &&
        (hidGetNpadDeviceType(id) & (HidDeviceTypeBits_JoyLeft | HidDeviceTypeBits_JoyRight)))
        return button;

    // devkitPro exposes physical A as raw button 0. SDL's usual Xbox
    // layout maps it to B, but a native-label mapping already calls it A.
    if (controller) {
        SDL_GameControllerButtonBind a = SDL_GameControllerGetBindForButton(controller, SDL_CONTROLLER_BUTTON_A);
        SDL_GameControllerButtonBind b = SDL_GameControllerGetBindForButton(controller, SDL_CONTROLLER_BUTTON_B);
        if (a.bindType == SDL_CONTROLLER_BINDTYPE_BUTTON && a.value.button == 0 &&
            b.bindType == SDL_CONTROLLER_BINDTYPE_BUTTON && b.value.button == 1)
            return button;
    }
    return button == SDL_CONTROLLER_BUTTON_A ? SDL_CONTROLLER_BUTTON_B : SDL_CONTROLLER_BUTTON_A;
}
