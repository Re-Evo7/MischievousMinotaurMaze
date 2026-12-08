#pragma once
#include "Primitives.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <queue>
#include <random>
#include <vector>

// The maze is DATA: two arrays of "is there a wall here?" flags.
// The geometry is derived from that data each frame, so changing a flag changes the maze.
//
//   World layout (top-down, x goes right, z goes down the screen):
//
//        c=0   c=1       c=9
//     r=0 +-----+-----+ ... +-----+   <- horizontal line 0   (H[0][c])
//         | cell|     |     |     |   <- vertical lines V[0][0..10]
//     r=1 +-----+-----+ ... +-----+   <- horizontal line 1   (H[1][c])
//        ...
//    r=10 +-----+-----+ ... +-----+   <- horizontal line 10  (H[10][c])
//
//   H[r][c]: wall segment on horizontal line r, above column c. Runs along the X axis.  (11 x 10)
//   V[r][c]: wall segment on vertical line c, beside row r.    Runs along the Z axis.  (10 x 11)
class Maze {
public:
    static const int N = 10;        // N x N cells

    float cell = 2.0f;              // width of one cell, in world units
    float thickness = 0.2f;         // wall thickness
    float height = 2.5f;            // normal inner wall height
    float outerHeight = 3.4f;       // the boundary walls stand taller, like a fortress
    float tallHeight = 4.2f;        // occasional tall inner walls break up the skyline...
    float tallChance = 0.12f;       // ...this fraction of them
    float postSize = 0.30f;         // stone posts where walls meet, a little thicker than the walls
    float postExtra = 0.15f;        // and this much taller than the tallest wall they join

    glm::vec4 wallColor{0.55f, 0.52f, 0.47f, 1.0f};
    glm::vec4 postColor{0.51f, 0.48f, 0.43f, 1.0f};
    glm::vec4 tileA{0.42f, 0.38f, 0.32f, 1.0f};         // stone floor tiles, in a checkerboard
    glm::vec4 tileB{0.36f, 0.33f, 0.28f, 1.0f};
    glm::vec4 startColor{0.25f, 0.45f, 0.70f, 1.0f};    // explorer's entrance cell
    glm::vec4 exitColor{0.75f, 0.60f, 0.20f, 1.0f};     // exit cell

    // Textures (0 = none, and the plain colours above are used). When one is set, the texture
    // gives the colour, multiplied by a near-white tint, so the colours above would darken it.
    GLuint floorTex = 0, wallTex = 0, postTex = 0;
    float floorRepeat = 2.0f, wallRepeat = 2.0f, postRepeat = 1.0f;   // world units one copy covers
    glm::vec4 startTint{0.60f, 0.75f, 1.00f, 1.0f};     // entrance / exit cells, when textured
    glm::vec4 exitTint{1.00f, 0.85f, 0.50f, 1.0f};

    bool H[N + 1][N] = {};          // all false to start
    bool V[N][N + 1] = {};
    float Hh[N + 1][N] = {};        // height of each wall segment (used only where the flag is set)
    float Vh[N][N + 1] = {};

    // Walls that must never rotate (a torch or ladder is fixed to them), and cells no wall may
    // swing through (a ladder stands in them). Props::layout() sets these; generate() clears them.
    bool lockedH[N + 1][N] = {};
    bool lockedV[N][N + 1] = {};
    bool lockedCell[N][N] = {};

    // Call after OpenGL is ready (the cube mesh uploads to the GPU).
    Maze(unsigned seed = 42) : cube(makeCube()) { generate(seed); }

    // Recursive backtracker: start with every wall up, then wander from cell to cell
    // knocking down the wall between them. Every cell gets visited exactly once, so the
    // result is a "perfect" maze: exactly one route between any two cells (always solvable).
    // Same seed -> same maze, which keeps screenshots and testing repeatable.
    void generate(unsigned seed) {
        for (int r = 0; r <= N; r++) for (int c = 0; c < N; c++) { H[r][c] = true; lockedH[r][c] = false; }
        for (int r = 0; r < N; r++) for (int c = 0; c <= N; c++) { V[r][c] = true; lockedV[r][c] = false; }
        for (int r = 0; r < N; r++) for (int c = 0; c < N; c++) lockedCell[r][c] = false;
        swing = Swing();            // a wall still swinging in the old maze must not land in the new one

        std::mt19937 rng(seed);
        bool visited[N][N] = {};
        std::vector<glm::ivec2> stack{ {0, 0} };   // (row, col)
        visited[0][0] = true;

        while (!stack.empty()) {
            glm::ivec2 cur = stack.back();
            int choices[4], n = 0;                // directions leading to unvisited neighbours
            for (int d = 0; d < 4; d++) {
                glm::ivec2 nb = cur + step(d);
                if (inside(nb.x, nb.y) && !visited[nb.x][nb.y]) choices[n++] = d;
            }
            if (n == 0) { stack.pop_back(); continue; }   // dead end: backtrack

            int d = choices[rng() % n];
            setWall(cur.x, cur.y, d, false);
            glm::ivec2 nb = cur + step(d);
            visited[nb.x][nb.y] = true;
            stack.push_back(nb);
        }

        V[0][0] = false;            // entrance: a gap in the left wall, first row
        V[N - 1][N] = false;        // exit: a gap in the right wall, last row

        // Heights: boundary walls tall, inner walls normal with the odd tall one.
        // Every segment gets a height (even ones with no wall), so a wall that appears later has one.
        std::uniform_real_distribution<float> chance(0.0f, 1.0f);
        for (int r = 0; r <= N; r++)
            for (int c = 0; c < N; c++)
                Hh[r][c] = (r == 0 || r == N) ? outerHeight : (chance(rng) < tallChance ? tallHeight : height);
        for (int r = 0; r < N; r++)
            for (int c = 0; c <= N; c++)
                Vh[r][c] = (c == 0 || c == N) ? outerHeight : (chance(rng) < tallChance ? tallHeight : height);
    }

    // Directions, as (row, col) steps: 0 = north (-z), 1 = east (+x), 2 = south (+z), 3 = west (-x).
    enum Dir { NORTH, EAST, SOUTH, WEST };
    static glm::ivec2 step(int d) {
        static const int dr[4] = { -1, 0, 1, 0 }, dc[4] = { 0, 1, 0, -1 };
        return glm::ivec2(dr[d], dc[d]);
    }

    static bool inside(int row, int col) { return row >= 0 && row < N && col >= 0 && col < N; }

    // The wall on side 'd' of cell (row, col). Neighbouring cells share the same flag,
    // so the north wall of one cell IS the south wall of the cell above it.
    bool& wall(int row, int col, int d) {
        switch (d) {
            case NORTH: return H[row][col];
            case SOUTH: return H[row + 1][col];
            case WEST:  return V[row][col];
            default:    return V[row][col + 1];
        }
    }
    bool wall(int row, int col, int d) const {
    switch (d) {
        case NORTH: return H[row][col];
        case SOUTH: return H[row + 1][col];
        case WEST:  return V[row][col];
        default:    return V[row][col + 1];
        }
    }
    bool hasWall(int row, int col, int d) const { return wall(row, col, d); }
    void setWall(int row, int col, int d, bool on) { wall(row, col, d) = on; }

    // Stop the wall on side 'd' of cell (row, col) from ever rotating (something is fixed to it).
    // Same mapping as wall(), but into the lock arrays.
    void lockWall(int row, int col, int d) {
        switch (d) {
            case NORTH: lockedH[row][col] = true; break;
            case SOUTH: lockedH[row + 1][col] = true; break;
            case WEST:  lockedV[row][col] = true; break;
            default:    lockedV[row][col + 1] = true; break;
        }
    }

    bool canMove(int row, int col, int d) const {
        glm::ivec2 nb = glm::ivec2(row, col) + step(d);
        return inside(nb.x, nb.y) && !hasWall(row, col, d);
    }

    // ---- Rotating walls ---------------------------------------------------------------------
    // A rotation swings one wall 90 degrees about a grid CORNER. Corner (r, c) is the point at
    // world (c*cell, 0, r*cell), so r and c each run 0..N. Up to four wall slots meet there:
    //
    //                 NORTH = V[r-1][c]
    //                       |
    //        cell (r-1,c-1) |  cell (r-1,c)
    //  WEST = H[r][c-1] ----+---- EAST = H[r][c]
    //        cell (r,c-1)   |  cell (r,c)
    //                       |
    //                 SOUTH = V[r][c]
    //
    // A rotation moves the wall from the slot in 'fromDir' to the slot in 'toDir' (a neighbouring
    // direction), sweeping through the one cell between them.

    // One wall slot: H[r][c] if 'horizontal', otherwise V[r][c]. It names the same position in
    // H/V, Hh/Vh and lockedH/lockedV, so the index maths below is written only once.
    struct Slot { bool horizontal; int r, c; };

    // The slot that runs from 'corner' in direction 'dir'. Returns false if it's off the grid
    // (e.g. NORTH from a corner on row 0).
    static bool armSlot(glm::ivec2 corner, int dir, Slot& out) {
        int r = corner.x, c = corner.y;
        switch (dir) {
            case NORTH: out = { false, r - 1, c }; break;
            case SOUTH: out = { false, r,     c }; break;
            case WEST:  out = { true,  r, c - 1 }; break;
            default:    out = { true,  r, c     }; break;   // EAST
        }
        int rows = out.horizontal ? N + 1 : N;   // H is (N+1) x N, V is N x (N+1)
        int cols = out.horizontal ? N : N + 1;
        return out.r >= 0 && out.r < rows && out.c >= 0 && out.c < cols;
    }

    bool& flag(const Slot& s)        { return s.horizontal ? H[s.r][s.c] : V[s.r][s.c]; }
    float& slotHeight(const Slot& s) { return s.horizontal ? Hh[s.r][s.c] : Vh[s.r][s.c]; }
    bool isLocked(const Slot& s) const { return s.horizontal ? lockedH[s.r][s.c] : lockedV[s.r][s.c]; }
    static bool onBoundary(const Slot& s) { return s.horizontal ? (s.r == 0 || s.r == N) : (s.c == 0 || s.c == N); }

    // The cell a wall sweeps through when it swings from 'fromDir' to 'toDir' (read off the
    // diagram above): one row up if either arm points NORTH, one column left if either points WEST.
    // Only meaningful when the two directions are neighbours.
    static glm::ivec2 sweptCell(glm::ivec2 corner, int fromDir, int toDir) {
        bool north = (fromDir == NORTH || toDir == NORTH);
        bool west  = (fromDir == WEST  || toDir == WEST);
        return corner - glm::ivec2(north ? 1 : 0, west ? 1 : 0);
    }

    // Can every cell be reached from the entrance cell? A flood fill: the same idea as findPath,
    // but it only counts the cells reached instead of remembering a route.
    bool allConnected() const {
        bool seen[N][N] = {};
        std::vector<glm::ivec2> todo{ {0, 0} };
        seen[0][0] = true;
        int reached = 1;
        while (!todo.empty()) {
            glm::ivec2 cur = todo.back();
            todo.pop_back();
            for (int d = 0; d < 4; d++) {
                glm::ivec2 nb = cur + step(d);
                if (canMove(cur.x, cur.y, d) && !seen[nb.x][nb.y]) {
                    seen[nb.x][nb.y] = true;
                    reached++;
                    todo.push_back(nb);
                }
            }
        }
        return reached == N * N;
    }

    // Would swinging the wall at 'corner' from 'fromDir' to 'toDir' be allowed? Changes nothing
    // (it tries the move and undoes it, which is why it can't be const).
    // 'keepClear': cells nobody may swing a wall through (where the explorer and minotaur are).
    bool canRotate(glm::ivec2 corner, int fromDir, int toDir, const std::vector<glm::ivec2>& keepClear) {
        int turn = (toDir - fromDir + 4) % 4;
        if (turn != 1 && turn != 3) return false;                       // must be a quarter turn
        if (swing.active) return false;                                 // one swinging wall at a time

        Slot from, to;
        if (!armSlot(corner, fromDir, from) || !armSlot(corner, toDir, to)) return false;   // off the grid
        if (!flag(from) || flag(to)) return false;                      // nothing to move, or no room
        if (onBoundary(from) || onBoundary(to)) return false;           // also protects the entrance and exit gaps
        if (isLocked(from) || isLocked(to)) return false;               // a torch or ladder is fixed there

        // Both slots are inner ones (checked above), so the corner is an inner corner and the
        // swept cell is always inside the maze: safe to use as an array index.
        glm::ivec2 swept = sweptCell(corner, fromDir, toDir);
        if (lockedCell[swept.x][swept.y]) return false;
        if (std::find(keepClear.begin(), keepClear.end(), swept) != keepClear.end()) return false;

        // Try it, test, undo. One wall removed + one added keeps the number of openings the same,
        // so if every cell is still connected the maze is still "perfect" (exactly one route
        // between any two cells), and the exit can always be reached from wherever anyone stands.
        flag(from) = false; flag(to) = true;
        bool ok = allConnected();
        flag(from) = true;  flag(to) = false;
        return ok;
    }

    // How many cells long the shortest route from 'a' to 'b' would be if this wall were rotated.
    // Tries the move and undoes it, like canRotate(). Only call it for a rotation canRotate() allowed.
    int routeLengthIfRotated(glm::ivec2 corner, int fromDir, int toDir, glm::ivec2 a, glm::ivec2 b) {
        Slot from, to;
        if (!armSlot(corner, fromDir, from) || !armSlot(corner, toDir, to)) return 0;
        flag(from) = false; flag(to) = true;
        int length = (int)findPath(a, b).size();
        flag(from) = true;  flag(to) = false;
        return length;
    }

    // ---- Animated rotation ------------------------------------------------------------------
    // While a wall swings it is in neither H nor V: it lives in 'swing', and draw() draws it from
    // there. Its old flag goes off when it starts; its new flag comes on when it lands.
    struct Swing {
        bool active = false;
        glm::ivec2 corner{0};
        int fromDir = 0, toDir = 0;
        float t = 0.0f;              // 0 = just started, 1 = landed
        float wallHeight = 0.0f;
    };
    Swing swing;
    float swingSeconds = 1.2f;       // how long one quarter turn takes

    // Start swinging a wall. Only call this after canRotate() has said yes.
    void startRotation(glm::ivec2 corner, int fromDir, int toDir) {
        Slot from;
        if (swing.active || !armSlot(corner, fromDir, from)) return;
        swing = { true, corner, fromDir, toDir, 0.0f, slotHeight(from) };
        flag(from) = false;
    }

    // Advance the swing; lands the wall in its new slot once it has turned all the way.
    void updateRotation(float dt) {
        if (!swing.active) return;
        swing.t += dt / swingSeconds;
        if (swing.t < 1.0f) return;
        Slot to;
        armSlot(swing.corner, swing.toDir, to);
        flag(to) = true;
        slotHeight(to) = swing.wallHeight;
        swing.active = false;
    }

    bool isSwinging() const { return swing.active; }

    // The cell the swinging wall is passing through, or (-1, -1) when nothing is swinging.
    // Characters must not step into it.
    glm::ivec2 busyCell() const {
        return swing.active ? sweptCell(swing.corner, swing.fromDir, swing.toDir) : glm::ivec2(-1);
    }

    // Model matrix for the swinging wall. Read right to left: stretch the unit cube into a wall
    // lying along +X, slide it out so its near end sits on the origin, turn it about the vertical
    // axis, then move that end to the corner post (lifted by half its height to stand on the floor).
    glm::mat4 swingMatrix() const {
        // rotate() by a positive angle about +Y turns +X towards -Z (north), so the directions sit
        // at EAST = 0, NORTH = 90, WEST = 180, SOUTH = -90 degrees: 90 * (1 - dir).
        float fromAngle = 90.0f * (1 - swing.fromDir);
        // Step from the start angle by +-90 rather than using the end direction's own angle,
        // otherwise WEST (180) -> NORTH would interpolate the long way round.
        int turn = (swing.toDir - swing.fromDir + 4) % 4;      // 1: N->E->S->W order, 3: the reverse
        float toAngle = fromAngle + (turn == 1 ? -90.0f : 90.0f);
        float e = swing.t * swing.t * (3.0f - 2.0f * swing.t);   // smoothstep: starts and stops gently
        float angle = glm::mix(fromAngle, toAngle, e);

        glm::vec3 pivot(swing.corner.y * cell, swing.wallHeight / 2.0f, swing.corner.x * cell);
        glm::mat4 M = glm::translate(glm::mat4(1.0f), pivot);
        M = glm::rotate(M, glm::radians(angle), glm::vec3(0, 1, 0));
        M = glm::translate(M, glm::vec3(cell / 2.0f, 0.0f, 0.0f));
        return glm::scale(M, swingSize());
    }

    // Same size as a resting wall (length cell + thickness), so it matches exactly at t = 0 and 1.
    glm::vec3 swingSize() const { return glm::vec3(cell + thickness, swing.wallHeight, thickness); }


    // Breadth-first search: the shortest list of cells from 'from' to 'to' (both included),
    // or an empty list if the walls block every route. The minotaur can use this both to
    // check "is the explorer's goal still reachable?" and to plan its own walk.
    std::vector<glm::ivec2> findPath(glm::ivec2 from, glm::ivec2 to) const {
        glm::ivec2 prev[N][N];
        bool seen[N][N] = {};
        std::queue<glm::ivec2> q;
        q.push(from);
        seen[from.x][from.y] = true;

        while (!q.empty()) {
            glm::ivec2 cur = q.front(); q.pop();
            if (cur == to) {
                std::vector<glm::ivec2> path{ cur };
                while (cur != from) { cur = prev[cur.x][cur.y]; path.push_back(cur); }
                std::reverse(path.begin(), path.end());
                return path;
            }
            for (int d = 0; d < 4; d++) {
                glm::ivec2 nb = cur + step(d);
                if (canMove(cur.x, cur.y, d) && !seen[nb.x][nb.y]) {
                    seen[nb.x][nb.y] = true;
                    prev[nb.x][nb.y] = cur;
                    q.push(nb);
                }
            }
        }
        return {};
    }

    bool isSolvable() const { return !findPath({0, 0}, {N - 1, N - 1}).empty(); }

    // A random cell at least 'minSteps' moves away (walking through the maze, not as the crow
    // flies) from both the entrance and the exit, so the minotaur neither blocks the explorer
    // at the start/finish nor gets boxed into a corner. If no cell qualifies, falls back to
    // the cell whose nearer end is furthest away. Seeded, so the same maze gives the same spawn.
    glm::ivec2 pickSpawn(unsigned seed, int minSteps = 5) const {
        const glm::ivec2 entrance(0, 0), exit(N - 1, N - 1);
        std::vector<glm::ivec2> candidates;
        glm::ivec2 best = entrance;
        int bestDist = -1;

        for (int r = 0; r < N; r++)
            for (int c = 0; c < N; c++) {
                // findPath includes both ends, so the number of steps is size - 1.
                int toEntrance = (int)findPath(entrance, {r, c}).size() - 1;
                int toExit     = (int)findPath({r, c}, exit).size() - 1;
                int nearer = std::min(toEntrance, toExit);
                if (nearer >= minSteps) candidates.push_back({r, c});
                if (nearer > bestDist) { bestDist = nearer; best = {r, c}; }
            }

        if (candidates.empty()) return best;
        std::mt19937 rng(seed);
        return candidates[rng() % candidates.size()];
    }

    // World position of the centre of cell (row, col), standing on the floor (y = 0).
    glm::vec3 cellCenter(int row, int col) const {
        return glm::vec3((col + 0.5f) * cell, 0.0f, (row + 0.5f) * cell);
    }

    // Total side length of the maze in world units.
    float worldSize() const { return N * cell; }

    // 'program' must already be in use and have its view/projection/light uniforms set.
    void draw(GLuint program) const {
        GLint locModel  = glGetUniformLocation(program, "model");
        GLint locNormal = glGetUniformLocation(program, "normalMat");
        GLint locColor  = glGetUniformLocation(program, "color");
        GLint locUseTex = glGetUniformLocation(program, "useTex");
        GLint locBoxUV  = glGetUniformLocation(program, "boxUV");
        GLint locSize   = glGetUniformLocation(program, "boxSize");
        GLint locRepeat = glGetUniformLocation(program, "texRepeat");
        glUniform1i(locBoxUV, 1);    // UVs from each box's size, so textures aren't stretched

        // What the next boxes are drawn with: a texture repeating every 'repeat' world units,
        // or (tex == 0) no texture, so the plain colour passed in shows.
        auto useTexture = [&](GLuint tex, float repeat) {
            glUniform1i(locUseTex, tex != 0);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, tex);
            glUniform1f(locRepeat, repeat);
        };
        // White when textured (the texture supplies the colour), the plain colour otherwise.
        auto shade = [](GLuint tex, const glm::vec4& plain) { return tex ? glm::vec4(1.0f) : plain; };

        // One cube, drawn many times with different model matrices. 'size' must match the scale
        // inside M; the vertex shader uses it to make the UVs.
        auto drawMatrix = [&](const glm::mat4& M, const glm::vec3& size, const glm::vec4& color) {
            glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(M));
            glUniformMatrix3fv(locNormal, 1, GL_FALSE,
                               glm::value_ptr(glm::mat3(glm::transpose(glm::inverse(M)))));
            glUniform4fv(locColor, 1, glm::value_ptr(color));
            glUniform3fv(locSize, 1, glm::value_ptr(size));
            cube.draw();
        };
        // The usual case: translate to 'center', then stretch to 'size'.
        auto drawBox = [&](const glm::vec3& center, const glm::vec3& size, const glm::vec4& color) {
            glm::mat4 M = glm::translate(glm::mat4(1.0f), center);
            drawMatrix(glm::scale(M, size), size, color);
        };

        // (The ground around the maze is the floating island, drawn separately.)

        // One floor tile per cell, top surface at y = 0, so the 10x10 grid is visible.
        // Textured, a faint checkerboard tint still shows the grid.
        useTexture(floorTex, floorRepeat);
        for (int r = 0; r < N; r++)
            for (int c = 0; c < N; c++) {
                bool even = (r + c) % 2 == 0;
                glm::vec4 col = floorTex ? glm::vec4(glm::vec3(even ? 1.0f : 0.88f), 1.0f) : (even ? tileA : tileB);
                if (r == 0 && c == 0)         col = floorTex ? startTint : startColor;
                if (r == N - 1 && c == N - 1) col = floorTex ? exitTint : exitColor;
                drawBox(cellCenter(r, c) - glm::vec3(0.0f, 0.05f, 0.0f),
                        glm::vec3(cell, 0.1f, cell), col);
            }

        useTexture(wallTex, wallRepeat);
        glm::vec4 wallCol = shade(wallTex, wallColor);

        // Each wall is the unit cube, stretched and moved. +thickness on the length fills the corners.
        float len = cell + thickness;
        for (int r = 0; r <= N; r++)
            for (int c = 0; c < N; c++)
                if (H[r][c])
                    drawBox(glm::vec3((c + 0.5f) * cell, Hh[r][c] / 2.0f, r * cell),
                            glm::vec3(len, Hh[r][c], thickness), wallCol);

        for (int r = 0; r < N; r++)
            for (int c = 0; c <= N; c++)
                if (V[r][c])
                    drawBox(glm::vec3(c * cell, Vh[r][c] / 2.0f, (r + 0.5f) * cell),
                            glm::vec3(thickness, Vh[r][c], len), wallCol);

        if (swing.active) drawMatrix(swingMatrix(), swingSize(), wallCol);

        useTexture(postTex, postRepeat);
        glm::vec4 postCol = shade(postTex, postColor);

        // A post at every grid corner that has a wall touching it, standing a little proud of
        // the tallest one. Hides the steps where walls of different heights meet.
        for (int r = 0; r <= N; r++)
            for (int c = 0; c <= N; c++) {
                float top = 0.0f;
                if (c > 0 && H[r][c - 1]) top = std::max(top, Hh[r][c - 1]);   // wall to the west
                if (c < N && H[r][c])     top = std::max(top, Hh[r][c]);       // wall to the east
                if (r > 0 && V[r - 1][c]) top = std::max(top, Vh[r - 1][c]);   // wall to the north
                if (r < N && V[r][c])     top = std::max(top, Vh[r][c]);       // wall to the south
                if (swing.active && swing.corner == glm::ivec2(r, c))
                    top = std::max(top, swing.wallHeight);                     // keep the pivot post
                if (top == 0.0f) continue;
                float h = top + postExtra;
                drawBox(glm::vec3(c * cell, h / 2.0f, r * cell), glm::vec3(postSize, h, postSize), postCol);
            }

        glUniform1i(locBoxUV, 0);    // everything else (models, island) uses its own UVs
        glUniform1i(locUseTex, 0);
    }

private:
    Mesh cube;
};