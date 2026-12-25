// SPDX-License-Identifier: GPL-3.0-or-later
#include <kenshi/Character.h>
#include <kenshi/Globals.h>
#include <kenshi/GameWorld.h>
#include <kenshi/PlayerInterface.h>
#include "identity.hpp"

namespace okvr_game {
Character* selectedCharacter() {
    if (!ou || !ou->initialized || !ou->player)
        return 0;
    Character* character = ou->player->selectedCharacter.getCharacter();
    return character && !character->isDestroyed() ? character : 0;
}
} // namespace okvr_game
