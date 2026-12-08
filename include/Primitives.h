#pragma once
#include "Model.h"   // for Mesh and Vertex

// A 1x1x1 cube centred on the origin. Scale and translate it with a model matrix to make walls, floors, etc.
// It has 24 vertices (4 per face), not 8, because each face needs its own normal for lighting.
inline Mesh makeCube() {
    struct Face { glm::vec3 n, u, v; };   // face normal and two edge directions, with cross(u, v) == n
    const Face faces[6] = {
        { { 1, 0, 0}, {0, 1, 0}, {0, 0, 1} },   // +X
        { {-1, 0, 0}, {0, 0, 1}, {0, 1, 0} },   // -X
        { { 0, 1, 0}, {0, 0, 1}, {1, 0, 0} },   // +Y (top)
        { { 0,-1, 0}, {1, 0, 0}, {0, 0, 1} },   // -Y (bottom)
        { { 0, 0, 1}, {1, 0, 0}, {0, 1, 0} },   // +Z
        { { 0, 0,-1}, {0, 1, 0}, {1, 0, 0} },   // -Z
    };
    const float su[4] = {-1,  1, 1, -1};
    const float sv[4] = {-1, -1, 1,  1};
    const glm::vec2 uvs[4] = { {0, 0}, {1, 0}, {1, 1}, {0, 1} };

    std::vector<Vertex> vertices;
    std::vector<unsigned int> indices;
    for (const Face& f : faces) {
        unsigned int base = (unsigned int)vertices.size();
        for (int i = 0; i < 4; i++) {
            Vertex vert;
            vert.pos    = f.n * 0.5f + f.u * (su[i] * 0.5f) + f.v * (sv[i] * 0.5f);
            vert.normal = f.n;
            vert.uv     = uvs[i];
            vertices.push_back(vert);
        }
        // Two triangles per face, counter-clockwise when viewed from outside.
        const unsigned int tri[6] = { 0, 1, 2, 0, 2, 3 };
        for (unsigned int t : tri) indices.push_back(base + t);
    }
    return Mesh(vertices, indices, glm::mat4(1.0f), 0, glm::vec4(1.0f));
}