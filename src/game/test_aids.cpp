// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <string>
#include <kenshi/Character.h>
#include <kenshi/CharMovement.h>
#include <kenshi/Globals.h>
#include <kenshi/GameWorld.h>
#include <kenshi/GunClass.h>
#include <kenshi/MedicalSystem.h>
#include <kenshi/PlayerInterface.h>
#include <kenshi/combat/RangedCombatClass.h>
#include "test_aids.hpp"
#include "host.hpp"

namespace okvr_game {
namespace {
const char MEETING_REQUEST[] = "okvr-test-meet.txt";
const char JOIN_REQUEST[] = "okvr-test-join.txt"; // As a freed slave does
const char HIRE_REQUEST[] = "okvr-test-hire.txt"; // With the character editor
const char DOWN_REQUEST[] = "okvr-test-down.txt"; // The player, "out" or "dead"
const unsigned MAX_PEOPLE = 24;
const float PEOPLE_RANGE_METERS = 60.f;

// Zero when the script asks for nothing usable.
float requestedGameSpeed() {
    char path[1024];
    const DWORD length = GetEnvironmentVariableA("OKVR_CAPTURE_DIR", path, 900);
    FILE* file = 0;
    if (!length || length >= 900 || strcat_s(path, "\\game-speed.txt") != 0
        || fopen_s(&file, path, "r") != 0 || !file)
        return 0;
    float speed = 0;
    if (fscanf_s(file, "%f", &speed) != 1)
        speed = 0;
    fclose(file);
    return speed >= .05f && speed <= 20.f ? speed : 0;
}

void followRequestedGameSpeed() {
    static ULONGLONG nextRead = 0;
    static float wanted = 0;
    if (GetTickCount64() >= nextRead) {
        nextRead = GetTickCount64() + 200;
        const float requested = requestedGameSpeed();
        if (!requested && wanted)
            ou->setFrameSpeedMultiplier(1.f);
        wanted = requested;
    }
    if (wanted && !ou->isPaused() && ou->getFrameSpeedMultiplier() != wanted)
        ou->setFrameSpeedMultiplier(wanted);
}

void noteWalk(const OkvrFrameInput& input, Character* self, bool operatesTurret) {
    CharMovement* movement = self->getMovement();
    if (!movement)
        return;
    GunClass* gun = self->rangedCombat ? self->rangedCombat->getGun() : 0;
    const unsigned turret = (operatesTurret ? 1u : 0u) + (gun && gun->isTurret() ? 2u : 0u)
        + (self->isUsingTurret.isValid() ? 4u : 0u);
    noteFormat("VR test walk: stick=%.2f,%.2f desired=%.3g max=%.3g mode=%d turret=%u idle=%u "
               "occupied=%d carried=%u hour=%.2f",
        input.hands[0].stickX, input.hands[0].stickY, movement->desiredSpeed, movement->maxSpeed,
        int(movement->movementMode), turret, unsigned(movement->isIdle()), int(self->inSomething),
        unsigned(self->isBeingCarried()), ou->getTimeStamp_inGameHours().getTotalHours());
}

void notePeople(const lektor<RootObject*>& people, const TrackingSpace& space) {
    std::string line = "VR test people:";
    for (unsigned i = 0; i < people.size() && i < MAX_PEOPLE; ++i) {
        if (!people[i])
            continue;
        const Ogre::Vector3 at = space.roomPoint(people[i]->getPosition());
        Character* character = people[i]->getHandle().getCharacter();
        char person[120];
        _snprintf_s(person, sizeof(person), _TRUNCATE, " [%.2f %.2f %.2f %s%s]", at.x, at.y, at.z,
            people[i]->getName().c_str(), character && character->hasDialogue() ? "*" : "");
        line += person;
    }
    note(line.c_str());
}

void standBefore(Character* self, RootObject* person, float unitsPerMeter) {
    Ogre::Vector3 away = self->getPosition() - person->getPosition();
    away.y = 0;
    if (away.normalise() < .01f)
        away = Ogre::Vector3::UNIT_X;
    Character* other = person->getHandle().getCharacter();
    if (other && other->isIndoors().getBuilding()) {
        // Rooms are entered on the same storey, not from above.
        self->notifyIndoors(other->isIndoors());
        self->movement->_setPositionAndTeleport(
            other->getPosition() + away * (1.6f * unitsPerMeter),
            other->movement->getCurrentFloor());
    } else
        self->teleport(person->getPosition() + away * (2.f * unitsPerMeter));
}

// The words of a request file, which is used up.
std::string readRequest(const char* request) {
    FILE* file = fopen(request, "rb");
    if (!file)
        return std::string();
    char words[64] = {};
    fread(words, 1, sizeof(words) - 1, file);
    fclose(file);
    remove(request);
    return words;
}

RootObject* requested(const char* request, const lektor<RootObject*>& people) {
    const std::string wanted = readRequest(request);
    if (wanted.empty())
        return 0;
    for (unsigned i = 0; i < people.size(); ++i)
        if (people[i] && people[i]->getName().find(wanted) != std::string::npos)
            return people[i];
    return 0;
}

void answerRequests(const lektor<RootObject*>& people, Character* self, float unitsPerMeter) {
    if (RootObject* person = requested(MEETING_REQUEST, people)) {
        standBefore(self, person, unitsPerMeter);
        note("VR test meeting arranged");
    }
    for (unsigned hire = 0; hire < 2; ++hire)
        if (RootObject* person = requested(hire ? HIRE_REQUEST : JOIN_REQUEST, people))
            if (Character* recruit = person->getHandle().getCharacter())
                noteFormat("VR test recruit: joined=%u",
                    unsigned(ou->player->recruit(recruit, hire != 0)));
    const std::string down = readRequest(DOWN_REQUEST);
    if (down == "dead")
        self->declareDead();
    else if (!down.empty())
        self->getMedical()->knockoutForceTimer(60);
}
} // namespace

void runTestAids(
    const OkvrFrameInput& input, const TrackingSpace& space, Character* self, bool operatesTurret) {
    static const bool testRun = GetEnvironmentVariableA("OKVR_TEST_SAVE", 0, 0) != 0;
    if (!testRun)
        return;
    followRequestedGameSpeed();
    static ULONGLONG nextReport = 0;
    if (GetTickCount64() < nextReport)
        return;
    nextReport = GetTickCount64() + 2000;
    lektor<RootObject*> people;
    ou->getCharactersWithinSphere(people, self->getPosition(),
        PEOPLE_RANGE_METERS * space.unitsPerMeter, 0, 0, MAX_PEOPLE, MAX_PEOPLE, self);
    noteWalk(input, self, operatesTurret);
    notePeople(people, space);
    answerRequests(people, self, space.unitsPerMeter);
}
} // namespace okvr_game
