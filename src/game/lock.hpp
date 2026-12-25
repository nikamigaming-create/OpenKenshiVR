// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// VC++ 2010 has no <mutex> or <atomic>.
#include <windows.h>

namespace okvr_game {
class ExclusiveLock {
public:
    explicit ExclusiveLock(SRWLOCK& lock) : lock_(lock) { AcquireSRWLockExclusive(&lock_); }

    ~ExclusiveLock() { ReleaseSRWLockExclusive(&lock_); }

private:
    ExclusiveLock(const ExclusiveLock&);
    ExclusiveLock& operator=(const ExclusiveLock&);
    SRWLOCK& lock_;
};

class SharedLock {
public:
    explicit SharedLock(SRWLOCK& lock) : lock_(lock) { AcquireSRWLockShared(&lock_); }

    ~SharedLock() { ReleaseSRWLockShared(&lock_); }

private:
    SharedLock(const SharedLock&);
    SharedLock& operator=(const SharedLock&);
    SRWLOCK& lock_;
};

class AtomicFlag {
public:
    AtomicFlag() : value_(0) {}

    bool get() const { return InterlockedCompareExchange(&value_, 0, 0) != 0; }

    // Returns the previous value.
    bool set(bool value) { return InterlockedExchange(&value_, value ? 1 : 0) != 0; }

private:
    mutable volatile LONG value_;
};
} // namespace okvr_game
