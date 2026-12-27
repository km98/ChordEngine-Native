#pragma once

#include "MidiEvents.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace chordengine::midi
{
// MIDI on its way from the host to the next render, lock-free. Any thread may
// push (a host may send MIDI from another thread than the one rendering, and
// from more than one); one thread, the rendering one, drains.
template <std::uint64_t Capacity>
class MidiInputQueue
{
    static_assert(Capacity > 1 && (Capacity & (Capacity - 1)) == 0, "a power of two");

public:
    MidiInputQueue() noexcept
    {
        for (std::uint64_t index = 0; index < Capacity; ++index)
            slots_[index].turn.store(index, std::memory_order_relaxed);
    }

    // False (the event is dropped) when the queue is full.
    bool push(const MidiEvent& event) noexcept
    {
        auto position = write_.load(std::memory_order_relaxed);
        for (;;)
        {
            auto& slot = slots_[position % Capacity];
            const auto turn = slot.turn.load(std::memory_order_acquire);
            if (turn == position)
            {
                if (write_.compare_exchange_weak(position, position + 1, std::memory_order_relaxed))
                {
                    slot.event = event;
                    slot.turn.store(position + 1, std::memory_order_release);
                    return true;
                }
            }
            else if (turn < position)
                return false;
            else
                position = write_.load(std::memory_order_relaxed);
        }
    }

    // A host reset: what waits now starts nothing any more, but every release
    // in it (note-off, pedal up, all notes off) still arrives. Losing one
    // would leave its chord sounding.
    void keepOnlyReleases() noexcept
    {
        releasesOnlyBefore_.store(write_.load(std::memory_order_acquire), std::memory_order_release);
    }

    // Hands every waiting event to `take`, in order. Rendering thread only (or
    // while nothing renders).
    template <typename Take>
    void drain(Take&& take) noexcept
    {
        for (std::uint64_t count = 0; count < Capacity; ++count)
        {
            auto& slot = slots_[read_ % Capacity];
            if (slot.turn.load(std::memory_order_acquire) != read_ + 1)
                return; // empty, or still being written: next time
            const MidiEvent event = slot.event;
            const bool beforeReset = read_ < releasesOnlyBefore_.load(std::memory_order_acquire);
            slot.turn.store(read_ + Capacity, std::memory_order_release);
            ++read_;
            if (!beforeReset || isRelease(event))
                take(event);
        }
    }

    void clear() noexcept
    {
        drain([](const MidiEvent&) {});
    }

private:
    static bool isRelease(const MidiEvent& event) noexcept
    {
        return event.isNoteOff() || event.isAllNotesOff() || event.isAllSoundOff()
            || (event.isSustainPedal() && event.controllerValue() < 64);
    }

    struct Slot
    {
        std::atomic<std::uint64_t> turn { 0 };
        MidiEvent event;
    };
    std::array<Slot, Capacity> slots_ {};
    std::atomic<std::uint64_t> write_ { 0 };
    std::atomic<std::uint64_t> releasesOnlyBefore_ { 0 };
    std::uint64_t read_ = 0; // rendering thread
};
} // namespace chordengine::midi
