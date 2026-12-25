// SPDX-License-Identifier: GPL-3.0-or-later
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <kenshi/AI/AI.h>
#include <kenshi/AI/AITaskSystem.h>
#include <kenshi/Character.h>
#include <kenshi/Faction.h>
#include <kenshi/GameWorld.h>
#include <kenshi/GlobalConstants.h>
#include <kenshi/Globals.h>
#include <kenshi/Platoon.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/Tasker.h>
#include <kenshi/util/UtilityT.h>
#include "squad.hpp"
#include "hook.hpp"
#include "identity.hpp"

namespace okvr_game {
namespace {
typedef std::vector<Character*> People;

enum { LAST_LOOK_MS = 4000 };

// Following is Kenshi's bodyguard job: stay close, and fight whoever attacks.
// The game adds a second job for the staying close.
bool isFollowJob(TaskType job) {
    return job == BODYGUARD || job == STAY_CLOSE_TO_TARGET || job == STAY_CLOSE_TO_TARGET_ANIMAL;
}

AITaskSytem* tasksOf(Character* character) {
    AI* ai = character->getAI();
    return ai ? ai->getTaskSystem() : 0;
}

void stopFollowing(Character* character) {
    AITaskSytem* tasks = tasksOf(character);
    if (!tasks)
        return;
    // One at a time, because OrdersReceiver::removeJob skips neighbours. A job
    // left behind could close a circle of followers, which Kenshi walks forever.
    for (int i = tasks->getPermajobCount(); i-- > 0;)
        if (isFollowJob(tasks->getPermajob(i)))
            tasks->removePermajob(i);
    // The job leaves an order behind, which would keep them running along.
    tasks->clearOrders();
    tasks->callForUpdate(true);
}

// Puts following before any other job, and leaves those jobs in place.
// Nobody can follow and hold their ground at once.
void follow(Character* character, Character* leader) {
    AITaskSytem* tasks = tasksOf(character);
    if (!tasks || character == leader)
        return;
    stopFollowing(character);
    character->setStandingOrder(MessageForB::M_SET_ORDER_HOLD, false);
    const int others = tasks->getPermajobCount();
    character->addJob(BODYGUARD, leader, true, true, leader->getPosition());
    for (int i = others; others && i < tasks->getPermajobCount(); ++i)
        tasks->movePermajob(i, i - others);
    tasks->callForUpdate(true);
}

People followersOf(Character* leader) {
    People followers;
    const lektor<Character*>& people = ou->player->getAllPlayerCharacters();
    for (unsigned i = 0; i < people.size(); ++i)
        if (people[i] && !people[i]->isDestroyed() && follows(people[i], leader))
            followers.push_back(people[i]);
    return followers;
}

void followAll(const People& people, Character* leader) {
    for (size_t i = 0; i < people.size(); ++i)
        follow(people[i], leader);
}

// Those who followed the old body follow the new one, and so does the old
// body itself when it was being followed by the new one.
bool become(Character* next, Character* before) {
    if (next->isDead() || next == before)
        return false;
    ou->player->selectObject(next, false);
    if (ou->player->selectedCharacter.getCharacter() != next)
        return false;
    if (!before)
        return true;
    const bool swap = follows(next, before) && !before->isDead();
    const People followers = followersOf(before);
    stopFollowing(next);
    followAll(followers, next);
    if (swap)
        follow(before, next);
    return true;
}

bool order(const People& people, unsigned order, bool on) {
    Character* leader = selectedCharacter();
    if (order >= OKVR_ORDERS || !leader)
        return false;
    for (size_t i = 0; i < people.size(); ++i) {
        if (order == OKVR_ORDER_FOLLOW && on)
            follow(people[i], leader);
        else if (order == OKVR_ORDER_FOLLOW || (order == OKVR_ORDER_HOLD && on))
            stopFollowing(people[i]);
        if (order != OKVR_ORDER_FOLLOW)
            people[i]->setStandingOrder(standingOrder(order), on);
    }
    return true;
}

// They leave the player's side, or following would bring them straight back.
// Each gets a place of their own in a loose crowd about the spot.
bool send(const People& people, float x, float z) {
    const float limit = OKVR_WORLD_SPAN / 2;
    if (people.empty() || !(std::abs(x) < limit && std::abs(z) < limit))
        return false;
    const float apart = 12, turn = 2.39996f; // The golden angle packs a disc evenly.
    for (size_t i = 0; i < people.size(); ++i) {
        const float away = apart * std::sqrt(float(i));
        Ogre::Vector3 place(x + away * std::cos(turn * i), 0, z + away * std::sin(turn * i));
        place.y = UtilityT::getTerrainWithWaterHeight(place.x, place.z);
        stopFollowing(people[i]);
        people[i]->playerMoveOrderDefault(0, 0, place);
    }
    return true;
}

bool move(const People& people, unsigned squad) {
    const std::vector<ActivePlatoon*> squads = playerSquads();
    const bool fresh = squad == squads.size();
    if (squad > squads.size() || (fresh && int(squads.size()) >= con->MAX_SQUADS))
        return false;
    ActivePlatoon* target = fresh ? ou->player->createSquad() : squads[squad];
    if (!target)
        return false;
    bool all = true;
    for (size_t i = 0; i < people.size(); ++i) {
        if (people[i]->getPlatoon() == target)
            continue;
        if (target->getSquadSize() >= con->MAX_SQUAD_SIZE) {
            all = false;
            continue;
        }
        // A new squad gives a new handle, which the followers' job must name.
        const People followers = followersOf(people[i]);
        target->addCharacterAt(people[i], -1);
        followAll(followers, people[i]);
    }
    return all;
}

bool disband(unsigned squad) {
    const std::vector<ActivePlatoon*> squads = playerSquads();
    if (squad >= squads.size() || squads.size() < 2 || squads[squad]->getSquadSize())
        return false;
    ou->player->getFaction()->destroyPlatoon(squads[squad]->me);
    return true;
}

People marked(const OkvrSquadRequest& request, const OkvrRosterState& seen) {
    People people;
    for (unsigned i = 0; i < seen.memberCount; ++i) {
        if (!(request.members[i / 32] >> i % 32 & 1))
            continue;
        Character* one = handleOf(seen.members[i].key).getCharacter();
        if (one && !one->isDestroyed() && one->isPlayerCharacter())
            people.push_back(one);
    }
    return people;
}

// Someone on their feet if there is anybody, and the nearest of those.
Character* successorAt(const Ogre::Vector3& place) {
    Character* best = 0;
    float bestAway = 0;
    const lektor<Character*>& people = ou->player->getAllPlayerCharacters();
    for (unsigned i = 0; i < people.size(); ++i) {
        Character* one = people[i];
        if (!one || one->isDestroyed() || one->isDead())
            continue;
        const float away = one->getPosition().squaredDistance(place);
        const bool down = one->isUnconcious();
        const bool bestDown = best && best->isUnconcious();
        if (!best || (down == bestDown ? away < bestAway : bestDown)) {
            best = one;
            bestAway = away;
        }
    }
    return best;
}

bool (*recruitOriginal)(PlayerInterface*, const lektor<Character*>&, bool) = 0;

// A newcomer falls in behind whoever hired them. Kenshi would also jump into
// a recruit whose looks can be edited and open its flat character editor.
// Here the player stays in their own body, and a surgeon can do it later.
bool recruitHook(PlayerInterface* self, const lektor<Character*>& people, bool) {
    Character* leader = selectedCharacter();
    const bool joined = recruitOriginal(self, people, false);
    for (unsigned i = 0; joined && leader && i < people.size(); ++i)
        if (people[i])
            follow(people[i], leader);
    noteFormat("VR squad: %u hired, joined=%u", people.size(), unsigned(joined));
    return joined;
}
} // namespace

bool initializeSquad() {
    bool (PlayerInterface::*recruit)(const lektor<Character*>&, bool) = &PlayerInterface::recruit;
    return hookOnce(KenshiLib::GetRealAddress(recruit), recruitHook, &recruitOriginal);
}

std::vector<ActivePlatoon*> playerSquads() {
    std::vector<ActivePlatoon*> squads;
    const lektor<Platoon*>* all = ou->player->getFaction()->getAllActiveSquads();
    for (unsigned i = 0; i < all->size() && squads.size() < OKVR_SQUADS; ++i) {
        ActivePlatoon* squad = (*all)[i] ? (*all)[i]->getActivePlatoon() : 0;
        if (squad && squad != ou->player->getDeadSquad())
            squads.push_back(squad);
    }
    return squads;
}

bool follows(Character* character, Character* leader) {
    AITaskSytem* tasks = tasksOf(character);
    const int jobs = tasks ? tasks->getPermajobCount() : 0;
    for (int i = 0; i < jobs; ++i)
        if (tasks->getPermajob(i) == BODYGUARD
            && tasks->getPermajobData(i)->subject.getCharacter() == leader)
            return true;
    return false;
}

MessageForB::StandingOrder standingOrder(unsigned order) {
    switch (order) {
    case OKVR_ORDER_HOLD:
        return MessageForB::M_SET_ORDER_HOLD;
    case OKVR_ORDER_PASSIVE:
        return MessageForB::M_SET_ORDER_PASSIVE;
    case OKVR_ORDER_CHASE:
        return MessageForB::M_SET_ORDER_CHASE;
    default:
        return MessageForB::M_SET_ORDER_RANGED;
    }
}

void succeedTheDead(bool loading) {
    static hand body;
    static Ogre::Vector3 place;
    static ULONGLONG died = 0;
    Character* self = selectedCharacter();
    if (loading)
        body = hand();
    if (self && !self->isDead()) {
        body = self->getHandle();
        place = self->getPosition();
        died = 0;
    }
    if (loading || !body.isValid() || (self && !self->isDead()))
        return;
    const ULONGLONG now = GetTickCount64();
    if (!died)
        died = now;
    if (now - died < LAST_LOOK_MS)
        return;
    died = now;
    if (Character* next = successorAt(place)) {
        const bool done = become(next, body.getCharacter());
        noteFormat("VR squad: the leader died, succeeded=%u", unsigned(done));
    }
}

bool commandSquad(const OkvrSquadRequest& request, const OkvrRosterState& seen) {
    if (request.company != seen.company || !ou || !ou->player)
        return false;
    const People people = marked(request, seen);
    switch (request.act) {
    case OKVR_SQUAD_BECOME:
        return people.size() == 1 && become(people[0], selectedCharacter());
    case OKVR_SQUAD_ORDER:
        return order(people, request.order, request.on != 0);
    case OKVR_SQUAD_MOVE:
        return !people.empty() && move(people, request.squad);
    case OKVR_SQUAD_DISBAND:
        return disband(request.squad);
    case OKVR_SQUAD_SEND:
        return send(people, request.x, request.z);
    default:
        return false;
    }
}
} // namespace okvr_game
