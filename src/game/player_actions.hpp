// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <kenshi/util/hand.h>
#include "crossbow.hpp"
#include "gameplay_input.hpp"
#include "locomotion.hpp"
#include "melee.hpp"

namespace okvr_game {
// Carries out one controller packet after another on the selected character.
// Runs inside that character's native movement update, one caller at a time.
class PlayerActions {
    struct Buttons {
        bool trigger, interact, weapon;
    };

    hand owner_, weapon_;
    bool active_;
    uint64_t previousFrame_;
    GameplayButtonGate trigger_, interact_, weaponButton_;
    Locomotion locomotion_;
    MeleeSwing swing_;
    CrossbowAim crossbow_;

    Buttons pressedButtons(const OkvrHandInput& right);
    bool changedWeapon(Weapon* weapon);
    void yieldToGame();
    void fight(const OkvrFrameInput& input, const OkvrGameState& state, const TrackingSpace& space,
        Character* self, bool triggerPressed);

public:
    PlayerActions();
    void update(const OkvrFrameInput& input, const OkvrGameState& state, Character* self);
    void cancel();
    bool commands(Character* character) const;
};
} // namespace okvr_game
