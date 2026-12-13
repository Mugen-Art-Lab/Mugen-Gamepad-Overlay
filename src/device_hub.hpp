// SPDX-FileCopyrightText: 2026 Mugen Art Lab
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <SDL3/SDL.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mugen {

struct ConnectedGamepad {
    SDL_JoystickID id = 0;
    SDL_GamepadType type = SDL_GAMEPAD_TYPE_UNKNOWN;
    std::string name;
    bool operator==(const ConnectedGamepad &) const = default;
};

// Fixed bounds cover every raw binding supported by the 0.8.2 settings.
struct GamepadSample {
    SDL_JoystickID id = 0;
    SDL_GamepadType type = SDL_GAMEPAD_TYPE_UNKNOWN;
    bool connected = false;
    std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> buttons{};
    std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> has_button{};
    std::array<Sint16, SDL_GAMEPAD_AXIS_COUNT> axes{};
    std::array<SDL_GamepadButtonLabel, 4> face_labels{};
    std::array<bool, 32> raw_buttons{};
    std::array<Uint8, 4> raw_hats{};
    std::array<Sint16, 8> raw_axes{};
    size_t raw_button_count = 0;
    size_t raw_hat_count = 0;
    size_t raw_axis_count = 0;
};

struct DeviceSnapshot {
    std::vector<ConnectedGamepad> devices;
    std::vector<GamepadSample> samples;
    uint64_t revision = 0;
};

bool start_device_hub();
void stop_device_hub();
std::shared_ptr<const DeviceSnapshot> device_snapshot();
uint64_t device_revision() noexcept;

// A source requests one ID; zero means first available. No request means
// no opened device for that source. Only the hub thread owns SDL handles.
void request_device(const void *source, std::optional<SDL_JoystickID> id);

} // namespace mugen
