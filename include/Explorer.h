#pragma once
#include "Model.h"
#include "Maze.h"
#include "PathWalker.h"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

// Stella, the explorer: walks from the entrance to the exit, animated by posing the bones of
// her skeleton every frame (her file's own baked animation is not used).
//
// The skeleton is a parent-child hierarchy: root -> spine_01 -> spine_02 -> spine_03 -> neck -> head,
// root -> thigh -> leg -> foot, spine_03 -> shoulder -> arm -> forearm -> hand, plus chains for the
// hair, ears, tail and skirt. Each bone's world matrix = its parent's world matrix * its own local
// one (Model::updatePose), so turning the root turns everything, and every bone's own rotation is
// added on top of whatever its parents are doing.
//
// Bones in exported rigs point in all sorts of directions, so rotations are written in the
// CHARACTER's terms instead: about her side axis (L, swings forward/back), her forward axis
// (F, tilts sideways) or up (U, twists). pose() converts each one into the bone's own frame.
class Explorer {
public:
    float height = 1.0f;        // world units, as drawn
    float stride = 0.85f;       // distance covered by one full walk cycle (two steps)
    PathWalker walker;

    explicit Explorer(Model& m) : model(m) { setupRig(); }

    // Back to just outside the entrance, facing into the maze.
    void reset(const Maze& maze) {
        walker.walkSpeed = 0.9f;
        walker.place(maze, entranceOutside(), glm::half_pi<float>());
        waited = 0.0f;
        blocked = false;
    }

    // 'minotaur': the other character's walker, so she doesn't walk into it.
    void update(float dt, const Maze& maze, const PathWalker& minotaur) {
        time += dt;
        if (walker.arrived()) planNextStep(maze, dt, minotaur);
        bool moving = walker.update(dt, maze);

        // Blend between idle (0) and walking (1), so limbs ease in and out instead of snapping.
        float goal = moving ? 1.0f : 0.0f;
        walkAmount += (goal - walkAmount) * std::min(1.0f, 5.0f * dt);

        animate();
        model.updatePose();
    }

    bool isBlocked() const { return blocked; }

    // Out of the maze and stepped aside from the doorway: the minotaur's turn.
    bool hasEscaped() const { return walker.cell == restSpot(); }

    // Where to draw her: the walker's position, dipping slightly on each footfall.
    glm::vec3 drawPosition() const {
        float s = std::sin(phase());
        return walker.position - glm::vec3(0.0f, 0.025f * walkAmount * std::abs(s), 0.0f);
    }

    // drawModel() yaw, in degrees: turns the model's own forward direction to the walker's heading.
    float drawYawDegrees() const { return glm::degrees(walker.yaw - modelYaw); }

private:
    Model& model;

    // A bone we drive. 'q' is its rest orientation in model space, used to express a rotation
    // given in the character's axes in the bone's own frame.
    struct Joint {
        int node = -1;
        glm::mat4 restLocal{1.0f};
        glm::mat4 q{1.0f}, qInv{1.0f};
    };
    enum ChainKind { HAIR, EAR, TAIL, SKIRT };
    struct ChainBone {
        Joint joint;
        ChainKind kind;
        int depth;      // 1 = attached to the body, 2 = attached to that one, ...
        float side;     // +1 left, -1 right, 0 centre
    };

    Joint root, spine1, spine2, spine3, neck, head;
    Joint thigh[2], knee[2], foot[2];          // [0] = left, [1] = right
    Joint arm[2], forearm[2];
    glm::mat4 armDown[2], armDownInv[2];       // brings each upper arm from the rest pose down to her side
    glm::mat4 forearmStraight[2];              // then straightens the elbow, which the rest pose has bent
    std::vector<ChainBone> chains;

    glm::vec3 U{0, 1, 0}, F{0, 0, 1}, L{1, 0, 0};    // her up, forward and left, in model space
    float modelYaw = 0.0f;                           // angle of F from +Z, about U

    float time = 0.0f;
    float walkAmount = 0.0f;
    float waited = 0.0f;       // how long she has been waiting for the minotaur to move
    bool blocked = false;

    float phase() const { return walker.distance / stride * 2.0f * glm::pi<float>(); }

    static glm::ivec2 entranceOutside() { return {0, -1}; }
    static glm::ivec2 exitInside()      { return {Maze::N - 1, Maze::N - 1}; }
    static glm::ivec2 exitOutside()     { return {Maze::N - 1, Maze::N}; }
    // Where she waits once out: outside the right-hand wall, one row up from the exit, so the
    // doorway is clear for the minotaur. (Still on the island's flat margin.)
    static glm::ivec2 restSpot()        { return {Maze::N - 2, Maze::N}; }

    // Decide where to go next. She plans ONE cell at a time and re-plans at every cell, so if the
    // minotaur rearranges walls she reacts straight away (and stops, looking around, if the exit
    // can no longer be reached).
    void planNextStep(const Maze& maze, float dt, const PathWalker& minotaur) {
        glm::ivec2 here = walker.cell;
        blocked = false;

        glm::ivec2 next;
        if (here == entranceOutside()) {
            next = {0, 0};
        } else if (here == restSpot()) {
            return;                                     // out and out of the way: wait (main starts the next round)
        } else if (here == exitOutside()) {
            next = restSpot();                          // made it out: step aside from the doorway
        } else if (here == exitInside()) {
            next = exitOutside();
        } else {
            std::vector<glm::ivec2> route = maze.findPath(here, exitInside());
            if (route.size() < 2) { blocked = true; return; }
            next = route[1];
        }

        // Something in the way: wait here (planNextStep runs again next frame).
        // A wall swinging through the next cell: always wait, it's only a second.
        if (next == maze.busyCell()) return;
        // The minotaur in (or walking into) the next cell: it gives way, but if it's cornered she
        // squeezes past after a few seconds rather than waiting forever.
        if (next == minotaur.cell || next == minotaur.heading()) {
            waited += dt;
            if (waited < 3.0f) return;
        }
        waited = 0.0f;
        walker.follow({here, next});
    }

    // ---- rig setup --------------------------------------------------------------------------

    glm::vec3 restPos(const Joint& j) const { return glm::vec3(model.global[j.node][3]); }

    Joint joint(const std::string& name) const {
        Joint j;
        j.node = model.findNode(name);
        if (j.node < 0) { std::cerr << "Explorer: no bone named " << name << "\n"; return j; }
        j.restLocal = model.nodes[j.node].rest;
        // Rest orientation in model space: the world matrix without its translation. Its scale is
        // kept on purpose (some bones are scaled unevenly), so the conversion in pose() is exact.
        glm::mat3 r(model.global[j.node]);
        j.q = glm::mat4(r);
        j.qInv = glm::mat4(glm::inverse(r));
        return j;
    }

    static glm::mat4 R(const glm::vec3& axis, float degrees) {
        return glm::rotate(glm::mat4(1.0f), glm::radians(degrees), axis);
    }

    // The smallest rotation that turns direction 'from' to point along 'to'.
    static glm::mat4 rotationBetween(glm::vec3 from, glm::vec3 to) {
        from = glm::normalize(from);
        to = glm::normalize(to);
        glm::vec3 axis = glm::cross(from, to);
        if (glm::length(axis) < 1e-4f) return glm::mat4(1.0f);
        float angle = std::acos(glm::clamp(glm::dot(from, to), -1.0f, 1.0f));
        return glm::rotate(glm::mat4(1.0f), angle, glm::normalize(axis));
    }

    // Rotate a bone by D (given in the character's axes) about its joint, on top of its rest pose.
    void pose(const Joint& j, const glm::mat4& D) {
        if (j.node >= 0) model.local[j.node] = j.restLocal * j.qInv * D * j.q;
    }

    void setupRig() {
        model.resetPose();
        model.updatePose();

        root   = joint("root.x");
        spine1 = joint("spine_01.x");
        spine2 = joint("spine_02.x");
        spine3 = joint("spine_03.x");
        neck   = joint("neck.x");
        head   = joint("head.x");
        const char* sfx[2] = { ".l", ".r" };
        for (int i = 0; i < 2; i++) {
            thigh[i]   = joint(std::string("thigh_stretch") + sfx[i]);
            knee[i]    = joint(std::string("leg_stretch") + sfx[i]);
            foot[i]    = joint(std::string("foot") + sfx[i]);
            arm[i]     = joint(std::string("arm_stretch") + sfx[i]);
            forearm[i] = joint(std::string("forearm_stretch") + sfx[i]);
        }
        if (foot[0].node < 0 || thigh[0].node < 0 || arm[0].node < 0) return;   // not the rig we expect

        // Work out her axes from the skeleton itself: toes point forward, .l is her left.
        Joint toes = joint("toes_01.l");
        glm::vec3 fwd = restPos(toes) - restPos(foot[0]);
        fwd.y = 0.0f;
        if (glm::length(fwd) > 1e-6f) F = glm::normalize(fwd);
        L = glm::normalize(glm::cross(U, F));
        if (glm::dot(restPos(thigh[0]) - restPos(thigh[1]), L) < 0.0f)
            std::cerr << "Explorer: rig's left/right look mirrored\n";
        modelYaw = std::atan2(F.x, F.z);

        // The file's rest pose has the arms raised and the elbows bent (differently on each side).
        // Work out the rotations that bring each upper arm down to hang by her side, angled slightly
        // outward, and then straighten the forearm to line up with it.
        for (int i = 0; i < 2; i++) {
            float side = (i == 0) ? 1.0f : -1.0f;
            Joint hand = joint(std::string("hand") + (i == 0 ? ".l" : ".r"));
            glm::vec3 t = glm::normalize(-U + side * L * 0.2f);

            glm::vec3 upper = restPos(forearm[i]) - restPos(arm[i]);
            armDown[i] = rotationBetween(upper, t);
            armDownInv[i] = glm::transpose(armDown[i]);

            glm::vec3 lower = glm::vec3(armDown[i] * glm::vec4(restPos(hand) - restPos(forearm[i]), 0.0f));
            forearmStraight[i] = rotationBetween(lower, t);
        }

        // Follow-through chains: every hair, ear, tail and skirt bone.
        for (size_t n = 0; n < model.nodes.size(); n++) {
            ChainKind kind;
            if (!chainKind(model.nodes[n].name, kind)) continue;
            int depth = 1;
            ChainKind parentKind;
            for (int p = model.nodes[n].parent; p >= 0 && chainKind(model.nodes[p].name, parentKind); p = model.nodes[p].parent)
                depth++;
            const std::string& nm = model.nodes[n].name;
            float side = (nm.find(".l") != std::string::npos) ? 1.0f
                       : (nm.find(".r") != std::string::npos) ? -1.0f : 0.0f;
            chains.push_back({ joint(nm), kind, depth, side });
        }
    }

    static bool chainKind(const std::string& name, ChainKind& kind) {
        if (name.find("hair") != std::string::npos || name.find("bbones") != std::string::npos) kind = HAIR;
        else if (name.compare(0, 6, "cc_ear") == 0)  kind = EAR;
        else if (name.compare(0, 7, "c_tail_") == 0) kind = TAIL;
        else if (name.compare(0, 7, "c_kilt_") == 0) kind = SKIRT;
        else return false;
        return true;
    }

    // ---- per-frame animation ----------------------------------------------------------------
    // Angles in degrees. Rotating about L by a positive angle swings a hanging limb BACKWARD and
    // tips an upright one FORWARD; about U by a positive angle turns towards her left.
    void animate() {
        const float A = walkAmount;
        const float idle = 1.0f - A;
        const float p = phase();
        const float s = std::sin(p), c = std::cos(p);
        const float breathe = std::sin(time * 2.0f);

        // Body: the hips twist with the stride and the spine twists back the other way, so the
        // shoulders counter-rotate against the hips; the neck cancels what's left, so the head
        // stays pointing where she's walking.
        pose(root,   R(U, 6.0f * A * s));
        pose(spine1, R(L, 4.0f * A + 1.0f * idle * breathe));
        pose(spine2, R(U, -5.0f * A * s));
        pose(spine3, R(U, -4.0f * A * s) * R(L, 1.0f * idle * breathe));
        pose(neck,   R(U, 3.0f * A * s));

        // Head: nods with each step; looks around while standing, more urgently if her way is blocked.
        float look = blocked ? 45.0f * std::sin(time * 1.5f) : 25.0f * idle * std::sin(time * 0.5f);
        pose(head, R(U, look) * R(L, 3.0f * A * std::sin(2.0f * p)));

        float legSwing[2];
        for (int i = 0; i < 2; i++) {
            float side = (i == 0) ? 1.0f : -1.0f;

            // Legs, half a cycle apart. A knee bends while its leg swings forward (lifting the foot),
            // and the foot tilts back to stay roughly flat.
            float swing = -26.0f * A * s * side;
            float bend = A * (6.0f + 45.0f * std::max(0.0f, c * side));
            pose(thigh[i], R(L, swing));
            pose(knee[i],  R(L, bend));
            pose(foot[i],  R(L, -(swing + bend) * 0.6f));
            legSwing[i] = swing;

            // Arms: down by her sides, swinging opposite to the leg on the same side. The elbow bends
            // more as the arm comes forward. The forearm is straightened, then bent, in the lowered
            // arm's frame (armDown), since its parent has already been rotated down.
            float armSwing = 20.0f * A * s * side;
            float elbow = -(10.0f + 20.0f * A * std::max(0.0f, -s * side));
            pose(arm[i],     R(L, armSwing) * armDown[i]);
            pose(forearm[i], armDownInv[i] * R(L, elbow) * forearmStraight[i] * armDown[i]);
        }

        // Follow-through: each bone in a chain moves a little later than the one above it, so
        // motion ripples down the hair and tail. Walking adds a backward trail and a bounce.
        float q = time * 2.5f + p;
        for (const ChainBone& b : chains) {
            float k = (float)b.depth;
            float lag = 0.6f * k;
            glm::mat4 D(1.0f);
            switch (b.kind) {
            case HAIR:
                D = R(L, 3.0f * A + 2.0f * A * std::sin(2.0f * p - lag))
                  * R(F, (1.5f + 0.5f * k) * std::sin(q - lag));
                break;
            case EAR: {
                // An occasional quick twitch, at different moments for each ear.
                float twitch = std::pow(std::max(0.0f, std::sin(time * 1.3f + b.side)), 12.0f);
                D = R(F, b.side * 12.0f * twitch / k) * R(L, -3.0f * A * std::sin(2.0f * p - lag));
                break;
            }
            case TAIL:
                D = R(U, (4.0f + 2.0f * k) * (0.5f + A) * std::sin(q - lag))
                  * R(L, 3.0f * A * std::sin(2.0f * p - lag));
                break;
            case SKIRT:
                // Pushed along by the leg on the same side, so the legs don't poke through.
                D = R(L, 0.5f * legSwing[b.side >= 0.0f ? 0 : 1]);
                break;
            }
            pose(b.joint, D);
        }
    }
};
