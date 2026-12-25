// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include "tracking_space.hpp"
class Character;

namespace okvr_game {
// What the player strikes with, in world units: a blade from hilt to tip, or a
// fist where both ends meet.
struct StrikingEdge {
    Ogre::Vector3 start, end;
    bool isBlade;
};

// Turns the path of the hand between two packets into native melee contacts.
class MeleeSwing {
    bool tracked_;
    StrikingEdge previous_;
    OkvrPose previousRoom_;
    int64_t previousTime_;
    ULONGLONG nextStrike_;

    bool strike(Character* self, const Ogre::Vector3& from, const Ogre::Vector3& to, float units);
    void sweep(Character* self, const StrikingEdge& from, const StrikingEdge& to, float units);

public:
    MeleeSwing();
    void update(const OkvrFrameInput& input, const StrikingEdge& edge, Character* self);

    // The next packet only sets a starting point.
    void interrupt() { tracked_ = false; }

    void lower(int64_t time) {
        tracked_ = false;
        previousTime_ = time;
    }

    void changeWeapon() {
        tracked_ = false;
        nextStrike_ = 0;
    }
};
} // namespace okvr_game
