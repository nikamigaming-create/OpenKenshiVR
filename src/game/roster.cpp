// SPDX-License-Identifier: GPL-3.0-or-later
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
#include <kenshi/Character.h>
#include <kenshi/CharStats.h>
#include <kenshi/GameWorld.h>
#include <kenshi/GlobalConstants.h>
#include <kenshi/Globals.h>
#include <kenshi/MedicalSystem.h>
#include <kenshi/Platoon.h>
#include <kenshi/PlayerInterface.h>
#include "roster.hpp"
#include "identity.hpp"
#include "squad.hpp"
#include "text.hpp"

namespace okvr_game {
namespace {
int whole(float value) {
    return value == value && value > -100000.f && value < 100000.f
        ? int(value + (value < 0 ? -.5f : .5f))
        : -1;
}

// Order follows how often each number matters on the road. Unused
// engine entries such as VET or SURVIVAL stay out of the journal.
const StatsEnumerated journalSkills[] = {STAT_STRENGTH, STAT_TOUGHNESS, STAT_DEXTERITY,
    STAT_PERCEPTION, STAT_ATHLETICS, STAT_SWIMMING, STAT_STEALTH, STAT_MELEE_ATTACK,
    STAT_MELEE_DEFENCE, STAT_DODGE, STAT_MARTIALARTS, STAT_KATANAS, STAT_SABRES, STAT_HACKERS,
    STAT_HEAVYWEAPONS, STAT_BLUNT, STAT_POLEARMS, STAT_CROSSBOWS, STAT_TURRETS, STAT_FRIENDLY_FIRE,
    STAT_MEDIC, STAT_LOCKPICKING, STAT_THIEVING, STAT_ASSASSINATION, STAT_SCIENCE, STAT_ENGINEERING,
    STAT_LABOURING, STAT_FARMING, STAT_COOKING, STAT_ROBOTICS, STAT_SMITHING_WEAPON,
    STAT_SMITHING_ARMOUR, STAT_SMITHING_BOW};
const unsigned JOURNAL_SKILLS = sizeof(journalSkills) / sizeof(journalSkills[0]);
static_assert(JOURNAL_SKILLS <= OKVR_SKILLS, "The roster has no room for every journal skill");

typedef char SkillName[40]; // As in OkvrSkill.

// Localised names never change while the game runs.
const SkillName& skillName(unsigned index) {
    static SkillName names[JOURNAL_SKILLS] = {};
    SkillName& name = names[index];
    if (!name[0])
        copyText(name, CharStats::getStatName(journalSkills[index]));
    // 1.0.65 has no text for this one; its own stats window says Polearms.
    if (!name[0] && journalSkills[index] == STAT_POLEARMS)
        strcpy_s(name, "Polearms");
    return name;
}

void readClock(OkvrRosterState& out) {
    out.day = out.minute = -1;
    const double hours = ou->getTimeStamp_inGameHours().getTotalHours();
    if (hours >= 0 && hours < 1e7) {
        out.day = int(hours / 24);
        out.minute = int((hours - 24.0 * out.day) * 60);
    }
}

void readSkills(CharStats* stats, OkvrRosterState& out) {
    for (unsigned i = 0; i < JOURNAL_SKILLS; ++i) {
        const SkillName& name = skillName(i);
        if (!name[0])
            continue;
        OkvrSkill& skill = out.skills[out.skillCount++];
        memcpy(skill.name, name, sizeof(skill.name));
        skill.base = whole(stats->getStat(journalSkills[i], true));
        skill.current = whole(stats->getStat(journalSkills[i], false));
    }
}

unsigned ordersOf(Character* character, Character* owner) {
    unsigned orders = follows(character, owner) ? 1u << OKVR_ORDER_FOLLOW : 0;
    for (unsigned order = OKVR_ORDER_FOLLOW + 1; order < OKVR_ORDERS; ++order)
        if (character->getStandingOrder(standingOrder(order)))
            orders |= 1u << order;
    return orders;
}

// Until the player names a squad, Kenshi calls it after the faction and a
// serial number: "Nameless_343".
void nameSquad(char (&shown)[48], const std::string& name, unsigned index) {
    const size_t digits = name.find_last_not_of("0123456789");
    if (digits + 1 < name.size() && digits != std::string::npos && name[digits] == '_')
        sprintf_s(shown, "Squad %u", index + 1);
    else
        copyText(shown, name);
}

void readMember(Character* character, Character* owner, OkvrSquadMember& member) {
    member.key = keyOf(character->getHandle());
    copyText(member.name, character->getName());
    member.blood = member.hunger = -1;
    member.dead = character->isDead();
    member.down = character->isUnconcious();
    member.orders = ordersOf(character, owner);
    if (MedicalSystem* medical = character->getMedical()) {
        const float limit = medical->getMaxBlood();
        if (limit > 0)
            member.blood = std::max(0, std::min(100, whole(100 * medical->blood / limit)));
        member.hunger = std::max(0, whole(100 * medical->hunger));
    }
}

void readSquads(Character* owner, OkvrRosterState& out) {
    out.squadLimit = std::min(unsigned(std::max(con->MAX_SQUADS, 0)), OKVR_SQUADS);
    out.squadRoom = unsigned(std::max(con->MAX_SQUAD_SIZE, 0));
    const std::vector<ActivePlatoon*> squads = playerSquads();
    out.squadCount = unsigned(squads.size());
    for (unsigned i = 0; i < out.squadCount; ++i)
        nameSquad(out.squads[i], squads[i]->getName(), i);
    const lektor<Character*>& people = ou->player->getAllPlayerCharacters();
    for (unsigned i = 0; i < people.size() && out.memberCount < OKVR_MEMBERS; ++i) {
        Character* one = people[i];
        if (!one || one->isDestroyed())
            continue;
        const size_t squad =
            std::find(squads.begin(), squads.end(), one->getPlatoon()) - squads.begin();
        if (squad == squads.size())
            continue; // The dead lie in a squad of their own.
        OkvrSquadMember& member = out.members[out.memberCount++];
        readMember(one, owner, member);
        member.squad = unsigned(squad);
    }
}
} // namespace

void snapshotRoster(Character* owner, OkvrRosterState& out) {
    memset(&out, 0, sizeof(out));
    if (!owner || !ou || !ou->player)
        return;
    out.owner = keyOf(owner->getHandle());
    copyText(out.ownerName, owner->getName());
    out.money = owner->getMoney();
    readClock(out);
    if (CharStats* stats = owner->getStats())
        readSkills(stats, out);
    readSquads(owner, out);
}

bool sameCompany(const OkvrRosterState& a, const OkvrRosterState& b) {
    if (a.memberCount != b.memberCount || a.squadCount != b.squadCount
        || !okvr_pack::same(a.owner, b.owner))
        return false;
    for (unsigned i = 0; i < a.memberCount; ++i)
        if (a.members[i].squad != b.members[i].squad
            || !okvr_pack::same(a.members[i].key, b.members[i].key))
            return false;
    return true;
}
} // namespace okvr_game
