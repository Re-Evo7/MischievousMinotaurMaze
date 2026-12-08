#pragma once
#include "Maze.h"
#include "PathWalker.h"
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <queue>
#include <random>
#include <vector>

// The minotaur's brain. It is mischievous, not deadly: it doesn't chase Stella, it lurks beside
// her route and, when it can, shoves a nearby wall round so her way to the exit gets longer.
// It keeps out of her way so the two never walk through each other.
//
// Once she has escaped, startEscape() switches it to its own run: no more mischief, it navigates
// the maze as it now stands (after all its rotations) to the exit and out.
//
// Like Stella, it only makes a decision when it reaches a cell centre, one step at a time,
// so it reacts at once when walls move. In order of priority:
//   0. Escaping?                                                  Head for the exit (nothing else).
//   1. Standing on her route?                                     Step off it (give way).
//   2. Cooldown over, and a wall by it would lengthen her route?  Push that wall.
//   3. Otherwise:                                                 walk towards a cell beside her route.
//
// Its model has no skeleton, so it moves as one piece: a heavy bob as it walks, a lunge as it pushes.
class Minotaur {
public:
    PathWalker walker;
    float height = 1.8f;                            // world units, as drawn
    float modelYaw = 0.0f;                          // radians: change if the model doesn't face +Z
    float cooldownMin = 5.0f, cooldownMax = 9.0f;   // seconds between pushes

    void reset(const Maze& maze, glm::ivec2 cell, unsigned seed) {
        rng.seed(seed);
        walker.walkSpeed = 1.1f;     // a little quicker than Stella, so it can get out of her way
        walker.place(maze, cell, 0.0f);
        state = WALK;
        target = glm::ivec2(-1);
        cooldown = cooldownMin;
        escaping = false;
    }

    // Stella is out: stop the mischief and make for the exit itself, at a charge.
    void startEscape() {
        escaping = true;
        walker.walkSpeed = 1.5f;
    }

    bool hasEscaped() const { return walker.cell == exitOutside(); }

    void update(float dt, Maze& maze, const PathWalker& stella) {
        cooldown -= dt;
        if (state == PUSH) {
            pushTime += dt;
            // Turn to face the wall it's shoving, at the walker's usual turning speed.
            float diff = PathWalker::wrapAngle(pushYaw - walker.yaw);
            walker.yaw += glm::clamp(diff, -walker.turnSpeed * dt, walker.turnSpeed * dt);
            if (pushTime < pushLength) return;          // hold still while the wall swings
            state = WALK;
        }
        if (walker.arrived()) decide(maze, stella);
        walker.update(dt, maze);
    }

    // Where to draw it: the walker's position, plus a stomping bob and the push lunge.
    glm::vec3 drawPosition() const {
        glm::vec3 p = walker.position;
        // |sin| bounces once per footstep; 'distance' only grows while walking, so it stops when still.
        p.y += 0.04f * std::abs(std::sin(walker.distance * 3.0f));
        if (state == PUSH) {
            // sin over half a turn goes 0 -> 1 -> 0: lean in towards the wall, then back.
            float k = std::sin(glm::pi<float>() * std::min(1.0f, pushTime / pushLength));
            p += forward() * (0.25f * k);
        }
        return p;
    }

    float drawYawDegrees() const { return glm::degrees(walker.yaw - modelYaw); }

private:
    enum State { WALK, PUSH };
    State state = WALK;
    glm::ivec2 target{-1};          // the cell it's lurking towards; (-1, -1) = pick a new one
    float cooldown = 0.0f;
    float pushTime = 0.0f, pushLength = 1.0f;
    float pushYaw = 0.0f;
    bool escaping = false;
    std::mt19937 rng;

    static glm::ivec2 exitInside()  { return {Maze::N - 1, Maze::N - 1}; }
    static glm::ivec2 exitOutside() { return {Maze::N - 1, Maze::N}; }   // just beyond the gap

    using CellTest = std::function<bool(glm::ivec2)>;   // "is this cell a goal / blocked?"

    struct Move { glm::ivec2 corner; int fromDir, toDir; };

    glm::vec3 forward() const { return glm::vec3(std::sin(walker.yaw), 0.0f, std::cos(walker.yaw)); }

    static bool contains(const std::vector<glm::ivec2>& cells, glm::ivec2 c) {
        return std::find(cells.begin(), cells.end(), c) != cells.end();
    }

    void decide(Maze& maze, const PathWalker& stella) {
        if (escaping) { escapeStep(maze); return; }
        glm::ivec2 here = walker.cell;
        glm::ivec2 start;
        std::vector<glm::ivec2> route = stellaRoute(maze, stella, start);
        auto onRoute = [&](glm::ivec2 c) { return contains(route, c); };

        // Never step into her cell, the one she's walking into, or one a wall is swinging through.
        CellTest blockedHard = [&](glm::ivec2 c) {
            return c == stella.cell || c == stella.heading() || c == maze.busyCell();
        };

        // 1. Give way: the nearest cell off her route.
        if (onRoute(here)) {
            stepTowards(maze, here, [&](glm::ivec2 c) { return !onRoute(c); }, blockedHard);
            return;
        }

        // 2. Mischief.
        if (cooldown <= 0.0f && !route.empty() && tryPush(maze, stella, start, (int)route.size()))
            return;

        // 3. Lurk: walk towards a cell beside her route, without stepping onto it on the way.
        if (target.x < 0 || target == here || onRoute(target)) target = pickLurkSpot(route);
        CellTest blockedSoft = [&](glm::ivec2 c) { return blockedHard(c) || onRoute(c); };
        if (!stepTowards(maze, here, [&](glm::ivec2 c) { return c == target; }, blockedSoft))
            target = glm::ivec2(-1);   // can't get there from here: pick another spot next time
    }

    // Its own run: the shortest route through the maze as it is NOW, one cell at a time, then out
    // through the gap. Re-planning at every cell means a wall it pushed just before Stella got out
    // (and that may still be landing) is simply routed around.
    void escapeStep(const Maze& maze) {
        glm::ivec2 here = walker.cell;
        if (here == exitOutside()) return;                 // out: stand and wait for the next round
        glm::ivec2 next = exitOutside();
        if (here != exitInside()) {
            std::vector<glm::ivec2> route = maze.findPath(here, exitInside());
            if (route.size() < 2) return;                  // can't happen: canRotate keeps every cell connected
            next = route[1];
        }
        if (next == maze.busyCell()) return;               // a wall is still swinging through it: wait
        walker.follow({ here, next });
    }

    // Stella's route to the exit, from the cell she is walking into (or standing in). findPath
    // only works on cells inside the maze, so 'start' is moved inside if she isn't in yet.
    // Empty once she has left by the exit.
    static std::vector<glm::ivec2> stellaRoute(const Maze& maze, const PathWalker& stella, glm::ivec2& start) {
        start = stella.heading();
        if (!Maze::inside(start.x, start.y)) start = stella.cell;
        if (!Maze::inside(start.x, start.y)) {
            if (start.y >= 0) return {};          // outside on the exit side: she's finished
            start = glm::ivec2(0, 0);             // still outside the entrance: her route starts here
        }
        std::vector<glm::ivec2> route = maze.findPath(start, {Maze::N - 1, Maze::N - 1});
        // Count the cell she's leaving as hers too, so the minotaur doesn't step in behind her.
        if (Maze::inside(stella.cell.x, stella.cell.y) && !contains(route, stella.cell))
            route.insert(route.begin(), stella.cell);
        return route;
    }

    // Breadth-first search from 'from' to the NEAREST cell where isGoal() is true, never entering a
    // cell where isBlocked() is true. Same method as Maze::findPath, but the goal and the no-go
    // cells are passed in, so one search serves "give way", "go to the lurk spot", etc.
    // Returns the route (both ends included), or an empty list if no goal can be reached.
    static std::vector<glm::ivec2> search(const Maze& maze, glm::ivec2 from,
                                          const CellTest& isGoal, const CellTest& isBlocked) {
        const int N = Maze::N;
        glm::ivec2 prev[N][N];
        bool seen[N][N] = {};
        std::queue<glm::ivec2> q;
        q.push(from);
        seen[from.x][from.y] = true;

        while (!q.empty()) {
            glm::ivec2 cur = q.front(); q.pop();
            if (isGoal(cur)) {
                std::vector<glm::ivec2> path{ cur };
                while (cur != from) { cur = prev[cur.x][cur.y]; path.push_back(cur); }
                std::reverse(path.begin(), path.end());
                return path;
            }
            for (int d = 0; d < 4; d++) {
                glm::ivec2 nb = cur + Maze::step(d);
                if (maze.canMove(cur.x, cur.y, d) && !seen[nb.x][nb.y] && !isBlocked(nb)) {
                    seen[nb.x][nb.y] = true;
                    prev[nb.x][nb.y] = cur;
                    q.push(nb);
                }
            }
        }
        return {};
    }

    // Take ONE step along the route search() finds. Returns false if there's nowhere to go.
    bool stepTowards(const Maze& maze, glm::ivec2 here, const CellTest& isGoal, const CellTest& isBlocked) {
        std::vector<glm::ivec2> path = search(maze, here, isGoal, isBlocked);
        if (path.size() < 2) return false;
        walker.follow({ path[0], path[1] });
        return true;
    }

    // Try every rotation about the four corners of its own cell and push the wall that makes
    // Stella's route longest. Returns true if it pushed one.
    bool tryPush(Maze& maze, const PathWalker& stella, glm::ivec2 start, int routeLength) {
        if (maze.isSwinging()) return false;
        std::vector<glm::ivec2> keepClear{ stella.cell, stella.heading(), walker.cell, walker.heading() };
        const glm::ivec2 exit(Maze::N - 1, Maze::N - 1);
        const int turns[2] = { 1, 3 };           // to the next direction round, or the previous one

        Move best{};
        int bestLength = routeLength;            // only worth it if her route gets LONGER
        for (int dr = 0; dr <= 1; dr++)
            for (int dc = 0; dc <= 1; dc++) {
                glm::ivec2 corner = walker.cell + glm::ivec2(dr, dc);   // cell (r, c) has corners r..r+1, c..c+1
                for (int from = 0; from < 4; from++)
                    for (int turn : turns) {
                        int to = (from + turn) % 4;
                        if (!maze.canRotate(corner, from, to, keepClear)) continue;
                        int length = maze.routeLengthIfRotated(corner, from, to, start, exit);
                        if (length > bestLength) { bestLength = length; best = { corner, from, to }; }
                    }
            }
        if (bestLength == routeLength) return false;   // nothing makes it worse for her

        maze.startRotation(best.corner, best.fromDir, best.toDir);
        faceWall(maze, best);
        state = PUSH;
        pushTime = 0.0f;
        pushLength = maze.swingSeconds;
        cooldown = std::uniform_real_distribution<float>(cooldownMin, cooldownMax)(rng);
        return true;
    }

    // Aim at the middle of the wall it's about to shove (where the wall starts, before it swings).
    void faceWall(const Maze& maze, const Move& m) {
        glm::ivec2 s = Maze::step(m.fromDir);                       // (row, col) step = world (z, x)
        glm::vec3 corner(m.corner.y * maze.cell, 0.0f, m.corner.x * maze.cell);
        glm::vec3 middle = corner + glm::vec3((float)s.y, 0.0f, (float)s.x) * (maze.cell / 2.0f);
        glm::vec3 to = middle - walker.position;
        pushYaw = std::atan2(to.x, to.z);                           // same yaw convention as PathWalker
    }

    // A random cell beside Stella's route (sharing a side with one of its cells) but not on it:
    // a good place to wait for a wall worth pushing. If there are none (e.g. she has left the
    // maze), any cell off her route, so it just wanders.
    glm::ivec2 pickLurkSpot(const std::vector<glm::ivec2>& route) {
        std::vector<glm::ivec2> beside, others;
        for (int r = 0; r < Maze::N; r++)
            for (int c = 0; c < Maze::N; c++) {
                glm::ivec2 cell(r, c);
                if (contains(route, cell)) continue;
                bool touches = false;
                for (int d = 0; d < 4; d++)
                    if (contains(route, cell + Maze::step(d))) touches = true;
                (touches ? beside : others).push_back(cell);
            }
        const std::vector<glm::ivec2>& pool = beside.empty() ? others : beside;
        if (pool.empty()) return walker.cell;
        return pool[rng() % pool.size()];
    }
};
