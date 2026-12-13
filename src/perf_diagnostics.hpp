// SPDX-FileCopyrightText: 2026 Mugen Art Lab
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "input_types.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>

#include <obs-module.h>

namespace mugen {
inline bool perf_enabled()
{
    static const bool enabled = [] {
#ifdef _MSC_VER
        char *value = nullptr;
        size_t length = 0;
        const bool ok = _dupenv_s(&value, &length, "MUGEN_GAMEPAD_OVERLAY_PERF") == 0 &&
                        value && value[0] == '1' && value[1] == '\0';
        std::free(value);
        return ok;
#else
        const char *value = std::getenv("MUGEN_GAMEPAD_OVERLAY_PERF");
        return value && value[0] == '1' && value[1] == '\0';
#endif
    }();
    return enabled;
}

using PerfClock = std::chrono::steady_clock;
enum class PerfStage : size_t {
    Tick, TickWait, SdlUpdate, Device, Read, Draw, Render, RenderWait,
    Upload, Settings, Publish, HiddenTick, ShowingTick, FrameSkip, JobSubmit, Count
};
inline constexpr std::array<const char *, static_cast<size_t>(PerfStage::Count)> kPerfNames{
    "tick", "tick_wait", "sdl_update", "device", "read", "draw", "render",
    "render_wait", "upload", "settings", "publish", "hidden_tick", "showing_tick", "frame_skip",
    "job_submit"
};

inline constexpr std::array<const char *, 6> kInputDiagAxisNames{
    "lx", "ly", "rx", "ry", "lt", "rt"
};

class PerfStats {
public:
    void add(PerfStage stage, uint64_t ns = 0) noexcept
    {
        if (!perf_enabled())
            return;
        auto &m = metrics_[static_cast<size_t>(stage)];
        m.total.fetch_add(ns, std::memory_order_relaxed);
        auto prev = m.max.load(std::memory_order_relaxed);
        while (prev < ns && !m.max.compare_exchange_weak(prev, ns, std::memory_order_relaxed)) {}
        m.count.fetch_add(1, std::memory_order_relaxed);
    }

    // Input Overlay only: capture both post-deadzone values (which can trigger
    // redraws) and raw SDL Gamepad axes (which reveal movement hidden by deadzone).
    void record_input_state(const std::array<float, 6> &values,
                            const std::array<float, 6> &previous,
                            bool has_previous,
                            bool render_changed,
                            uint32_t button_change_mask,
                            bool connection_changed,
                            uint8_t used_axes,
                            uint32_t used_buttons,
                            const std::array<int32_t, 6> *raw_axes) noexcept
    {
        if (!perf_enabled())
            return;

        input_ticks_.fetch_add(1, std::memory_order_relaxed);
        input_used_axes_.store(used_axes, std::memory_order_relaxed);
        input_used_buttons_.store(used_buttons, std::memory_order_relaxed);

        if (raw_axes) {
            input_raw_samples_.fetch_add(1, std::memory_order_relaxed);
            for (size_t i = 0; i < raw_axes->size(); ++i) {
                atomic_min(raw_ranges_[i].min, (*raw_axes)[i]);
                atomic_max(raw_ranges_[i].max, (*raw_axes)[i]);
            }
        }

        if (!has_previous)
            return;

        if (render_changed)
            input_state_changes_.fetch_add(1, std::memory_order_relaxed);
        if (button_change_mask) {
            input_button_changes_.fetch_add(1, std::memory_order_relaxed);
            input_button_mask_.fetch_or(button_change_mask, std::memory_order_relaxed);
        }
        if (connection_changed)
            input_connection_changes_.fetch_add(1, std::memory_order_relaxed);

        for (size_t i = 0; i < values.size(); ++i) {
            const float delta = std::fabs(values[i] - previous[i]);
            if (delta <= 0.000001F)
                continue;

            const auto scaled = static_cast<uint64_t>(
                std::llround(static_cast<double>(delta) * 1000000.0));
            auto &metric = input_deltas_[i];
            metric.count.fetch_add(1, std::memory_order_relaxed);
            metric.sum_micro.fetch_add(scaled, std::memory_order_relaxed);
            atomic_max(metric.max_micro, scaled);
            if (delta >= kInputStateChangeEpsilon)
                metric.render_threshold.fetch_add(1, std::memory_order_relaxed);
        }
    }

    void report(const void *source, const char *mode)
    {
        if (!perf_enabled())
            return;
        const auto now = PerfClock::now();
        if (now - last_report_ < std::chrono::seconds(5))
            return;
        const double seconds = std::chrono::duration<double>(now - last_report_).count();
        last_report_ = now;
        std::string line;
        for (size_t i = 0; i < metrics_.size(); ++i) {
            auto &m = metrics_[i];
            const auto count = m.count.exchange(0, std::memory_order_relaxed);
            const auto total = m.total.exchange(0, std::memory_order_relaxed);
            const auto max = m.max.exchange(0, std::memory_order_relaxed);
            if (!count && !total && !max)
                continue;
            char part[160];
            std::snprintf(part, sizeof(part), " %s=%llu/%.3f/%.3fms", kPerfNames[i],
                          static_cast<unsigned long long>(count),
                          count ? static_cast<double>(total) / static_cast<double>(count) / 1e6 : 0.0,
                          static_cast<double>(max) / 1e6);
            line += part;
        }

        const auto input_ticks = input_ticks_.exchange(0, std::memory_order_relaxed);
        const auto raw_samples = input_raw_samples_.exchange(0, std::memory_order_relaxed);
        const auto state_changes = input_state_changes_.exchange(0, std::memory_order_relaxed);
        const auto button_changes = input_button_changes_.exchange(0, std::memory_order_relaxed);
        const auto button_mask = input_button_mask_.exchange(0, std::memory_order_relaxed);
        const auto connection_changes = input_connection_changes_.exchange(0, std::memory_order_relaxed);
        const auto used_axes = input_used_axes_.load(std::memory_order_relaxed);
        const auto used_buttons = input_used_buttons_.load(std::memory_order_relaxed);

        if (input_ticks || raw_samples || state_changes) {
            char header[320];
            std::snprintf(header, sizeof(header),
                          " input_diag ticks=%llu raw_samples=%llu state_changes=%llu "
                          "buttons=%llu/0x%05X connection_changes=%llu "
                          "used_axes=0x%02X used_buttons=0x%05X",
                          static_cast<unsigned long long>(input_ticks),
                          static_cast<unsigned long long>(raw_samples),
                          static_cast<unsigned long long>(state_changes),
                          static_cast<unsigned long long>(button_changes),
                          static_cast<unsigned int>(button_mask),
                          static_cast<unsigned long long>(connection_changes),
                          static_cast<unsigned int>(used_axes),
                          static_cast<unsigned int>(used_buttons));
            line += header;

            for (size_t i = 0; i < input_deltas_.size(); ++i) {
                auto &metric = input_deltas_[i];
                const auto count = metric.count.exchange(0, std::memory_order_relaxed);
                const auto sum = metric.sum_micro.exchange(0, std::memory_order_relaxed);
                const auto max = metric.max_micro.exchange(0, std::memory_order_relaxed);
                const auto threshold = metric.render_threshold.exchange(0, std::memory_order_relaxed);
                char part[144];
                const double average = count
                    ? static_cast<double>(sum) / static_cast<double>(count) / 1000000.0
                    : 0.0;
                std::snprintf(part, sizeof(part), " delta_%s=%llu/%.6f/%.6f/%llu",
                              kInputDiagAxisNames[i],
                              static_cast<unsigned long long>(count),
                              average,
                              static_cast<double>(max) / 1000000.0,
                              static_cast<unsigned long long>(threshold));
                line += part;
            }

            if (raw_samples) {
                for (size_t i = 0; i < raw_ranges_.size(); ++i) {
                    const auto min = raw_ranges_[i].min.exchange(
                        std::numeric_limits<int32_t>::max(), std::memory_order_relaxed);
                    const auto max = raw_ranges_[i].max.exchange(
                        std::numeric_limits<int32_t>::min(), std::memory_order_relaxed);
                    char part[96];
                    std::snprintf(part, sizeof(part), " raw_%s=%d..%d",
                                  kInputDiagAxisNames[i],
                                  static_cast<int>(min), static_cast<int>(max));
                    line += part;
                }
            } else {
                reset_raw_ranges();
            }
        } else {
            reset_input_delta_metrics();
            reset_raw_ranges();
        }

        // Samples arriving during a report can straddle adjacent windows.
        blog(LOG_INFO, "[MugenGamepadPerf] %s source=%p window=%.1fs count/avg/max:%s",
             mode, source, seconds, line.c_str());
    }

private:
    struct Metric {
        std::atomic<uint64_t> count{0}, total{0}, max{0};
    };
    struct InputDeltaMetric {
        std::atomic<uint64_t> count{0}, sum_micro{0}, max_micro{0}, render_threshold{0};
    };
    struct RawRange {
        std::atomic<int32_t> min{std::numeric_limits<int32_t>::max()};
        std::atomic<int32_t> max{std::numeric_limits<int32_t>::min()};
    };

    static void atomic_max(std::atomic<uint64_t> &target, uint64_t value) noexcept
    {
        auto previous = target.load(std::memory_order_relaxed);
        while (previous < value &&
               !target.compare_exchange_weak(previous, value, std::memory_order_relaxed)) {}
    }

    static void atomic_min(std::atomic<int32_t> &target, int32_t value) noexcept
    {
        auto previous = target.load(std::memory_order_relaxed);
        while (previous > value &&
               !target.compare_exchange_weak(previous, value, std::memory_order_relaxed)) {}
    }

    static void atomic_max(std::atomic<int32_t> &target, int32_t value) noexcept
    {
        auto previous = target.load(std::memory_order_relaxed);
        while (previous < value &&
               !target.compare_exchange_weak(previous, value, std::memory_order_relaxed)) {}
    }

    void reset_input_delta_metrics() noexcept
    {
        for (auto &metric : input_deltas_) {
            metric.count.store(0, std::memory_order_relaxed);
            metric.sum_micro.store(0, std::memory_order_relaxed);
            metric.max_micro.store(0, std::memory_order_relaxed);
            metric.render_threshold.store(0, std::memory_order_relaxed);
        }
        input_ticks_.store(0, std::memory_order_relaxed);
        input_raw_samples_.store(0, std::memory_order_relaxed);
        input_state_changes_.store(0, std::memory_order_relaxed);
        input_button_changes_.store(0, std::memory_order_relaxed);
        input_button_mask_.store(0, std::memory_order_relaxed);
        input_connection_changes_.store(0, std::memory_order_relaxed);
    }

    void reset_raw_ranges() noexcept
    {
        for (auto &range : raw_ranges_) {
            range.min.store(std::numeric_limits<int32_t>::max(), std::memory_order_relaxed);
            range.max.store(std::numeric_limits<int32_t>::min(), std::memory_order_relaxed);
        }
    }

    std::array<Metric, static_cast<size_t>(PerfStage::Count)> metrics_{};
    std::array<InputDeltaMetric, 6> input_deltas_{};
    std::array<RawRange, 6> raw_ranges_{};
    std::atomic<uint64_t> input_ticks_{0};
    std::atomic<uint64_t> input_raw_samples_{0};
    std::atomic<uint64_t> input_state_changes_{0};
    std::atomic<uint64_t> input_button_changes_{0};
    std::atomic<uint32_t> input_button_mask_{0};
    std::atomic<uint64_t> input_connection_changes_{0};
    std::atomic<uint8_t> input_used_axes_{0};
    std::atomic<uint32_t> input_used_buttons_{0};
    PerfClock::time_point last_report_ = PerfClock::now();
};

class PerfScope {
public:
    PerfScope(PerfStats &stats, PerfStage stage) noexcept
        : stats_(stats), stage_(stage), active_(perf_enabled())
    {
        if (active_) start_ = PerfClock::now();
    }
    ~PerfScope() { finish(); }
    void finish() noexcept
    {
        if (!active_) return;
        active_ = false;
        stats_.add(stage_, static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(PerfClock::now() - start_).count()));
    }
private:
    PerfStats &stats_;
    PerfStage stage_;
    bool active_;
    PerfClock::time_point start_{};
};
} // namespace mugen
