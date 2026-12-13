// SPDX-FileCopyrightText: 2026 Mugen Art Lab
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "device_hub.hpp"
#include "frame_mailbox.hpp"
#include "gamepadviewer_skin.hpp"
#include "input_overlay_preset.hpp"
#include "input_types.hpp"
#include "pixel_canvas.hpp"
#include "perf_diagnostics.hpp"
#include "skin.hpp"
#include "universal_skin.hpp"

#include <SDL3/SDL.h>
#include <graphics/graphics.h>
#include <obs-module.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <semaphore>
#include <string>
#include <thread>

namespace mugen {

class GamepadSource {
public:
    GamepadSource(obs_data_t *settings, obs_source_t *source);
    ~GamepadSource();

    void update(obs_data_t *settings);
    void tick(float seconds);
    void render();

    uint32_t width() const noexcept { return output_width_.load(std::memory_order_relaxed); }
    uint32_t height() const noexcept { return output_height_.load(std::memory_order_relaxed); }

    static void defaults(obs_data_t *settings);
    static obs_properties_t *properties(void *data);

private:
    struct RenderConfig;
    void close_gamepad();
    void request_gamepad();
    bool binding_pressed(int binding, const GamepadSample &sample) const;
    float trigger_binding_value(int binding, SDL_GamepadAxis automatic_axis,
                                const GamepadSample &sample) const;
    float standard_trigger_value(SDL_GamepadAxis axis, const GamepadSample &sample) const;
    GamepadState read_state(const GamepadSample *sample) const;
    bool render_state_equal(const GamepadState &a, const GamepadState &b) const;
    void draw_frame(PixelCanvas &canvas, const RenderConfig &config,
                    const GamepadState &state, const UniversalSkinOptions &options);
    void publish_render_config();
    void submit_render_job(const GamepadState &state, const UniversalSkinOptions &options);
    void render_worker_loop();
    float normalize_axis(Sint16 value) const;
    bool load_selected_skin(const std::string &skin_id, const std::string &custom_path,
                            const std::string &input_overlay_config,
                            const std::string &input_overlay_image,
                            const std::string &gamepadviewer_css);
    void replace_skin(SkinDefinition &&skin);
    void replace_input_overlay(InputOverlayPreset &&preset);
    void replace_gamepadviewer(GamepadViewerSkin &&skin);
    void replace_universal();
    void replace_error(std::string error);
    UniversalSkinOptions universal_options() const;
    FaceButtonLabels resolved_face_button_labels() const;
    void destroy_texture();
    void toggle_runtime_enabled();
    static void toggle_hotkey_callback(void *data, obs_hotkey_id id,
                                       obs_hotkey_t *hotkey, bool pressed);

    obs_source_t *source_ = nullptr;
    std::atomic<bool> hub_requested_{false};
    GamepadSample last_sample_{};
    bool has_sample_ = false;

    std::string requested_device_ = "auto";
    std::string skin_id_;
    bool high_res_canvas_output_ = false; // opt-in: 1120x640 canvas across skin families
    std::string custom_skin_path_;
    std::string input_overlay_config_path_;
    std::string input_overlay_variant_path_;
    std::string input_overlay_image_path_;
    std::string gamepadviewer_css_path_;
    enum class RenderMode { Universal, Mugen, InputOverlay, GamepadViewer, Error };

    struct RenderConfig {
        RenderMode mode = RenderMode::Universal;
        uint64_t revision = 0;
        uint32_t output_width = 480;
        uint32_t output_height = 270;
        bool runtime_enabled = true;
        bool hide_disconnected = false;
        float gamepadviewer_stick_travel = 0.18F;
        float gamepadviewer_trigger_threshold = 0.35F;
        std::shared_ptr<const SkinDefinition> skin;
        std::shared_ptr<const InputOverlayPreset> input_overlay;
        std::shared_ptr<const GamepadViewerSkin> gamepadviewer;
        std::string visible_skin_error;
        std::string skin_id;
        uint32_t texture_width = 480;
        uint32_t texture_height = 270;
        bool fit_canvas_to_output = false;
    };

    struct RenderJob {
        GamepadState state{};
        std::shared_ptr<const RenderConfig> config;
        UniversalSkinOptions universal_options{};
        uint64_t config_revision = 0;
        uint64_t generation = 0;
    };

    struct RenderFrame {
        PixelCanvas canvas{1, 1};
        uint64_t config_revision = 0;
        uint64_t generation = 0;
    };

    RenderMode render_mode_ = RenderMode::Universal;
    bool hide_disconnected_ = false;
    bool polling_enabled_ = true;
    bool runtime_enabled_ = true;
    float deadzone_ = 0.18F;
    std::string dpad_input_mode_ = "buttons";
    float dpad_axis_threshold_ = 0.55F;
    float gamepadviewer_stick_travel_ = 0.18F;
    float gamepadviewer_trigger_threshold_ = 0.35F;
    float trigger_button_threshold_ = 0.35F;
    std::string universal_service_buttons_ = "auto";
    std::string universal_visual_profile_ = "auto";
    std::string face_button_labels_mode_ = "auto";
    bool has_back_ = true;
    bool has_start_ = true;
    bool has_guide_ = true;
    bool has_misc1_ = false;
    bool has_touchpad_ = false;
    float device_list_scan_elapsed_ = 0.0F;
    uint64_t device_revision_seen_ = 0;

    std::array<int, static_cast<size_t>(Action::Count)> bindings_{};
    std::array<int, 2> trigger_bindings_{};

    std::shared_ptr<const SkinDefinition> skin_definition_;
    std::shared_ptr<const InputOverlayPreset> input_overlay_preset_;
    InputOverlayInputUsage input_overlay_usage_{};
    std::shared_ptr<const GamepadViewerSkin> gamepadviewer_skin_;
    uint32_t canvas_width_ = 480;
    uint32_t canvas_height_ = 270;
    std::atomic<uint32_t> output_width_{480};
    std::atomic<uint32_t> output_height_{270};
    std::atomic<std::shared_ptr<const RenderConfig>> render_config_{nullptr};
    std::atomic<std::shared_ptr<const RenderJob>> pending_render_job_{nullptr};
    std::atomic<uint64_t> render_config_revision_{0};
    std::atomic<uint64_t> render_generation_{0};
    std::counting_semaphore<> render_wake_{0};
    std::atomic<bool> render_stopping_{false};
    LatestFrame<RenderFrame> frame_mailbox_;
    RenderFrame render_frame_;
    std::thread render_thread_;
    gs_texture_t *texture_ = nullptr;
    uint32_t texture_width_ = 0;
    uint32_t texture_height_ = 0;
    uint64_t texture_config_revision_ = 0;
    bool texture_ready_logged_ = false;
    bool texture_failure_logged_ = false;
    bool has_last_state_ = false;
    bool was_showing_ = false;
    bool needs_redraw_ = true;
    GamepadState last_state_{};
    std::string last_skin_error_;
    std::string visible_skin_error_;
    std::string skin_status_;
    obs_hotkey_id toggle_hotkey_id_ = OBS_INVALID_HOTKEY_ID;
    mutable std::mutex mutex_;
    PerfStats perf_;
};

extern obs_source_info gamepad_source_info;

} // namespace mugen
