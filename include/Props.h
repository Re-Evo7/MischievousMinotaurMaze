#pragma once
#include "Model.h"
#include "Maze.h"
#include "FloatingIsland.h"
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <vector>

// Set dressing: wall torches, ladders leaning on walls, and trees on the island.
// Placement is derived from the maze (where the walls are, which cells the explorer's route
// uses), so call layout() again whenever the maze changes.
class Props {
public:
    Props(const std::string& assetDir)
        : torch(assetDir + "/torch/scene.gltf"),
          ladder(assetDir + "/wooden_ladder/scene.gltf"),
          trees(assetDir + "/oak_trees/scene.gltf") {
        // The tree file holds three trees on top of each other; draw them one at a time.
        const char* names[3] = { "treelarge", "Treemedium", "Treesmall" };
        for (int i = 0; i < 3; i++) treeNode[i] = trees.findNode(names[i]);
    }

    void layout(Maze& maze, const FloatingIsland& island, unsigned seed) {
        placed.clear();
        torchLights.clear();
        std::mt19937 rng(seed);
        placeTorches(maze, rng);
        placeLadders(maze, rng);
        placeTrees(maze, island, rng);
    }

    void draw(GLuint program, float time) const {
        GLint locScale = glGetUniformLocation(program, "emissiveScale");
        for (size_t i = 0; i < placed.size(); i++) {
            const Placed& p = placed[i];
            // Torch flames glow brighter and dimmer, in step with the light they cast.
            glUniform1f(locScale, p.light >= 0 ? flicker(p.light, time) : 1.0f);

            glm::mat4 M = glm::translate(glm::mat4(1.0f), p.pos);
            M = glm::rotate(M, p.yaw, glm::vec3(0, 1, 0));
            M = glm::scale(M, glm::vec3(p.scale));
            M = glm::translate(M, -p.anchor);
            p.model->draw(program, M, p.subtree);
        }
        glUniform1f(locScale, 1.0f);
    }

    // World position of each torch's flame, where its point light sits.
    const std::vector<glm::vec3>& lights() const { return torchLights; }

    // Torch k's brightness at 'time', between 0.7 and 1.0: two waves at unrelated speeds multiplied
    // together, so the pattern never visibly repeats, and offset by k so torches flicker out of step.
    // Used for both the flame's glow and its light, so the two pulse together.
    static float flicker(int k, float time) {
        return 0.85f + 0.15f * std::sin(time * 13.0f + k) * std::sin(time * 7.3f + 2.0f * k);
    }

private:
    Model torch, ladder, trees;
    int treeNode[3] = { -1, -1, -1 };

    struct Placed {
        const Model* model;
        int subtree;          // which part of the model to draw (-1 = all of it)
        glm::vec3 anchor;     // the point of the model (in its own space) that lands on 'pos'
        float scale;
        glm::vec3 pos;
        float yaw;            // radians; turns the model's +Z towards (sin yaw, 0, cos yaw)
        int light = -1;       // torches: index into torchLights (and flicker); -1 for everything else
    };
    std::vector<Placed> placed;
    std::vector<glm::vec3> torchLights;

    // Where the point 'frac' of a placed model's bounding box ends up in the world, e.g.
    // (0.5, 1, 0.5) = top centre. The same steps as draw(): shift by -anchor, scale, turn, move.
    glm::vec3 pointOf(const Placed& p, glm::vec3 frac) const {
        glm::vec3 lo, hi;
        p.model->bounds(p.subtree, lo, hi);
        glm::vec3 local = (lo + (hi - lo) * frac - p.anchor) * p.scale;
        float s = std::sin(p.yaw), c = std::cos(p.yaw);
        // Turning about Y by 'yaw' (what glm::rotate does in draw()), written out.
        return p.pos + glm::vec3(c * local.x + s * local.z, local.y, -s * local.x + c * local.z);
    }

    // Record the torch just placed as a light, at its flame (near the top, centred over the cup).
    void addTorchLight() {
        placed.back().light = (int)torchLights.size();
        torchLights.push_back(pointOf(placed.back(), glm::vec3(0.5f, 0.9f, 0.5f)));
    }

    // World direction of each Maze::Dir.
    static glm::vec3 dirVec(int d) {
        static const glm::vec3 v[4] = { {0, 0, -1}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0} };
        return v[d];
    }

    static float wallHeight(const Maze& m, int r, int c, int d) {
        switch (d) {
            case Maze::NORTH: return m.Hh[r][c];
            case Maze::SOUTH: return m.Hh[r + 1][c];
            case Maze::WEST:  return m.Vh[r][c];
            default:          return m.Vh[r][c + 1];
        }
    }

    // Put the model's 'anchor' at 'pos', sized so that the part is 'height' tall, with its +Z
    // pointing along 'facing'.
    void put(const Model& model, int subtree, glm::vec3 anchorFrac, glm::vec3 pos, float height, glm::vec3 facing) {
        glm::vec3 lo, hi;
        model.bounds(subtree, lo, hi);
        Placed p;
        p.model = &model;
        p.subtree = subtree;
        p.anchor = lo + (hi - lo) * anchorFrac;   // e.g. (0.5, 0, 0.5) = centre of the base
        p.scale = height / (hi.y - lo.y);
        p.pos = pos;
        p.yaw = std::atan2(facing.x, facing.z);
        placed.push_back(p);
    }

    // A point on the inside face of the wall on side 'd' of cell (r, c).
    static glm::vec3 wallFace(const Maze& m, int r, int c, int d) {
        return m.cellCenter(r, c) + dirVec(d) * (m.cell / 2.0f - m.thickness / 2.0f);
    }

    void placeTorches(Maze& maze, std::mt19937& rng) {
        const float height = 0.75f, mount = 1.25f;   // size, and height of its base off the floor
        // The torch's bracket is at the back (-Z) of the model; it sticks out along +Z.
        const glm::vec3 back(0.5f, 0.0f, 0.0f);

        // One either side of the way in and out, on the outside of the boundary wall.
        // (No lock needed: boundary walls never rotate.)
        put(torch, -1, back, wallFace(maze, 1, 0, Maze::WEST) + glm::vec3(-maze.thickness, -mount, 0.0f),
            height, dirVec(Maze::WEST));
        addTorchLight();
        put(torch, -1, back, wallFace(maze, Maze::N - 2, Maze::N - 1, Maze::EAST) + glm::vec3(maze.thickness, mount, 0.0f),
            height, dirVec(Maze::EAST));
        addTorchLight();

        // Inside: walls in random order, keeping torches at least 3 cells apart.
        std::vector<glm::ivec3> spots;   // (row, col, dir)
        for (int r = 0; r < Maze::N; r++)
            for (int c = 0; c < Maze::N; c++)
                for (int d = 0; d < 4; d++)
                    if (maze.hasWall(r, c, d)) spots.push_back({r, c, d});
        std::shuffle(spots.begin(), spots.end(), rng);

        std::vector<glm::ivec2> used;
        for (const glm::ivec3& s : spots) {
            if (used.size() >= 16) break;
            bool crowded = false;
            for (const glm::ivec2& u : used)
                if (std::abs(u.x - s.x) + std::abs(u.y - s.y) < 3) { crowded = true; break; }
            if (crowded) continue;
            used.push_back({s.x, s.y});
            put(torch, -1, back, wallFace(maze, s.x, s.y, s.z) + glm::vec3(0.0f, mount, 0.0f),
                height, -dirVec(s.z));
            addTorchLight();
            maze.lockWall(s.x, s.y, s.z);    // the torch hangs here, so this wall stays put
        }
    }

    void placeLadders(Maze& maze, std::mt19937& rng) {
        // The ladder's top rests against the wall at its back (-Z); its feet stand out along +Z.
        const glm::vec3 topBack(0.5f, 0.0f, 0.0f);

        // Only in dead ends the explorer never walks through, so she can't walk into one.
        std::vector<glm::ivec2> route = maze.findPath({0, 0}, {Maze::N - 1, Maze::N - 1});
        auto onRoute = [&](int r, int c) {
            return std::find(route.begin(), route.end(), glm::ivec2(r, c)) != route.end();
        };

        struct Spot { int r, c, d; float h; };
        std::vector<Spot> spots;
        for (int r = 0; r < Maze::N; r++)
            for (int c = 0; c < Maze::N; c++) {
                int walls = 0;
                for (int d = 0; d < 4; d++) walls += maze.hasWall(r, c, d);
                if (walls != 3 || onRoute(r, c)) continue;
                // Lean on the wall facing the opening, the one you see as you walk in.
                for (int d = 0; d < 4; d++)
                    if (!maze.hasWall(r, c, d)) spots.push_back({r, c, (d + 2) % 4, wallHeight(maze, r, c, (d + 2) % 4)});
            }
        std::shuffle(spots.begin(), spots.end(), rng);
        std::stable_sort(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) { return a.h > b.h; });   // tall walls first

        for (size_t i = 0; i < spots.size() && i < 4; i++) {
            const Spot& s = spots[i];
            put(ladder, -1, topBack, wallFace(maze, s.r, s.c, s.d), s.h * 0.9f, -dirVec(s.d));
            maze.lockWall(s.r, s.c, s.d);        // the wall it leans on stays put...
            maze.lockedCell[s.r][s.c] = true;    // ...and no wall swings through its feet
        }

        // Two against the outside of the boundary wall, as if someone tried to climb in.
        float outside = maze.thickness / 2.0f;
        put(ladder, -1, topBack, maze.cellCenter(0, 6) + glm::vec3(0.0f, 0.0f, -maze.cell / 2.0f - outside),
            maze.outerHeight * 0.9f, dirVec(Maze::NORTH));
        put(ladder, -1, topBack, maze.cellCenter(Maze::N - 1, 3) + glm::vec3(0.0f, 0.0f, maze.cell / 2.0f + outside),
            maze.outerHeight * 0.9f, dirVec(Maze::SOUTH));
    }

    void placeTrees(const Maze& maze, const FloatingIsland& island, std::mt19937& rng) {
        if (treeNode[0] < 0) return;
        auto rnd = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); };
        const glm::vec3 base(0.5f, 0.0f, 0.5f);
        const float sizes[3] = { 4.6f, 3.7f, 2.7f };   // large, medium, small

        glm::vec3 c = island.getCenter();
        // Keep the approaches to the entrance and exit clear.
        glm::vec3 keepClear[2] = { maze.cellCenter(0, -2), maze.cellCenter(Maze::N - 1, Maze::N + 1) };

        std::vector<glm::vec3> trunks;
        for (int attempt = 0; attempt < 400 && trunks.size() < 18; attempt++) {
            float th = rnd(0.0f, 2.0f * glm::pi<float>());
            float r = rnd(island.getFlatHalf(), island.edgeRadius(th) - 1.5f);
            glm::vec3 p = c + glm::vec3(std::cos(th) * r, 0.0f, std::sin(th) * r);

            // Off the flat square around the maze, apart from each other, away from the doors.
            if (std::max(std::abs(p.x - c.x), std::abs(p.z - c.z)) < island.getFlatHalf() + 0.5f) continue;
            bool bad = false;
            for (const glm::vec3& t : trunks) if (glm::distance(t, p) < 3.0f) bad = true;
            for (const glm::vec3& k : keepClear) if (glm::distance(k, p) < 4.0f) bad = true;
            if (bad) continue;

            p.y = island.groundHeight(p.x, p.z) - 0.05f;   // sink the base a touch into the ground
            trunks.push_back(p);
            int kind = (int)(rng() % 3);
            float yaw = rnd(0.0f, 2.0f * glm::pi<float>());
            put(trees, treeNode[kind], base, p, sizes[kind] * rnd(0.85f, 1.15f), glm::vec3(std::sin(yaw), 0.0f, std::cos(yaw)));
        }
    }

};
