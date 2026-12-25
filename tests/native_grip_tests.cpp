// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdlib>
#include <iostream>
#include <limits>
#include "../src/game/rig_grip_math.hpp"
#include "../src/game/rig_grip_policy.hpp"
using namespace okvr_game;

void require(bool value, const char* message) {
    if (!value) {
        std::cerr << message << "\n";
        std::exit(1);
    }
}

bool near(const Ogre::Vector3& a, const Ogre::Vector3& b) {
    return (a - b).length() < 1e-5f;
}

struct GripBone {
    GripBone* parent;

    GripBone(GripBone* p = 0) : parent(p) {}

    GripBone* getParent() { return parent; }
};

// Poses one vertex and, when asked, a normal or tangent at it.
bool deform(const RigGripAnatomy& anatomy, size_t vertex, float amount, const Ogre::Vector3& source,
    Ogre::Vector3& position, const Ogre::Vector3* direction = 0, Ogre::Vector3* posed = 0,
    bool normalDirection = true) {
    RigGripPose pose;
    if (!pose.set(anatomy, vertex, amount, source))
        return false;
    if (direction
        && !(normalDirection ? pose.normal(*direction, *posed) : pose.tangent(*direction, *posed)))
        return false;
    position = pose.position();
    return true;
}

Ogre::Vector3 atJoint(const RigGripJoint& joint, const Ogre::Vector3& source, float amount,
    const Ogre::Vector3* normal = 0, Ogre::Vector3* resultNormal = 0, bool normalDirection = true) {
    RigGripAnatomy a;
    a.joints.push_back(joint);
    a.vertices.resize(1);
    a.vertices[0].joint = 0;
    const float f = std::max(
        0.f, std::min(1.f, (source - joint.pivot).dotProduct(joint.axis) / joint.blendWidth));
    a.vertices[0].influence = f * f * (3 - 2 * f);
    a.vertices[0].slope = 6 * f * (1 - f) / joint.blendWidth;
    Ogre::Vector3 p;
    require(deform(a, 0, amount, source, p, normal, resultNormal, normalDirection),
        "joint differential sample invalid");
    return p;
}

struct Fixture {
    std::vector<HandGeometryPoint> points;
    std::vector<HandGeometryWeight> weights;
    std::vector<unsigned> indices;

    unsigned add(float x, float y, float z) {
        HandGeometryPoint p = {{x, y, z}};
        points.push_back(p);
        HandGeometryWeight w;
        w.total = w.hand[0] = 1;
        weights.push_back(w);
        return unsigned(points.size() - 1);
    }

    void triangle(unsigned a, unsigned b, unsigned c) {
        indices.push_back(a);
        indices.push_back(b);
        indices.push_back(c);
    }

    Fixture() {
        add(0, 0, 0);
        add(.55f, 0, 0);
        add(.95f, 0, 0);
        triangle(0, 1, 2);
        for (unsigned digit = 0; digit < 5; ++digit) {
            const bool thumb = digit == 4;
            const float start = thumb ? .6f : 1.f, length = thumb ? .5f : (.5f + .2f * digit),
                        lateral = thumb ? 1.1f : (-.6f + .4f * digit);
            const unsigned base = unsigned(points.size());
            for (unsigned ring = 0; ring < 4; ++ring)
                for (unsigned side = 0; side < 8; ++side) {
                    const float angle = side * 6.2831853f / 8;
                    add(start + length * ring / 3, lateral + .04f * std::cos(angle),
                        .04f * std::sin(angle));
                }
            for (unsigned side = 0; side < 8; ++side)
                triangle(thumb ? 1 : 2, base + side, base + (side + 1) % 8);
            for (unsigned ring = 0; ring < 3; ++ring)
                for (unsigned side = 0; side < 8; ++side) {
                    const unsigned a = base + ring * 8 + side, b = base + ring * 8 + (side + 1) % 8;
                    triangle(a, b, b + 8);
                    triangle(a, b + 8, a + 8);
                }
        }
        // A second UV seam copy is indexed independently but must move to
        // exactly the same position and retain the same inferred joint.
        points.push_back(points[20]);
        weights.push_back(weights[20]);
        for (size_t i = 0; i < indices.size(); ++i)
            if (indices[i] == 20) {
                indices[i] = unsigned(points.size() - 1);
                break;
            }
    }
};

int main() {
    GripBone root, torso(&root), hand(&torso), prop(&hand), other(&torso), foreign;
    std::vector<GripBone*> bones;
    bones.push_back(&root);
    bones.push_back(&torso);
    bones.push_back(&hand);
    bones.push_back(&prop);
    bones.push_back(&other);
    require(rigGripAttachmentOnHand(&hand, &hand, bones), "direct hand tag ownership");
    require(rigGripAttachmentOnHand(&prop, &hand, bones),
        "authored prop child belongs to hand ancestry");
    require(!rigGripAttachmentOnHand(&other, &hand, bones),
        "unrelated torso attachment is not a hand grip");
    prop.parent = &foreign;
    require(!rigGripAttachmentOnHand(&prop, &hand, bones), "unknown parent identity rejected");
    prop.parent = &prop;
    require(!rigGripAttachmentOnHand(&prop, &hand, bones), "cyclic attachment ancestry rejected");
    prop.parent = &hand;
    root.parent = &prop;
    require(!rigGripAttachmentOnHand(&prop, &hand, bones), "cycle above observed hand rejected");
    root.parent = 0;
    // Native PID31048 frame15100 kept a drawn Iron Club on the right hand
    // while reach clamp exceeded14cm and gameplay handsReady/weaponReady were
    // false. Visible closure must follow that verified attachment, not those
    // acceptance flags. Free-hand squeeze also survives reach clamping.
    require(rigGripClosure(true, 0, true, false) == 1,
        "displayed clamped native attachment remains gripped");
    require(rigGripClosure(true, .8f, false, false) == .8f,
        "tracked free-hand squeeze survives reach acceptance failure");
    require(rigGripClosure(false, .8f, false, false) == 0,
        "tracking loss removes unverified free-hand squeeze");
    require(rigGripClosure(false, 0, true, false) == 1,
        "native attached fallback hand keeps grip during tracking loss");
    require(rigGripClosure(false, 0, false, false) == 0,
        "detached or sheathed item cannot retain automatic closure");
    require(
        rigGripClosure(true, .3f, false, false) == .3f, "tracking recovery uses current squeeze");
    require(rigGripClosure(false, 1, false, true) == 0,
        "support state cannot close an untracked free hand");
    require(rigGripClosure(true, std::numeric_limits<float>::quiet_NaN(), false, false) == 0,
        "invalid free-hand squeeze rejected");
    Fixture fixture;
    RigGripAnatomy anatomy;
    require(buildRigGripAnatomy(fixture.points, fixture.weights, fixture.indices, 0,
                Ogre::Vector3::ZERO, Ogre::Vector3::UNIT_X, Ogre::Vector3::UNIT_Z, anatomy),
        "five synthetic branches must be identified");
    require(anatomy.joints.size() == 5 && anatomy.welded + 1 == fixture.points.size(),
        "five branches and UV seam welding");
    Ogre::Vector3 p, direction;
    for (size_t i = 0; i < fixture.points.size(); ++i) {
        const Ogre::Vector3 source = gripPoint(fixture.points[i]);
        require(deform(anatomy, i, 0, source, p) && near(p, source),
            "zero squeeze must restore exact authored positions");
        require(deform(anatomy, i, 1, source, p, &Ogre::Vector3::UNIT_Y, &direction),
            "closed pose finite");
        require(std::fabs(direction.length() - 1) < 1e-5f,
            "normal/tangent direction length must be preserved");
        if (anatomy.vertices[i].joint < 0)
            require(near(p, source), "palm and wrist may not move");
        else
            require(std::fabs((p - anatomy.joints[anatomy.vertices[i].joint].pivot).length()
                        - (source - anatomy.joints[anatomy.vertices[i].joint].pivot).length())
                    < 1e-5f,
                "joint rotation must preserve radius");
    }
    Ogre::Vector3 seamA, seamB;
    require(deform(anatomy, 20, .7f, gripPoint(fixture.points[20]), seamA)
            && deform(
                anatomy, fixture.points.size() - 1, .7f, gripPoint(fixture.points.back()), seamB)
            && near(seamA, seamB),
        "UV seam copies must remain attached");
    for (unsigned step = 0; step <= 100; ++step) {
        const float amount = step * .01f;
        require(deform(anatomy, 25, amount, gripPoint(fixture.points[25]), p),
            "continuous finite closure");
    }
    for (size_t testJoint = 0; testJoint < anatomy.joints.size(); ++testJoint) {
        const RigGripJoint& joint = anatomy.joints[testJoint];
        const Ogre::Vector3 blended =
            joint.pivot + joint.axis * (joint.blendWidth * .5f) + joint.normal * .01f;
        Ogre::Vector3 n, tangent;
        atJoint(joint, blended, .7f, &joint.normal, &n);
        atJoint(joint, blended, .7f, &joint.axis, &tangent, false);
        const float epsilon = 1e-4f;
        Ogre::Vector3 dx = atJoint(joint, blended + joint.axis * epsilon, .7f)
            - atJoint(joint, blended - joint.axis * epsilon, .7f);
        Ogre::Vector3 dy = atJoint(joint, blended + joint.lateral * epsilon, .7f)
            - atJoint(joint, blended - joint.lateral * epsilon, .7f);
        dx.normalise();
        dy.normalise();
        require(std::fabs(n.dotProduct(dx)) < .003f && std::fabs(n.dotProduct(dy)) < .003f,
            "inverse-transpose normal must be perpendicular to finite-difference surface tangents");
        require(tangent.dotProduct(dx) > .999f,
            "Jacobian tangent must follow finite-difference surface derivative");
        Ogre::Vector3 zeroDirection;
        atJoint(joint, blended, .7f, &Ogre::Vector3::ZERO, &zeroDirection, false);
        require(near(zeroDirection, Ogre::Vector3::ZERO), "authored zero tangent remains zero");
    }
    Fixture mirrored = fixture;
    for (size_t i = 0; i < mirrored.points.size(); ++i) {
        mirrored.points[i].xyz[2] *= -1;
        mirrored.weights[i].hand[0] = 0;
        mirrored.weights[i].hand[1] = 1;
    }
    RigGripAnatomy right;
    require(buildRigGripAnatomy(mirrored.points, mirrored.weights, mirrored.indices, 1,
                Ogre::Vector3::ZERO, Ogre::Vector3::UNIT_X, -Ogre::Vector3::UNIT_Z, right),
        "mirrored anatomy must retain five branches");
    for (size_t i = 0; i < fixture.points.size(); ++i) {
        Ogre::Vector3 leftPose, rightPose;
        require(deform(anatomy, i, .8f, gripPoint(fixture.points[i]), leftPose)
                && deform(right, i, .8f, gripPoint(mirrored.points[i]), rightPose),
            "mirrored closure valid");
        leftPose.z *= -1;
        require(near(leftPose, rightPose), "mirrored hand must close toward mirrored palm");
    }
    Ogre::Vector3 preserved(9, 8, 7);
    p = preserved;
    require(!deform(anatomy, 25, std::numeric_limits<float>::quiet_NaN(),
                gripPoint(fixture.points[25]), p)
            && near(p, preserved),
        "nonfinite squeeze rejected without output mutation");
    require(!deform(anatomy, 25, 1.01f, gripPoint(fixture.points[25]), p),
        "out of range squeeze rejected");
    RigGripAnatomy unchanged = anatomy;
    fixture.indices[0] = unsigned(fixture.points.size());
    require(!buildRigGripAnatomy(fixture.points, fixture.weights, fixture.indices, 0,
                Ogre::Vector3::ZERO, Ogre::Vector3::UNIT_X, Ogre::Vector3::UNIT_Z, anatomy)
            && anatomy.joints.size() == unchanged.joints.size(),
        "invalid index leaves prior anatomy unchanged");
    std::cout << "Native grip math tests passed\n";
    return 0;
}
