// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <utility>
#include <vector>
#include "rig_math.hpp"

namespace Ogre {
class Entity;
class Mesh;
} // namespace Ogre

namespace okvr_game {
struct RigBody;
class PosedSkeleton;

struct ForearmShapes {
    ForearmShape sides[2];
};

// What the wearer's forearms take up with everything on them, down to steel
// plate. Measured once, when the body or its clothes change.
class WornForearms {
public:
    const ForearmShapes& on(const RigBody& body, const PosedSkeleton& skeleton);

private:
    // Identities only, never followed.
    typedef std::vector<std::pair<const Ogre::Entity*, const Ogre::Mesh*>> Outfit;
    Outfit outfit_;
    ForearmShapes shapes_;
};
} // namespace okvr_game
