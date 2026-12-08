#pragma once
#include "Maze.h"
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

// Moves a character from cell centre to cell centre along a list of cells.
// It turns to face the next cell and only walks forward as far as it is facing it, so it
// slows into corners and turns on the spot at 90-degree bends. This is the "base" movement;
// the character's limbs are animated separately, driven by 'distance'.
struct PathWalker {
    float walkSpeed = 1.0f;                     // world units per second
    float turnSpeed = glm::radians(240.0f);     // radians per second

    glm::vec3 position{0.0f};
    float yaw = 0.0f;                           // radians; 0 = facing +Z, pi/2 = facing +X
    glm::ivec2 cell{0, 0};                      // last cell centre reached (row, col)
    float distance = 0.0f;                      // total distance walked (turning counts a little)

    // Stand at the centre of 'c' (which may be just outside the maze), facing 'facing'.
    void place(const Maze& maze, glm::ivec2 c, float facing) {
        cell = c;
        position = maze.cellCenter(c.x, c.y);
        yaw = facing;
        path.clear();
        next = 0;
    }

    // 'route' starts with the cell currently stood in, like Maze::findPath returns.
    void follow(std::vector<glm::ivec2> route) {
        path = std::move(route);
        next = 1;
        if (path.size() < 2) path.clear();
    }

    bool arrived() const { return next >= path.size(); }

    // The cell it is walking into (or standing in, if it has arrived). A wall must not swing
    // through this cell or 'cell' while it's on the move.
    glm::ivec2 heading() const { return arrived() ? cell : path[next]; }

    // Returns true if it moved or turned this frame.
    bool update(float dt, const Maze& maze) {
        if (arrived()) return false;

        glm::vec3 target = maze.cellCenter(path[next].x, path[next].y);
        glm::vec3 to = target - position;
        float dist = glm::length(to);
        if (dist < 0.01f) {
            position = target;
            cell = path[next++];
            return false;
        }

        float diff = wrapAngle(std::atan2(to.x, to.z) - yaw);
        float turn = glm::clamp(diff, -turnSpeed * dt, turnSpeed * dt);
        yaw = wrapAngle(yaw + turn);

        float facing = std::max(0.0f, std::cos(diff));
        float step = std::min(dist, walkSpeed * facing * facing * dt);
        position += to / dist * step;

        distance += step + std::abs(turn) * 0.25f;   // turning on the spot still shuffles the feet
        return true;
    }

    static float wrapAngle(float a) {
        const float pi = glm::pi<float>();
        while (a >  pi) a -= 2.0f * pi;
        while (a < -pi) a += 2.0f * pi;
        return a;
    }

private:
    std::vector<glm::ivec2> path;
    size_t next = 0;
};
