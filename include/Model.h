#pragma once
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include "Texture.h"   // also brings in stb_image.h: include that in ONE place only (see Texture.h) 
#include <assimp/GltfMaterial.h> 

#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <iostream>
#include <map>
#include <string>
#include <vector>

// One vertex = what the vertex shader receives. The order here must match the
// layout(location = N) lines in the vertex shader.
struct Vertex {
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::ivec4 bones{0};        // up to 4 bones that move this vertex (index into the mesh's bone list)
    glm::vec4 weights{0.0f};    // how much each of those bones counts; all zero = not skinned
};

// Must match 'uniform mat4 bones[...]' in the vertex shader.
// Stella's biggest mesh part uses 107 bones, so 128 covers it.
const int MAX_BONES = 128;

// ---------------------------------------------------------------------------
// Mesh: one chunk of triangles living on the GPU, plus the material it uses.
// ---------------------------------------------------------------------------
class Mesh {
public:
    glm::mat4 transform;   // transform of the node this mesh hangs off (from the file's hierarchy)
    GLuint texture;        // 0 means "no texture, use color"
    glm::vec4 color;
    bool twoSided = true;
    bool blend = false;
    float alphaCutoff = 0.0f;              // > 0: cut-out material (leaves); pixels below it are discarded
    glm::vec3 emissive{0.0f};              // light the surface gives off itself (flames), added after lighting
    GLuint emissiveTexture = 0;
    glm::vec3 bmin{0.0f}, bmax{0.0f};      // rest-pose bounds in model space

    int node = -1;                       // which node (in Model::nodes) this mesh hangs off
    std::vector<int> boneNodes;          // skinned meshes: node index of each bone this mesh uses
    std::vector<glm::mat4> boneOffsets;  // and that bone's inverse bind matrix (mesh space -> bone space)
    bool skinned() const { return !boneNodes.empty(); }

    Mesh(const std::vector<Vertex>& vertices, const std::vector<unsigned int>& indices,
         const glm::mat4& nodeTransform, GLuint tex, const glm::vec4& col)
        : transform(nodeTransform), texture(tex), color(col),
          indexCount(static_cast<GLsizei>(indices.size())) {
        glGenVertexArrays(1, &VAO);
        glGenBuffers(1, &VBO);
        glGenBuffers(1, &EBO);

        glBindVertexArray(VAO);   // the VAO remembers everything set up below

        glBindBuffer(GL_ARRAY_BUFFER, VBO);
        glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(Vertex), vertices.data(), GL_STATIC_DRAW);

        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(unsigned int), indices.data(), GL_STATIC_DRAW);

        // Tell OpenGL how to slice one Vertex struct into shader inputs.
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, pos));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, normal));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, uv));
        glEnableVertexAttribArray(3);   // the I in IPointer: keep these as integers, don't convert to float
        glVertexAttribIPointer(3, 4, GL_INT, sizeof(Vertex), (void*)offsetof(Vertex, bones));
        glEnableVertexAttribArray(4);
        glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, weights));

        glBindVertexArray(0);
    }

    void draw() const {
        glBindVertexArray(VAO);
        glDrawElements(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, 0);
        glBindVertexArray(0);
    }

private:
    GLuint VAO = 0, VBO = 0, EBO = 0;
    GLsizei indexCount;
    // No destructor on purpose: Mesh objects get copied into a std::vector, and a destructor
    // that deleted the buffers would delete them out from under the copies.
};

// ---------------------------------------------------------------------------
// Model: the whole file. Imports with Assimp, then copies everything to the GPU.
// ---------------------------------------------------------------------------
class Model {
public:
    std::vector<Mesh> meshes;
    glm::vec3 center{0.0f};
    float size = 1.0f;

    // The file's node tree, kept so it can be posed. Parents always come before their
    // children in this list, so one pass from front to back computes every world matrix.
    struct Node {
        std::string name;
        int parent;          // -1 for the root
        glm::mat4 rest;      // transform relative to the parent, as stored in the file
    };
    std::vector<Node> nodes;
    std::vector<glm::mat4> local;    // current pose, relative to parent (starts as rest; animation edits it)
    std::vector<glm::mat4> global;   // current pose, relative to the model (computed by updatePose)

    explicit Model(const std::string& path) { load(path); }

    // Index of the node named 'prefix', or named 'prefix_<anything>' (exported files often
    // append a number, e.g. "thigh_stretch.l_03"). -1 if not found.
    int findNode(const std::string& prefix) const {
        for (size_t i = 0; i < nodes.size(); i++) {
            const std::string& n = nodes[i].name;
            if (n == prefix || (n.size() > prefix.size() && n.compare(0, prefix.size(), prefix) == 0
                                && n[prefix.size()] == '_'))
                return (int)i;
        }
        return -1;
    }

    void resetPose() { for (size_t i = 0; i < nodes.size(); i++) local[i] = nodes[i].rest; }

    // Walk down the tree: each node's world matrix = its parent's world matrix * its own local one.
    void updatePose() {
        for (size_t i = 0; i < nodes.size(); i++)
            global[i] = nodes[i].parent < 0 ? local[i] : global[nodes[i].parent] * local[i];
    }

    // True if node 'n' is 'ancestor' or sits anywhere below it in the tree.
    bool isUnder(int n, int ancestor) const {
        for (; n >= 0; n = nodes[n].parent)
            if (n == ancestor) return true;
        return false;
    }

    // Rest-pose bounds of everything under node 'subtree' (-1 = the whole model).
    void bounds(int subtree, glm::vec3& lo, glm::vec3& hi) const {
        if (subtree < 0) { lo = bmin; hi = bmax; return; }
        lo = glm::vec3(FLT_MAX);
        hi = glm::vec3(-FLT_MAX);
        for (const Mesh& m : meshes)
            if (isUnder(m.node, subtree)) { lo = glm::min(lo, m.bmin); hi = glm::max(hi, m.bmax); }
    }

    // 'subtree' >= 0 draws only the meshes under that node, e.g. one tree out of a pack of three.
    void draw(GLuint program, const glm::mat4& modelMatrix, int subtree = -1) const {
        GLint locModel  = glGetUniformLocation(program, "model");
        GLint locNormal = glGetUniformLocation(program, "normalMat");
        GLint locColor  = glGetUniformLocation(program, "color");
        GLint locUseTex = glGetUniformLocation(program, "useTex");
        GLint locSkinned = glGetUniformLocation(program, "skinned");
        GLint locBones   = glGetUniformLocation(program, "bones");
        GLint locCutoff  = glGetUniformLocation(program, "alphaCutoff");
        GLint locEmissive    = glGetUniformLocation(program, "emissive");
        GLint locUseEmisTex  = glGetUniformLocation(program, "useEmissiveTex");
        std::vector<glm::mat4> palette;

    for (int pass = 0; pass < 2; pass++) {
        bool blendPass = (pass == 1);
        if (blendPass) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);
        }
        for (const Mesh& m : meshes) {
            if (m.blend != blendPass) continue;
            if (subtree >= 0 && !isUnder(m.node, subtree)) continue;
            if (m.twoSided) glDisable(GL_CULL_FACE); else glEnable(GL_CULL_FACE);

            // Skinned: each bone's matrix (posed bone * inverse bind) carries its vertices from
            // the bind pose to the current pose; the shader blends up to 4 of them per vertex.
            // Unskinned: the mesh rides rigidly on its node, so it still follows the pose.
            glm::mat4 M = modelMatrix;
            if (m.skinned()) {
                palette.resize(m.boneNodes.size());
                for (size_t b = 0; b < palette.size(); b++)
                    palette[b] = global[m.boneNodes[b]] * m.boneOffsets[b];
                glUniformMatrix4fv(locBones, (GLsizei)palette.size(), GL_FALSE, glm::value_ptr(palette[0]));
            } else {
                M = modelMatrix * (m.node >= 0 ? global[m.node] : m.transform);
            }
            glUniform1i(locSkinned, m.skinned());
            glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(M));
            glm::mat3 N = glm::mat3(glm::transpose(glm::inverse(M)));
            glUniformMatrix3fv(locNormal, 1, GL_FALSE, glm::value_ptr(N));
            glUniform4fv(locColor, 1, glm::value_ptr(m.color));
            glUniform1i(locUseTex, m.texture != 0);
            if (m.texture != 0) {
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, m.texture);
            }
            glUniform1f(locCutoff, m.alphaCutoff);
            glUniform3fv(locEmissive, 1, glm::value_ptr(m.emissive));
            glUniform1i(locUseEmisTex, m.emissiveTexture != 0);
            if (m.emissiveTexture != 0) {
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, m.emissiveTexture);
                glActiveTexture(GL_TEXTURE0);
            }
            m.draw();
        }
        if (blendPass) { glDepthMask(GL_TRUE); glDisable(GL_BLEND); }
    }
    glDisable(GL_CULL_FACE);
    // Everything drawn after this (maze, boxes) is unskinned, solid and doesn't glow.
    glUniform1i(locSkinned, 0);
    glUniform1f(locCutoff, 0.0f);
    glUniform3f(locEmissive, 0.0f, 0.0f, 0.0f);
    glUniform1i(locUseEmisTex, 0);
}

public:
    std::string dir;
    const aiScene* scene = nullptr;            // only valid while load() runs
    std::map<std::string, GLuint> loadedTextures;
    glm::vec3 bmin{FLT_MAX}, bmax{-FLT_MAX};

    static glm::mat4 toGlm(const aiMatrix4x4& m) {
        // Assimp stores matrices row by row, GLM column by column, so transpose.
        return glm::transpose(glm::make_mat4(&m.a1));
    }

    void load(const std::string& path) {
        size_t slash = path.find_last_of("/\\");
        dir = (slash == std::string::npos) ? "." : path.substr(0, slash);

        stbi_set_flip_vertically_on_load(true);

        Assimp::Importer importer;
        scene = importer.ReadFile(path,
            aiProcess_Triangulate | aiProcess_GenSmoothNormals | aiProcess_JoinIdenticalVertices |
            aiProcess_LimitBoneWeights);   // at most 4 bones per vertex, as the shader expects

        if (!scene || !scene->mRootNode || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE)) {
            std::cerr << "Failed to load model: " << path << "\n"
                      << "Assimp says: " << importer.GetErrorString() << "\n";
            scene = nullptr;
            return;
        }

        // Two passes: first the whole node tree (so every bone exists and has a rest pose),
        // then the meshes, whose bone weights refer to nodes anywhere in that tree.
        std::vector<const aiNode*> aiNodes;
        addNode(scene->mRootNode, -1, aiNodes);
        local.resize(nodes.size());
        global.resize(nodes.size());
        resetPose();
        updatePose();
        for (size_t i = 0; i < aiNodes.size(); i++)
            for (unsigned int k = 0; k < aiNodes[i]->mNumMeshes; k++)
                processMesh(scene->mMeshes[aiNodes[i]->mMeshes[k]], (int)i);

        if (!meshes.empty()) {
            center = (bmin + bmax) * 0.5f;
            glm::vec3 extent = bmax - bmin;
            size = std::max(extent.x, std::max(extent.y, extent.z));
            if (size <= 0.0f) size = 1.0f;
        }
        std::cout << "Loaded " << meshes.size() << " meshes from " << path
                  << " (size " << size << ")\n";
        scene = nullptr;   // the Importer is destroyed when this function returns
    }

    // The file is a tree of nodes; each node has a transform relative to its parent.
    // Flatten it into 'nodes' depth-first, so a parent is always listed before its children.
    void addNode(const aiNode* node, int parent, std::vector<const aiNode*>& aiNodes) {
        int index = (int)nodes.size();
        nodes.push_back({ node->mName.C_Str(), parent, toGlm(node->mTransformation) });
        aiNodes.push_back(node);
        for (unsigned int i = 0; i < node->mNumChildren; i++)
            addNode(node->mChildren[i], index, aiNodes);
    }

    void processMesh(const aiMesh* m, int nodeIndex) {
        const glm::mat4& t = global[nodeIndex];
        std::vector<Vertex> vertices;
        std::vector<unsigned int> indices;
        vertices.reserve(m->mNumVertices);

        for (unsigned int i = 0; i < m->mNumVertices; i++) {
            Vertex v;
            v.pos = glm::vec3(m->mVertices[i].x, m->mVertices[i].y, m->mVertices[i].z);
            v.normal = m->HasNormals()
                ? glm::vec3(m->mNormals[i].x, m->mNormals[i].y, m->mNormals[i].z)
                : glm::vec3(0.0f, 1.0f, 0.0f);
            v.uv = m->mTextureCoords[0]
                ? glm::vec2(m->mTextureCoords[0][i].x, m->mTextureCoords[0][i].y)
                : glm::vec2(0.0f);
            vertices.push_back(v);
        }

        // Bones: Assimp lists them per mesh, each with the vertices it moves and by how much.
        // Flip that around so each vertex knows its (up to 4) bones, which is what the shader needs.
        std::vector<int> boneNodes;
        std::vector<glm::mat4> boneOffsets;
        for (unsigned int b = 0; b < m->mNumBones; b++) {
            const aiBone* bone = m->mBones[b];
            int node = -1;
            for (size_t i = 0; i < nodes.size(); i++)
                if (nodes[i].name == bone->mName.C_Str()) { node = (int)i; break; }
            if (node < 0) { std::cerr << "Bone without a node: " << bone->mName.C_Str() << "\n"; continue; }

            int slot = (int)boneNodes.size();
            boneNodes.push_back(node);
            boneOffsets.push_back(toGlm(bone->mOffsetMatrix));
            for (unsigned int w = 0; w < bone->mNumWeights; w++) {
                Vertex& v = vertices[bone->mWeights[w].mVertexId];
                for (int k = 0; k < 4; k++)
                    if (v.weights[k] == 0.0f) { v.bones[k] = slot; v.weights[k] = bone->mWeights[w].mWeight; break; }
            }
        }
        if ((int)boneNodes.size() > MAX_BONES)
            std::cerr << "Mesh uses " << boneNodes.size() << " bones, shader only has room for " << MAX_BONES << "\n";

        // Track the bounding box in final (rest-pose) space, so main.cpp can auto-fit the model.
        glm::vec3 meshMin(FLT_MAX), meshMax(-FLT_MAX);
        for (Vertex& v : vertices) {
            glm::mat4 place = t;
            float total = v.weights.x + v.weights.y + v.weights.z + v.weights.w;
            if (total > 0.0f) {
                v.weights /= total;   // make sure they add up to exactly 1
                place = glm::mat4(0.0f);
                for (int k = 0; k < 4; k++)
                    if (v.weights[k] > 0.0f)
                        place += v.weights[k] * (global[boneNodes[v.bones[k]]] * boneOffsets[v.bones[k]]);
            }
            glm::vec3 w = glm::vec3(place * glm::vec4(v.pos, 1.0f));
            meshMin = glm::min(meshMin, w);
            meshMax = glm::max(meshMax, w);
        }
        bmin = glm::min(bmin, meshMin);
        bmax = glm::max(bmax, meshMax);

        for (unsigned int i = 0; i < m->mNumFaces; i++)
            for (unsigned int j = 0; j < m->mFaces[i].mNumIndices; j++)
                indices.push_back(m->mFaces[i].mIndices[j]);

        GLuint tex = 0;
        glm::vec4 col(0.8f, 0.8f, 0.8f, 1.0f);
        bool twoSided = true;
        bool blend = false;
        float cutoff = 0.0f;
        glm::vec3 emissive(0.0f);
        GLuint emissiveTex = 0;
        if (m->mMaterialIndex < scene->mNumMaterials) {
            const aiMaterial* mat = scene->mMaterials[m->mMaterialIndex];
            aiColor4D c;
            int two = 1;
            mat->Get(AI_MATKEY_TWOSIDED, two);
            twoSided = (two != 0);
            aiString alphaMode;
            if (mat->Get(AI_MATKEY_GLTF_ALPHAMODE, alphaMode) == AI_SUCCESS) {
                std::string mode = alphaMode.C_Str();
                blend = (mode == "BLEND");
                if (mode == "MASK") {   // cut-out: glTF's default threshold is 0.5
                    cutoff = 0.5f;
                    mat->Get(AI_MATKEY_GLTF_ALPHACUTOFF, cutoff);
                }
            }
            aiColor3D e;
            if (mat->Get(AI_MATKEY_COLOR_EMISSIVE, e) == AI_SUCCESS) emissive = glm::vec3(e.r, e.g, e.b);
            aiString emisPath;
            if (mat->GetTexture(aiTextureType_EMISSIVE, 0, &emisPath) == AI_SUCCESS) {
                emissiveTex = loadTexture(emisPath.C_Str());
                if (emissiveTex != 0 && emissive == glm::vec3(0.0f)) emissive = glm::vec3(1.0f);
            }
            if (mat->Get(AI_MATKEY_COLOR_DIFFUSE, c) == AI_SUCCESS)
                col = glm::vec4(c.r, c.g, c.b, c.a);
            aiString texPath;
            if (mat->GetTexture(aiTextureType_DIFFUSE, 0, &texPath) == AI_SUCCESS ||
                mat->GetTexture(aiTextureType_BASE_COLOR, 0, &texPath) == AI_SUCCESS) {
                tex = loadTexture(texPath.C_Str());
                if (tex != 0) col = glm::vec4(1.0f, 1.0f, 1.0f, col.a);
            }
        }

        meshes.emplace_back(vertices, indices, t, tex, col);
        meshes.back().twoSided = twoSided;
        meshes.back().blend = blend;
        meshes.back().alphaCutoff = cutoff;
        meshes.back().emissive = emissive;
        meshes.back().emissiveTexture = emissiveTex;
        meshes.back().bmin = meshMin;
        meshes.back().bmax = meshMax;
        meshes.back().node = nodeIndex;
        meshes.back().boneNodes = boneNodes;
        meshes.back().boneOffsets = boneOffsets;
    }

    GLuint loadTexture(const std::string& file) {
        auto it = loadedTextures.find(file);
        if (it != loadedTextures.end()) return it->second;

        int w = 0, h = 0, n = 0;
        unsigned char* data = nullptr;

        // Some files (.glb especially) pack the image inside the model file itself.
        if (const aiTexture* emb = scene->GetEmbeddedTexture(file.c_str())) {
            if (emb->mHeight == 0)  // compressed (png/jpg bytes); mWidth is the byte count
                data = stbi_load_from_memory(reinterpret_cast<unsigned char*>(emb->pcData),
                                             static_cast<int>(emb->mWidth), &w, &h, &n, 4);
        } else {
            data = stbi_load((dir + "/" + file).c_str(), &w, &h, &n, 4);  // 4 = force RGBA
        }

        if (!data) {
            std::cerr << "Texture failed to load: " << dir << "/" << file << "\n";
            return 0;
        }

        GLuint id = uploadTexture(data, w, h);
        stbi_image_free(data);

        loadedTextures[file] = id;
        return id;
    }
};