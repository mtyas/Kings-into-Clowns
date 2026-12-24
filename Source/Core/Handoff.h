#pragma once
#include <juce_core/juce_core.h>
#include <atomic>
#include <memory>

namespace ric::core {

// Passes an object from the message thread to the audio thread. The audio thread never waits, allocates or frees.
template <typename T>
class Handoff {
public:
    // Message thread. An empty pointer is passed on too
    void publish(std::unique_ptr<T> next) {
        std::unique_ptr<T> old, unused; // freed after the lock is released
        const juce::SpinLock::ScopedLockType lock(lock_);
        old = std::move(retired_);
        unused = std::move(incoming_);
        incoming_ = std::move(next);
        fresh_ = true;
    }

    // Audio thread. True when a new object has arrived since the last call
    bool update() noexcept {
        const juce::SpinLock::ScopedTryLockType lock(lock_);
        if (!lock.isLocked() || !fresh_) return false;
        retired_ = std::move(current_); // empty until now: publish() clears it
        current_ = std::move(incoming_);
        fresh_ = false;
        return true;
    }

    T* get() const noexcept { return current_.get(); }

private:
    juce::SpinLock lock_;
    std::unique_ptr<T> incoming_, current_, retired_;
    bool fresh_ = false;
};

} // namespace ric::core
