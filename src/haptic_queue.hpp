// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <cmath>
#include <cstdint>

namespace okvr {
// Pulses which the game asks for on any thread, felt at the next XR frame.
class HapticQueue {
public:
    struct Pulse {
        uint32_t hand;
        float amplitude, seconds;
    };

    struct Pulses {
        static constexpr unsigned most = 8;
        Pulse items[most]{};
        unsigned count = 0;

        const Pulse* begin() const { return items; }

        const Pulse* end() const { return items + count; }
    };

    // Drops whatever is invalid or does not fit.
    void push(const Pulse& pulse) {
        if (pulse.hand >= 2 || !std::isfinite(pulse.amplitude) || !std::isfinite(pulse.seconds)
            || pulse.seconds <= 0)
            return;
        AcquireSRWLockExclusive(&lock_);
        if (waiting_.count < Pulses::most)
            waiting_.items[waiting_.count++] = pulse;
        ReleaseSRWLockExclusive(&lock_);
    }

    Pulses take() {
        AcquireSRWLockExclusive(&lock_);
        const Pulses taken = waiting_;
        waiting_.count = 0;
        ReleaseSRWLockExclusive(&lock_);
        return taken;
    }

private:
    SRWLOCK lock_ = SRWLOCK_INIT;
    Pulses waiting_;
};
} // namespace okvr
