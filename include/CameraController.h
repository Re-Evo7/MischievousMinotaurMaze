#pragma once
#include "Camera.h"
#include "Maze.h"
#include "FloatingIsland.h"
#include "PathWalker.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>

// Drives the Camera in one of four modes, and glides smoothly between them when switching.
//
//   FLY    - free flight: WASD, mouse look, Q/E down/up.
//   WALK   - on foot at eye height: walls block you, you follow the island's ground, Space jumps,
//            and you can't walk off the edge.
//   TOP    - map view straight down on the maze: WASD pans, scroll zooms.
//   CHASE  - follows the explorer from behind: mouse orbits around her, scroll sets the distance.
//
// Every mode remembers its own state, so leaving and coming back resumes where you were.
class CameraController {
public:
    enum Mode { FLY, WALK, TOP, CHASE, MODE_COUNT };

    struct Input {
        float forward = 0, strafe = 0, vertical = 0;   // each -1 .. 1
        bool sprint = false, jump = false;
        glm::vec2 mouse{0.0f};                         // mouse movement this frame (y up = positive)
        float scroll = 0;                              // wheel clicks this frame (away from you = positive)
    };

    explicit CameraController(Camera& c) : cam(c) {
        flyPos = cam.position; flyYaw = cam.yaw; flyPitch = cam.pitch;
    }

    Mode mode() const { return current; }

    static const char* name(Mode m) {
        static const char* names[MODE_COUNT] = { "Fly", "Walk", "Top-down", "Chase" };
        return names[m];
    }

    void setMode(Mode m, const Maze& maze) {
        if (m == current) return;
        // Remember where the camera is now, and blend from there to the new mode's view.
        fromPos = cam.position; fromYaw = cam.yaw; fromPitch = cam.pitch; fromFov = cam.fov;
        blend = 0.0f;
        current = m;

        if (m == WALK && !walkStarted) {   // first visit: stand just outside the entrance, facing in
            walkFeet = maze.cellCenter(0, -1) + glm::vec3(-1.0f, 0.0f, 0.0f);
            walkYaw = 0.0f; walkPitch = 0.0f;
            walkStarted = true;
        }
        if (m == TOP && !topStarted) {
            topCenter = glm::vec2(maze.worldSize() / 2.0f);
            topStarted = true;
        }
        if (m == CHASE) chaseFresh = true;   // jump straight to the follow position (the blend smooths it)
    }

    void update(float dt, const Input& in, const Maze& maze, const FloatingIsland& island, const PathWalker& target) {
        glm::vec3 pos; float yaw, pitch, fov = 45.0f;
        switch (current) {
            case FLY:   updateFly(dt, in, pos, yaw, pitch, fov); break;
            case WALK:  updateWalk(dt, in, maze, island, pos, yaw, pitch, fov); break;
            case TOP:   updateTop(dt, in, pos, yaw, pitch); break;
            default:    updateChase(dt, in, maze, island, target, pos, yaw, pitch); break;
        }

        // Glide from the old view to the new one over about half a second, easing in and out.
        if (blend < 1.0f) {
            blend = std::min(1.0f, blend + dt / 0.5f);
            float t = blend * blend * (3.0f - 2.0f * blend);
            pos = glm::mix(fromPos, pos, t);
            yaw = fromYaw + wrapDegrees(yaw - fromYaw) * t;   // the short way round
            pitch = glm::mix(fromPitch, pitch, t);
            fov = glm::mix(fromFov, fov, t);
        }
        cam.setPreset(pos, yaw, pitch);
        cam.fov = fov;
    }

private:
    Camera& cam;
    Mode current = FLY;

    float fromYaw = 0, fromPitch = 0, fromFov = 45, blend = 1.0f;
    glm::vec3 fromPos{0.0f};

    // FLY
    glm::vec3 flyPos;
    float flyYaw, flyPitch, flyFov = 45.0f;

    // WALK
    bool walkStarted = false;
    glm::vec3 walkFeet{0.0f};
    float walkYaw = 0, walkPitch = 0, walkFov = 60.0f;
    float fallSpeed = 0, bobPhase = 0;
    bool onGround = true;
    const float eyeHeight = 1.55f, bodyRadius = 0.25f;

    // TOP
    bool topStarted = false;
    glm::vec2 topCenter{0.0f};
    float topHeight = 30.0f;

    // CHASE
    bool chaseFresh = true;
    glm::vec3 chasePos{0.0f};
    float orbitYaw = 0, orbitPitch = -40.0f, chaseDistance = 3.5f;   // high enough to see over most walls

    static float wrapDegrees(float a) {
        while (a > 180.0f) a -= 360.0f;
        while (a < -180.0f) a += 360.0f;
        return a;
    }

    // Camera-style direction (yaw from +X towards +Z, pitch up from level), in degrees.
    static glm::vec3 direction(float yawDeg, float pitchDeg) {
        float y = glm::radians(yawDeg), p = glm::radians(pitchDeg);
        return glm::vec3(std::cos(y) * std::cos(p), std::sin(p), std::sin(y) * std::cos(p));
    }

    void look(const Input& in, float& yaw, float& pitch) {
        yaw += in.mouse.x * cam.lookSensitivity;
        pitch = glm::clamp(pitch + in.mouse.y * cam.lookSensitivity, -89.0f, 89.0f);
    }

    static float zoomFov(float fov, float scroll) { return glm::clamp(fov - scroll * 3.0f, 20.0f, 80.0f); }

    void updateFly(float dt, const Input& in, glm::vec3& pos, float& yaw, float& pitch, float& fov) {
        look(in, flyYaw, flyPitch);
        flyFov = zoomFov(flyFov, in.scroll);
        glm::vec3 front = direction(flyYaw, flyPitch);
        glm::vec3 right = glm::normalize(glm::cross(front, glm::vec3(0, 1, 0)));
        float speed = cam.moveSpeed * (in.sprint ? 3.0f : 1.0f) * dt;
        flyPos += (front * in.forward + right * in.strafe + glm::vec3(0, 1, 0) * in.vertical) * speed;
        pos = flyPos; yaw = flyYaw; pitch = flyPitch; fov = flyFov;
    }

    void updateWalk(float dt, const Input& in, const Maze& maze, const FloatingIsland& island,
                    glm::vec3& pos, float& yaw, float& pitch, float& fov) {
        look(in, walkYaw, walkPitch);
        walkFov = zoomFov(walkFov, in.scroll);

        // Move along the ground only: looking up or down doesn't change where W takes you.
        glm::vec3 front = direction(walkYaw, 0.0f);
        glm::vec3 right(-front.z, 0.0f, front.x);
        glm::vec3 move = front * in.forward + right * in.strafe;
        float speed = in.sprint ? 4.5f : 2.2f;
        if (glm::length(move) > 0.0f) move = glm::normalize(move) * speed * dt;
        walkFeet += move;

        pushOutOfWalls(maze);
        keepOnIsland(island);

        // Gravity and jumping. The ground is the island's surface (flat under the maze).
        float ground = island.groundHeight(walkFeet.x, walkFeet.z);
        if (in.jump && onGround) { fallSpeed = 5.0f; onGround = false; }
        fallSpeed -= 16.0f * dt;
        walkFeet.y += fallSpeed * dt;
        if (walkFeet.y <= ground) { walkFeet.y = ground; fallSpeed = 0.0f; onGround = true; }

        // A gentle head bob while walking on the ground.
        float moved = glm::length(move);
        if (onGround && moved > 0.0f) bobPhase += moved * 4.0f;
        float bob = onGround ? 0.035f * std::sin(bobPhase) * std::min(1.0f, moved / (2.2f * dt + 1e-6f)) : 0.0f;

        pos = walkFeet + glm::vec3(0.0f, eyeHeight + bob, 0.0f);
        yaw = walkYaw; pitch = walkPitch; fov = walkFov;
    }

    // Calls fn(centre, halfSize, height) for every wall: a box on the floor plan, 'height' tall.
    template <typename Fn>
    static void forEachWall(const Maze& maze, Fn fn) {
        float half = (maze.cell + maze.thickness) / 2.0f, thin = maze.thickness / 2.0f;
        for (int r = 0; r <= Maze::N; r++)
            for (int c = 0; c < Maze::N; c++)
                if (maze.H[r][c]) fn(glm::vec2((c + 0.5f) * maze.cell, r * maze.cell), glm::vec2(half, thin), maze.Hh[r][c]);
        for (int r = 0; r < Maze::N; r++)
            for (int c = 0; c <= Maze::N; c++)
                if (maze.V[r][c]) fn(glm::vec2(c * maze.cell, (r + 0.5f) * maze.cell), glm::vec2(thin, half), maze.Vh[r][c]);
    }

    // How far you can go from 'from' along 'dir' (up to 'maxDist') before getting within 'margin'
    // of a wall. Used to stop the chase camera ending up behind a wall, looking at stone.
    static float clearDistance(const Maze& maze, glm::vec3 from, glm::vec3 dir, float maxDist, float margin = 0.35f) {
        const float step = 0.05f;
        for (float d = step; d <= maxDist; d += step) {
            glm::vec3 p = from + dir * d;
            bool blocked = false;
            forEachWall(maze, [&](glm::vec2 c, glm::vec2 h, float height) {
                if (p.y < height + margin && std::abs(p.x - c.x) < h.x + margin && std::abs(p.z - c.y) < h.y + margin)
                    blocked = true;
            });
            if (blocked) return std::max(0.0f, d - step);
        }
        return maxDist;
    }

    // Walls are boxes on the floor plan; push the body (a circle) out of any it overlaps.
    void pushOutOfWalls(const Maze& maze) {
        auto pushOut = [&](glm::vec2 boxCenter, glm::vec2 halfSize, float) {
            glm::vec2 p(walkFeet.x, walkFeet.z);
            glm::vec2 closest = glm::clamp(p, boxCenter - halfSize, boxCenter + halfSize);
            glm::vec2 away = p - closest;
            float d = glm::length(away);
            if (d >= bodyRadius) return;
            if (d < 1e-5f) {   // centre is inside the box: leave by the nearest side
                glm::vec2 rel = p - boxCenter;
                away = (halfSize.x - std::abs(rel.x) < halfSize.y - std::abs(rel.y))
                     ? glm::vec2(rel.x >= 0 ? 1.0f : -1.0f, 0.0f) : glm::vec2(0.0f, rel.y >= 0 ? 1.0f : -1.0f);
                closest = boxCenter + away * glm::vec2(halfSize.x, halfSize.y);
                p = closest; d = 0.0f;
            } else {
                away /= d;
            }
            p = closest + away * bodyRadius;
            walkFeet.x = p.x; walkFeet.z = p.y;
        };
        for (int pass = 0; pass < 2; pass++)   // twice, so corners where two walls meet settle
            forEachWall(maze, pushOut);
    }

    void keepOnIsland(const FloatingIsland& island) {
        glm::vec3 c = island.getCenter();
        glm::vec2 off(walkFeet.x - c.x, walkFeet.z - c.z);
        float d = glm::length(off);
        float limit = island.edgeRadius(std::atan2(off.y, off.x)) - 0.8f;
        if (d > limit) {
            off *= limit / d;
            walkFeet.x = c.x + off.x; walkFeet.z = c.z + off.y;
        }
    }

    void updateTop(float dt, const Input& in, glm::vec3& pos, float& yaw, float& pitch) {
        topHeight = glm::clamp(topHeight * std::pow(0.9f, in.scroll), 8.0f, 60.0f);
        // Screen up is -Z (north) in this view. Pan faster the higher up you are.
        float speed = topHeight * 0.6f * (in.sprint ? 2.5f : 1.0f) * dt;
        topCenter += glm::vec2(in.strafe, -in.forward) * speed;
        // Pitch -89 rather than -90, so lookAt's up vector never lines up with the view direction.
        pos = glm::vec3(topCenter.x, topHeight, topCenter.y + 0.01f * topHeight);
        yaw = -90.0f; pitch = -89.0f;
    }

    void updateChase(float dt, const Input& in, const Maze& maze, const FloatingIsland& island, const PathWalker& target,
                     glm::vec3& pos, float& yaw, float& pitch) {
        orbitYaw = wrapDegrees(orbitYaw + in.mouse.x * cam.lookSensitivity);
        orbitPitch = glm::clamp(orbitPitch + in.mouse.y * cam.lookSensitivity, -75.0f, -5.0f);
        chaseDistance = glm::clamp(chaseDistance * std::pow(0.9f, in.scroll), 1.2f, 12.0f);

        // Sit behind her (plus however far the mouse has orbited), looking at her chest.
        glm::vec3 focus = target.position + glm::vec3(0.0f, 0.7f, 0.0f);
        float behind = glm::degrees(std::atan2(std::cos(target.yaw), std::sin(target.yaw)));   // her heading, camera-style
        glm::vec3 want = focus - direction(behind + orbitYaw, orbitPitch) * chaseDistance;
        want.y = std::max(want.y, island.groundHeight(want.x, want.z) + 0.3f);

        // Follow with a little lag, so turns at corners swing the camera round smoothly.
        if (chaseFresh) { chasePos = want; chaseFresh = false; }
        chasePos += (want - chasePos) * (1.0f - std::exp(-6.0f * dt));

        // If a wall is between her and the camera, pull the camera in to just in front of it.
        glm::vec3 back = chasePos - focus;
        float len = glm::length(back);
        if (len > 1e-4f) {
            back /= len;
            chasePos = focus + back * clearDistance(maze, focus, back, len);
        }

        glm::vec3 d = glm::normalize(focus - chasePos);
        pos = chasePos;
        yaw = glm::degrees(std::atan2(d.z, d.x));
        pitch = glm::degrees(std::asin(glm::clamp(d.y, -1.0f, 1.0f)));
    }
};
