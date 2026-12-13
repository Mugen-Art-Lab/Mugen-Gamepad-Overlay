// SPDX-FileCopyrightText: 2026 Mugen Art Lab
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <mutex>
#include <utility>
namespace mugen {
enum class TakeFrame { Empty, Busy, Taken };
// One producer and one consumer own reusable frame slots. The lock protects
// only a swap; a new frame replaces stale pending work instead of queueing.
template<class Frame>
class LatestFrame {
public:
    void publish(Frame &producer)
    {
        std::lock_guard lock(mutex_);
        using std::swap;
        swap(pending_, producer);
        ready_ = true;
    }
    TakeFrame try_take(Frame &consumer)
    {
        std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock())
            return TakeFrame::Busy;
        if (!ready_)
            return TakeFrame::Empty;
        using std::swap;
        swap(consumer, pending_);
        ready_ = false;
        return TakeFrame::Taken;
    }
private:
    std::mutex mutex_;
    Frame pending_{};
    bool ready_ = false;
};
} // namespace mugen
