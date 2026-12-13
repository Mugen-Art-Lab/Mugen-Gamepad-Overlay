// SPDX-FileCopyrightText: 2026 Mugen Art Lab
// SPDX-License-Identifier: GPL-2.0-or-later
#include "device_hub.hpp"
#include "perf_diagnostics.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

namespace mugen {
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

struct GamepadDeleter {
    void operator()(SDL_Gamepad *p) const noexcept { if (p) SDL_CloseGamepad(p); }
};
using GamepadHandle = std::unique_ptr<SDL_Gamepad, GamepadDeleter>;

std::vector<ConnectedGamepad> scan_devices()
{
    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> owner(ids, &SDL_free);
    std::vector<ConnectedGamepad> out;
    for (int i = 0; ids && i < count; ++i) {
        const auto id = ids[i];
        const char *name = SDL_GetGamepadNameForID(id);
        out.push_back({id, SDL_GetGamepadTypeForID(id), name ? name : "Gamepad"});
    }
    return out;
}

GamepadSample sample_device(SDL_JoystickID id, SDL_Gamepad *pad)
{
    GamepadSample s;
    s.id = id;
    s.connected = SDL_GamepadConnected(pad);
    if (!s.connected) return s;
    s.type = SDL_GetGamepadType(pad);
    for (size_t i = 0; i < s.buttons.size(); ++i) {
        const auto b = static_cast<SDL_GamepadButton>(i);
        s.buttons[i] = SDL_GetGamepadButton(pad, b);
        s.has_button[i] = SDL_GamepadHasButton(pad, b);
    }
    for (size_t i = 0; i < s.axes.size(); ++i)
        s.axes[i] = SDL_GetGamepadAxis(pad, static_cast<SDL_GamepadAxis>(i));
    constexpr std::array<SDL_GamepadButton, 4> face{
        SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
        SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH};
    for (size_t i = 0; i < face.size(); ++i)
        s.face_labels[i] = SDL_GetGamepadButtonLabel(pad, face[i]);
    if (SDL_Joystick *joy = SDL_GetGamepadJoystick(pad)) {
        const auto bounded = [](int count, size_t capacity) {
            return std::min(static_cast<size_t>(std::max(count, 0)), capacity);
        };
        s.raw_button_count = bounded(SDL_GetNumJoystickButtons(joy), s.raw_buttons.size());
        s.raw_hat_count = bounded(SDL_GetNumJoystickHats(joy), s.raw_hats.size());
        s.raw_axis_count = bounded(SDL_GetNumJoystickAxes(joy), s.raw_axes.size());
        for (size_t i = 0; i < s.raw_button_count; ++i)
            s.raw_buttons[i] = SDL_GetJoystickButton(joy, static_cast<int>(i));
        for (size_t i = 0; i < s.raw_hat_count; ++i)
            s.raw_hats[i] = SDL_GetJoystickHat(joy, static_cast<int>(i));
        for (size_t i = 0; i < s.raw_axis_count; ++i)
            s.raw_axes[i] = SDL_GetJoystickAxis(joy, static_cast<int>(i));
    }
    return s;
}

class DeviceHub {
public:
    bool start()
    {
        try {
            stopping_.store(false, std::memory_order_release);
            worker_ = std::thread([this] {
                try { run(); }
                catch (...) {
                    blog(LOG_ERROR, "[MugenGamepadOverlay] Device worker stopped after an exception");
                    stopping_.store(true, std::memory_order_release);
                }
            });
            return true;
        } catch (...) {
            stopping_.store(true, std::memory_order_release);
            return false;
        }
    }

    void stop()
    {
        {
            std::lock_guard lock(request_mutex_);
            stopping_.store(true, std::memory_order_release);
            requests_.clear();
            ++request_epoch_;
        }
        changed_.notify_all();
        if (worker_.joinable()) worker_.join();
        latest_.store(std::make_shared<const DeviceSnapshot>(), std::memory_order_release);
        revision_.store(0, std::memory_order_release);
    }

    void request(const void *source, std::optional<SDL_JoystickID> id)
    {
        std::lock_guard lock(request_mutex_);
        if (stopping_.load(std::memory_order_acquire)) return;
        const auto it = requests_.find(source);
        if (!id) {
            if (it == requests_.end()) return;
            requests_.erase(it);
        } else {
            if (it != requests_.end() && it->second == *id) return;
            requests_[source] = *id;
        }
        ++request_epoch_;
        changed_.notify_one();
    }

    std::shared_ptr<const DeviceSnapshot> snapshot() const
    {
        return latest_.load(std::memory_order_acquire);
    }

    uint64_t revision() const noexcept { return revision_.load(std::memory_order_acquire); }

private:
    void run()
    {
        std::vector<ConnectedGamepad> devices;
        std::map<SDL_JoystickID, GamepadHandle> opened;
        std::map<SDL_JoystickID, Clock::time_point> retry_at;
        auto next_scan = Clock::now();
        uint64_t revision = 0;
        uint64_t previous_epoch = UINT64_MAX;
        bool had_samples = false;
        PerfStats perf;
        while (!stopping_.load(std::memory_order_acquire)) {
            std::set<SDL_JoystickID> wanted;
            std::vector<SDL_JoystickID> requested;
            uint64_t epoch;
            {
                std::lock_guard lock(request_mutex_);
                epoch = request_epoch_;
                for (const auto &entry : requests_) requested.push_back(entry.second);
            }
            const auto now = Clock::now();
            const bool rescan = now >= next_scan || epoch != previous_epoch;
            previous_epoch = epoch;
            {
                PerfScope poll(perf, PerfStage::SdlUpdate);
                // The only SDL_UpdateGamepads call in the candidate.
                SDL_UpdateGamepads();
            }
            bool catalog_changed = false;
            {
                PerfScope maintenance(perf, PerfStage::Device);
                if (rescan) {
                    auto current = scan_devices();
                    if (current != devices) {
                        devices = std::move(current);
                        ++revision;
                        catalog_changed = true;
                    }
                    next_scan = now + 500ms;
                }
                for (const auto id : requested) {
                    const auto selected = id ? id : (devices.empty() ? 0 : devices.front().id);
                    if (selected && std::any_of(devices.begin(), devices.end(),
                        [selected](const auto &d) { return d.id == selected; }))
                        wanted.insert(selected);
                }
                for (auto it = opened.begin(); it != opened.end();) {
                    if (!wanted.contains(it->first) || !SDL_GamepadConnected(it->second.get()))
                        it = opened.erase(it);
                    else ++it;
                }
                for (auto it = retry_at.begin(); it != retry_at.end();) {
                    if (!wanted.contains(it->first)) it = retry_at.erase(it);
                    else ++it;
                }
                for (const auto id : wanted) {
                    if (opened.contains(id)) continue;
                    if (const auto it = retry_at.find(id); it != retry_at.end() && now < it->second)
                        continue;
                    retry_at[id] = now + 1s;
                    if (GamepadHandle pad{SDL_OpenGamepad(id)}; pad) {
                        opened.emplace(id, std::move(pad));
                        retry_at.erase(id);
                    }
                }
            }
            if (!opened.empty() || had_samples || catalog_changed) {
                auto state = std::make_shared<DeviceSnapshot>();
                state->devices = devices;
                state->revision = revision;
                {
                    PerfScope read(perf, PerfStage::Read);
                    // SDL APIs here are thread-safe. A single owner performs
                    // update, opening, reading and closing; other code reads copies.
                    for (const auto &entry : opened)
                        state->samples.push_back(sample_device(entry.first, entry.second.get()));
                }
                had_samples = !state->samples.empty();
                latest_.store(std::move(state), std::memory_order_release);
                revision_.store(revision, std::memory_order_release);
            }
            perf.report(nullptr, "candidate_hub");
            // Slow discovery without visible polling clients; fast polling only
            // when a selected device is open. Requests wake the worker promptly.
            const auto interval = !opened.empty() ? 8ms : requested.empty() ? 500ms : 100ms;
            std::unique_lock lock(request_mutex_);
            changed_.wait_for(lock, interval, [&] {
                return stopping_.load(std::memory_order_acquire) || request_epoch_ != epoch;
            });
        }
        // All SDL handles are destroyed on this thread before SDL shutdown.
    }

    std::atomic<bool> stopping_{true};
    std::atomic<uint64_t> revision_{0};
    std::atomic<std::shared_ptr<const DeviceSnapshot>> latest_{std::make_shared<const DeviceSnapshot>()};
    std::mutex request_mutex_;
    std::condition_variable changed_;
    std::map<const void *, SDL_JoystickID> requests_;
    uint64_t request_epoch_ = 0;
    std::thread worker_;
};

DeviceHub hub;
} // namespace

bool start_device_hub() { return hub.start(); }
void stop_device_hub() { hub.stop(); }
std::shared_ptr<const DeviceSnapshot> device_snapshot() { return hub.snapshot(); }
uint64_t device_revision() noexcept { return hub.revision(); }
void request_device(const void *source, std::optional<SDL_JoystickID> id) { hub.request(source, id); }

} // namespace mugen
