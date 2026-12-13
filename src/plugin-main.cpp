// SPDX-FileCopyrightText: 2026 Mugen Art Lab
// SPDX-License-Identifier: GPL-2.0-or-later

#define SDL_MAIN_HANDLED 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <obs-module.h>

#include "device_hub.hpp"
#include "gamepad_source.hpp"

#ifndef MUGEN_GAMEPAD_OVERLAY_VERSION
#define MUGEN_GAMEPAD_OVERLAY_VERSION "development"
#endif

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("mugen-gamepad-overlay", "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
    return "Local SDL3 gamepad overlay source for OBS Studio";
}

bool obs_module_load(void)
{
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");

    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        blog(LOG_ERROR, "[Mugen Gamepad Overlay] SDL3 initialization failed: %s", SDL_GetError());
        return false;
    }

    // SDL input is polled once by a shared worker, never from OBS video_tick.
    SDL_SetGamepadEventsEnabled(false);
    if (!mugen::start_device_hub()) {
        blog(LOG_ERROR, "[Mugen Gamepad Overlay] Could not start the SDL device worker");
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        return false;
    }

    obs_register_source(&mugen::gamepad_source_info);
    blog(LOG_INFO, "[Mugen Gamepad Overlay] Loaded (%s)", MUGEN_GAMEPAD_OVERLAY_VERSION);
    return true;
}

void obs_module_unload(void)
{
    mugen::stop_device_hub();
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    blog(LOG_INFO, "[Mugen Gamepad Overlay] Unloaded");
}
