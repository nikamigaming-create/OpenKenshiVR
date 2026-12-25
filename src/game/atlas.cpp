// SPDX-License-Identifier: GPL-3.0-or-later
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#include <kenshi/AI/AI.h>
#include <kenshi/AI/AITaskSystem.h>
#include <kenshi/Character.h>
#include <kenshi/GameWorld.h>
#include <kenshi/Globals.h>
#include <kenshi/Platoon.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/SharedKing.h>
#include <kenshi/Tasker.h>
#include <kenshi/Town.h>
#include "atlas.hpp"
#include "squad.hpp"
#include "text.hpp"

namespace okvr_game {
namespace {
enum { TOWN_INTERVAL_MS = 2000 };

ULONGLONG nextTownLook = 0;

// The place a person was ordered to walk to, if they are still on the way.
bool destinationOf(Character* character, Ogre::Vector3& goal) {
    AI* ai = character->getAI();
    AITaskSytem* tasks = ai ? ai->getTaskSystem() : 0;
    const Tasker* order = tasks ? tasks->getFirstOrder() : 0;
    if (!order || order->key() != MOVE_CUS_ORDERED)
        return false;
    goal = order->getLocation();
    return true;
}

OkvrMarch marchOf(Character* character) {
    OkvrMarch march = {};
    const Ogre::Vector3 at = character->getPosition();
    const Ogre::Vector3 front = character->getOrientation() * Ogre::Vector3::UNIT_Z;
    march.present = 1;
    march.x = march.goalX = at.x;
    march.z = march.goalZ = at.z;
    march.facing = std::atan2(front.x, front.z);
    Ogre::Vector3 goal;
    if (destinationOf(character, goal)) {
        march.travelling = 1;
        march.goalX = goal.x;
        march.goalZ = goal.z;
    }
    return march;
}

void readTowns(OkvrAtlasState& out) {
    out.townCount = 0;
    memset(out.towns, 0, sizeof(out.towns));
    if (!shou || !shou->townList)
        return;
    const lektor<RootObject*>& all = shou->townList->getAllTowns();
    for (unsigned i = 0; i < all.size() && out.townCount < OKVR_TOWNS; ++i) {
        TownBase* town = static_cast<TownBase*>(all[i]);
        if (!town || !town->isDiscovered())
            continue;
        OkvrTown& known = out.towns[out.townCount++];
        const Ogre::Vector3 at = town->getPosition();
        copyText(known.name, town->getKnownName());
        known.x = at.x;
        known.z = at.z;
        known.detail = unsigned(town->getMapMarkerZoomLevel());
    }
}

// Your own piece is you, so your squad's is whoever is with you.
// A squad is where its first member on their feet is. Everybody down leaves
// it with the first who still lives.
void readSquads(const Character* owner, OkvrAtlasState& out) {
    const std::vector<ActivePlatoon*> squads = playerSquads();
    const lektor<Character*>& people = ou->player->getAllPlayerCharacters();
    bool standing[OKVR_SQUADS] = {};
    out.squadCount = unsigned(squads.size());
    for (unsigned i = 0; i < people.size(); ++i) {
        Character* one = people[i];
        if (!one || one == owner || one->isDestroyed() || one->isDead())
            continue;
        const size_t squad =
            std::find(squads.begin(), squads.end(), one->getPlatoon()) - squads.begin();
        const bool up = !one->isUnconcious();
        if (squad == squads.size() || standing[squad] || (out.squads[squad].present && !up))
            continue;
        out.squads[squad] = marchOf(one);
        standing[squad] = up;
    }
}
} // namespace

void snapshotAtlas(Character* owner, OkvrAtlasState& out) {
    const bool ready = owner && ou && ou->player;
    memset(&out.owner, 0, sizeof(out.owner));
    memset(out.squads, 0, sizeof(out.squads));
    out.squadCount = 0;
    if (!ready) {
        out.townCount = 0;
        nextTownLook = 0;
        return;
    }
    out.owner = marchOf(owner);
    readSquads(owner, out);
    if (GetTickCount64() >= nextTownLook) {
        nextTownLook = GetTickCount64() + TOWN_INTERVAL_MS;
        readTowns(out);
    }
}
} // namespace okvr_game
