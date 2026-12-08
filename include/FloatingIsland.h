#pragma once
#include "Model.h"   // Mesh, Vertex
#include "Maze.h"
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cmath>
#include <map>
#include <random>
#include <vector>

// Smooth random numbers for shaping terrain. value() blends random values on a grid, so nearby
// points get similar heights; fbm() adds several layers of it, from broad shapes to fine detail.
namespace noise {
    inline float hash(int x, int y, int seed) {
        unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + (unsigned)seed * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        h ^= h >> 16;
        return (h & 0xffffff) / float(0xffffff) * 2.0f - 1.0f;   // -1 .. 1
    }

    inline float value(float x, float y, int seed) {
        int xi = (int)std::floor(x), yi = (int)std::floor(y);
        float fx = x - xi, fy = y - yi;
        float u = fx * fx * (3.0f - 2.0f * fx), v = fy * fy * (3.0f - 2.0f * fy);   // smooth the blend
        float a = hash(xi, yi, seed),     b = hash(xi + 1, yi, seed);
        float c = hash(xi, yi + 1, seed), d = hash(xi + 1, yi + 1, seed);
        return glm::mix(glm::mix(a, b, u), glm::mix(c, d, u), v);
    }

    inline float fbm(float x, float y, int seed, int octaves = 4) {
        float sum = 0.0f, amp = 0.5f, total = 0.0f;
        for (int i = 0; i < octaves; i++) {
            sum += amp * value(x, y, seed + i * 17);
            total += amp;
            x *= 2.0f; y *= 2.0f; amp *= 0.5f;
        }
        return sum / total;   // stays roughly within -1 .. 1
    }
}

// The terrain: the maze sits on a floating island, a flat grassy top that rolls into low hills
// near the edge, with a rocky underside tapering to a jagged point far below. Broken-off rocks
// drift around it. Everything is generated here, so the island always fits the maze.
//
// Drawn with styleMode 2, where the fragment shader colours by surface direction: grass on
// surfaces facing up, layered rock on steep and downward-facing ones.
class FloatingIsland {
public:
    explicit FloatingIsland(const Maze& maze, unsigned seed = 7)
        : center(maze.worldSize() / 2.0f, 0.0f, maze.worldSize() / 2.0f),
          flatHalf(maze.worldSize() / 2.0f + 2.5f),
          baseRadius(maze.worldSize() / 2.0f * 1.85f),
          islandMesh(buildIsland()) {
        buildRocks(seed);
    }

    GLuint grassTex = 0;    // optional: replaces the shader's made-up grass colour (0 = keep it)

    // 'program' must already be in use with view/projection/light uniforms set.
    void draw(GLuint program, float time) const {
        GLint locModel  = glGetUniformLocation(program, "model");
        GLint locNormal = glGetUniformLocation(program, "normalMat");
        glUniform1i(glGetUniformLocation(program, "useTex"), grassTex != 0);
        if (grassTex != 0) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, grassTex);
        }
        glUniform1i(glGetUniformLocation(program, "styleMode"), 2);
        glUniform4f(glGetUniformLocation(program, "color"), 1.0f, 1.0f, 1.0f, 1.0f);

        auto drawMesh = [&](const Mesh& mesh, const glm::mat4& M) {
            glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(M));
            glUniformMatrix3fv(locNormal, 1, GL_FALSE,
                               glm::value_ptr(glm::mat3(glm::transpose(glm::inverse(M)))));
            mesh.draw();
        };

        drawMesh(islandMesh, glm::mat4(1.0f));

        // Rocks bob up and down and turn slowly, each at its own pace.
        for (const Rock& r : rocks) {
            glm::vec3 pos = r.pos + glm::vec3(0.0f, r.bob * std::sin(time * r.bobSpeed + r.phase), 0.0f);
            glm::mat4 M = glm::translate(glm::mat4(1.0f), pos);
            M = glm::rotate(M, r.angle + time * r.spin, r.axis);
            M = glm::scale(M, r.scale);
            drawMesh(rockMeshes[r.mesh], M);
        }

        glUniform1i(glGetUniformLocation(program, "styleMode"), 0);
        glUniform1i(glGetUniformLocation(program, "useTex"), 0);
    }

    // Height of the island's top surface at (x, z). Flat (just under the floor tiles) across the
    // maze and a margin around it, so the characters can walk in and out.
    float groundHeight(float x, float z) const {
        float d = std::max(std::abs(x - center.x), std::abs(z - center.z));   // "square" distance
        float hills = glm::smoothstep(flatHalf, flatHalf + 2.0f, d)
                    * (0.35f + 0.6f * noise::fbm(x * 0.3f, z * 0.3f, 2));
        return -0.02f + hills;
    }

    // Distance from the centre to the edge, in direction 'theta'. Sampling the noise on a circle
    // makes it wrap around seamlessly.
    float edgeRadius(float theta) const {
        return baseRadius + 2.0f * noise::fbm(std::cos(theta) * 1.5f + 10.0f, std::sin(theta) * 1.5f + 10.0f, 1);
    }

    glm::vec3 getCenter() const { return center; }
    float getFlatHalf() const { return flatHalf; }   // half-width of the flat square around the maze

private:
    glm::vec3 center;
    float flatHalf;      // half-width of the flat square in the middle
    float baseRadius;    // average distance from the centre to the island's edge
    Mesh islandMesh;
    std::vector<Mesh> rockMeshes;

    struct Rock {
        int mesh;
        glm::vec3 pos, scale, axis;
        float angle, spin, bob, bobSpeed, phase;
    };
    std::vector<Rock> rocks;

    // The island is one grid of vertices wrapped around the centre: rows go outwards across
    // the top, then down the underside to the tip; columns go round the circle.
    Mesh buildIsland() const {
        const int S = 128;          // columns round the circle
        const int TOP = 40;         // rows across the top surface
        const int UNDER = 32;       // rows down the underside
        const float depth = 14.0f;  // how far below the top the tip hangs

        std::vector<glm::vec3> pos;
        std::vector<int> rowStart;
        auto addRow = [&](auto pointAt) {
            rowStart.push_back((int)pos.size());
            for (int c = 0; c < S; c++)
                pos.push_back(pointAt(c * 2.0f * glm::pi<float>() / S));
        };

        // Top: from the centre out to the rim. The last 1.5 units round off downward.
        for (int i = 0; i <= TOP; i++) {
            float u = (float)i / TOP;
            addRow([&](float th) {
                float R = edgeRadius(th);
                glm::vec3 p = center + glm::vec3(std::cos(th), 0.0f, std::sin(th)) * (u * R);
                float toEdge = R * (1.0f - u);
                float rim = 1.0f - glm::smoothstep(0.0f, 1.5f, toEdge);
                p.y = groundHeight(p.x, p.z) - 0.5f * rim * rim;
                return p;
            });
        }

        // Underside: a short near-vertical cliff, then a jagged cone narrowing to the tip.
        // The rim row is repeated (a separate row) so the edge gets a crisp, hard corner.
        for (int i = 0; i <= UNDER; i++) {
            float t = (float)i / UNDER;
            addRow([&](float th) {
                float R = edgeRadius(th);
                glm::vec3 dir(std::cos(th), 0.0f, std::sin(th));
                glm::vec3 rimP = center + dir * R;
                float rimY = groundHeight(rimP.x, rimP.z) - 0.5f;
                if (i == 0) return glm::vec3(rimP.x, rimY, rimP.z);

                float cliff = 1.2f;
                float y = rimY - cliff - (depth - cliff) * t;
                float r = R * 0.97f * std::pow(1.0f - t, 1.15f);
                // Rough it up: bulges and ledges that vary both round the island and with depth.
                float n = noise::fbm(dir.x * 3.0f + y * 0.15f + 20.0f, dir.z * 3.0f + y * 0.35f + 20.0f, 3);
                r *= 1.0f + 0.22f * n;
                y += 0.8f * n * t * (1.0f - t) * 4.0f;   // fades out at the rim and the tip
                return center + dir * r + glm::vec3(0.0f, y, 0.0f);
            });
        }

        // Triangles between each pair of neighbouring rows (skipping the seam between the top's
        // last row and the underside's first, which sit in the same place).
        std::vector<unsigned int> idx;
        for (size_t row = 0; row + 1 < rowStart.size(); row++) {
            if ((int)row == TOP) continue;
            for (int c = 0; c < S; c++) {
                unsigned a = rowStart[row] + c,     b = rowStart[row + 1] + c;
                unsigned cc = rowStart[row] + (c + 1) % S, d = rowStart[row + 1] + (c + 1) % S;
                idx.insert(idx.end(), { a, cc, b,  cc, d, b });   // wound so normals face outward
            }
        }
        return makeMesh(pos, idx);
    }

    // Smooth normals: each vertex averages the facing of the triangles around it.
    static Mesh makeMesh(const std::vector<glm::vec3>& pos, const std::vector<unsigned int>& idx) {
        std::vector<glm::vec3> nrm(pos.size(), glm::vec3(0.0f));
        for (size_t i = 0; i < idx.size(); i += 3) {
            glm::vec3 n = glm::cross(pos[idx[i + 1]] - pos[idx[i]], pos[idx[i + 2]] - pos[idx[i]]);
            for (int k = 0; k < 3; k++) nrm[idx[i + k]] += n;   // unnormalised: big triangles count more
        }
        std::vector<Vertex> verts(pos.size());
        for (size_t i = 0; i < pos.size(); i++) {
            verts[i].pos = pos[i];
            verts[i].normal = glm::length(nrm[i]) > 0.0f ? glm::normalize(nrm[i]) : glm::vec3(0, 1, 0);
            verts[i].uv = glm::vec2(pos[i].x, pos[i].z) * 0.25f;
        }
        return Mesh(verts, idx, glm::mat4(1.0f), 0, glm::vec4(1.0f));
    }

    // A lumpy rock: a sphere-like shape (an icosahedron split once into 80 triangles) with every
    // corner pushed in or out at random. Flat-shaded, so each face catches the light on its own.
    static Mesh makeRock(unsigned seed) {
        const float t = (1.0f + std::sqrt(5.0f)) / 2.0f;
        std::vector<glm::vec3> v = {
            {-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
            {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1} };
        std::vector<glm::uvec3> f = {
            {0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
            {11, 10, 2}, {10, 7, 6}, {7, 1, 8}, {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8},
            {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1} };
        for (auto& p : v) p = glm::normalize(p);

        // Split each triangle into 4, sharing the new midpoints between neighbours.
        std::map<std::pair<unsigned, unsigned>, unsigned> mid;
        auto midpoint = [&](unsigned a, unsigned b) {
            auto key = std::minmax(a, b);
            auto it = mid.find(key);
            if (it != mid.end()) return it->second;
            v.push_back(glm::normalize(v[a] + v[b]));
            return mid[key] = (unsigned)v.size() - 1;
        };
        std::vector<glm::uvec3> f2;
        for (const auto& tri : f) {
            unsigned ab = midpoint(tri.x, tri.y), bc = midpoint(tri.y, tri.z), ca = midpoint(tri.z, tri.x);
            f2.insert(f2.end(), { {tri.x, ab, ca}, {tri.y, bc, ab}, {tri.z, ca, bc}, {ab, bc, ca} });
        }

        std::mt19937 rng(seed);
        std::uniform_real_distribution<float> bump(0.7f, 1.25f);
        for (auto& p : v) p *= bump(rng);

        std::vector<Vertex> verts;
        std::vector<unsigned int> idx;
        for (const auto& tri : f2) {
            glm::vec3 a = v[tri.x], b = v[tri.y], c = v[tri.z];
            glm::vec3 n = glm::normalize(glm::cross(b - a, c - a));
            if (glm::dot(n, a + b + c) < 0.0f) { std::swap(b, c); n = -n; }   // make sure it faces out
            for (const glm::vec3& p : { a, b, c }) {
                Vertex vert;
                vert.pos = p;
                vert.normal = n;
                vert.uv = glm::vec2(p.x + p.z, p.y) * 0.5f;
                idx.push_back((unsigned)verts.size());
                verts.push_back(vert);
            }
        }
        return Mesh(verts, idx, glm::mat4(1.0f), 0, glm::vec4(1.0f));
    }

    void buildRocks(unsigned seed) {
        for (unsigned i = 0; i < 6; i++) rockMeshes.push_back(makeRock(seed * 31 + i));

        std::mt19937 rng(seed);
        auto rnd = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); };

        // Most rocks drift in a loose ring just off the edge; a few hang below the island.
        for (int i = 0; i < 48; i++) {
            Rock r;
            r.mesh = (int)(rng() % rockMeshes.size());
            bool below = (i >= 40);
            float th = rnd(0.0f, 2.0f * glm::pi<float>());
            float dist = below ? rnd(2.0f, baseRadius * 0.6f) : edgeRadius(th) + rnd(0.8f, 7.0f);
            float y = below ? rnd(-18.0f, -11.0f) : rnd(-7.0f, 1.5f);
            r.pos = center + glm::vec3(std::cos(th) * dist, y, std::sin(th) * dist);

            float size = below ? rnd(0.5f, 1.6f) : rnd(0.25f, 1.3f);
            r.scale = glm::vec3(size * rnd(0.8f, 1.3f), size * rnd(0.5f, 1.0f), size * rnd(0.8f, 1.3f));
            r.axis = glm::normalize(glm::vec3(rnd(-0.3f, 0.3f), 1.0f, rnd(-0.3f, 0.3f)));
            r.angle = rnd(0.0f, 6.28f);
            r.spin = rnd(-0.08f, 0.08f);
            r.bob = rnd(0.08f, 0.3f);
            r.bobSpeed = rnd(0.3f, 0.7f);
            r.phase = rnd(0.0f, 6.28f);
            rocks.push_back(r);
        }
    }
};
