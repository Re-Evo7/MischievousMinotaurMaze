#include <glad/glad.h> 
#include <GLFW/glfw3.h>

#define STB_IMAGE_IMPLEMENTATION
#include "Camera.h"
#include "CameraController.h"
#include "Model.h"
#include "Maze.h"
#include "Explorer.h"
#include "Minotaur.h"
#include "FloatingIsland.h"
#include "Props.h"
#include "Shadow.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <iostream>
#include <string>

static const char* vertexSrc = R"(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;
layout(location = 3) in ivec4 aBones;
layout(location = 4) in vec4 aWeights;

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;
uniform mat3 normalMat;

uniform bool skinned;
uniform mat4 bones[128];   // MAX_BONES in Model.h

// Maze boxes (walls, posts, floor tiles) are all the unit cube, scaled. Its own UVs run 0..1 on
// every face, which would stretch a texture to fit each face, so for boxes the UVs are made here
// from the box's real size instead: the same texture density on every face, whatever its shape.
uniform bool boxUV;
uniform vec3 boxSize;      // the box's size in world units (the scale in its model matrix)
uniform float texRepeat;   // how many world units one copy of the texture covers

out vec3 FragPos;
out vec3 Normal;
out vec2 UV;

void main() {
    // Skinning: blend the vertex between the (up to 4) bones that hold it.
    mat4 skin = mat4(1.0);
    if (skinned)
        skin = aWeights.x * bones[aBones.x] + aWeights.y * bones[aBones.y]
             + aWeights.z * bones[aBones.z] + aWeights.w * bones[aBones.w];

    vec4 world = model * skin * vec4(aPos, 1.0);
    FragPos = world.xyz;
    Normal = normalMat * mat3(skin) * aNormal;
    UV = aUV;

    if (boxUV) {
        // aPos runs -0.5..0.5; +0.5 then * boxSize gives 0..size in world units, measured from the
        // box's own corner. So every wall's texture starts at the floor, and the texture moves
        // with a swinging wall instead of sliding across it (as world positions would).
        vec3 p = (aPos + 0.5) * boxSize;
        // Use the two axes that lie along this face: the one the normal points down is dropped.
        vec3 n = abs(aNormal);
        vec2 st = (n.x > 0.5) ? p.zy : (n.y > 0.5) ? p.xz : p.xy;
        // Minus v: images are stored top row first, so this keeps them the right way up
        // (with GL_REPEAT, -v and 1 - v pick the same pixel).
        UV = vec2(st.x, -st.y) / texRepeat;
    }
    gl_Position = projection * view * world;
}
)";

static const char* fragmentSrc = R"(
#version 330 core
in vec3 FragPos;
in vec3 Normal;
in vec2 UV;
out vec4 FragColor;

uniform sampler2D tex;
uniform bool useTex;
uniform vec4 color;
uniform vec3 viewPos;
uniform int styleMode;
uniform float baseY;
uniform float bodyHeight;

// Lighting: one directional light (the sun) plus a flat ambient term.
uniform vec3 lightDir;     // the direction the sunlight travels, in world space
uniform vec3 lightColor;
uniform vec3 ambient;      // light that reaches everything

// Torches: point lights, shining every way from a position and fading with distance.
const int MAX_LIGHTS = 24;               // must match MAX_TORCH_LIGHTS in main()
uniform int numLights;
uniform vec3 torchPos[MAX_LIGHTS];
uniform vec3 torchColor[MAX_LIGHTS];     // colour x brightness, flicker included
uniform float torchRange;                // beyond this distance a torch adds nothing at all

// Sun shadows (see Shadow.h). A sampler2DShadow returns how lit a point is (0..1) rather than
// a colour: we give it (x, y, our depth) and the GPU compares our depth with the stored one.
uniform sampler2DShadow shadowMap;
uniform mat4 lightSpace;                 // the light's view x projection, as used to draw the map
uniform bool useShadows;

// How much of the sun reaches this fragment: 1 = fully lit, 0 = fully shadowed.
float sunVisibility(vec3 N, vec3 L) {
    // Normal offset: test from a point nudged out along the surface normal (more at grazing
    // angles), so a surface doesn't shadow itself through rounding ("shadow acne").
    float grazing = 1.0 - max(dot(N, L), 0.0);
    vec3 p = FragPos + N * (0.02 + 0.05 * grazing);

    // Into the light's clip space, then from -1..1 to 0..1 (texture coordinates, and depth).
    vec4 clip = lightSpace * vec4(p, 1.0);
    vec3 s = clip.xyz / clip.w * 0.5 + 0.5;
    if (s.z > 1.0) return 1.0;               // beyond the far side of the light's box

    // PCF: average a 3x3 block of comparisons around the point. Each is already a blend of 4
    // texels, so edges come out soft instead of jagged.
    vec2 texel = 1.0 / vec2(textureSize(shadowMap, 0));
    float lit = 0.0;
    for (int x = -1; x <= 1; x++)
        for (int y = -1; y <= 1; y++)
            lit += texture(shadowMap, vec3(s.xy + vec2(x, y) * texel, s.z));
    return lit / 9.0;
}

uniform float alphaCutoff;       // > 0 for cut-out materials such as leaves
uniform vec3 emissive;           // glow added after lighting, so it shows even in shade (flames)
uniform bool useEmissiveTex;
uniform sampler2D emissiveTex;
uniform float emissiveScale;     // overall glow strength; the torches flicker it

void main() {
    vec4 base = useTex ? texture(tex, UV) * color : color;
    if (alphaCutoff > 0.0 && base.a < alphaCutoff) discard;   // the see-through parts of a leaf card
    float specStrength = 0.2;

    if (styleMode == 1) {
        vec3 n = normalize(Normal);
        float h = clamp((FragPos.y - baseY) / bodyHeight, 0.0, 1.0);
        vec3 fur = mix(vec3(0.20, 0.11, 0.06), vec3(0.45, 0.28, 0.15), h);
        float up = clamp(n.y, 0.0, 1.0);
        base = vec4(mix(fur, vec3(0.55, 0.50, 0.42), 0.25 * up), 1.0);
    }

    // Terrain (island and rocks): grass where the surface faces up, layered rock where it's
    // steep or faces down, with bands that wobble like sedimentary strata and darken with depth.
    if (styleMode == 2) {
        vec3 n = normalize(Normal);
        float patchy = 0.5 + 0.5 * sin(FragPos.x * 1.3) * sin(FragPos.z * 1.1);
        vec3 grass = mix(vec3(0.20, 0.33, 0.14), vec3(0.30, 0.42, 0.19), patchy);
        // With a grass texture bound, use it instead, still gently varied by 'patchy' so the
        // repeats are harder to spot across the big flat areas.
        if (useTex) grass = texture(tex, UV).rgb * mix(0.85, 1.05, patchy);
        float band = 0.5 + 0.5 * sin(FragPos.y * 3.0 + sin(FragPos.x * 0.7) * 1.5 + FragPos.z * 0.3);
        vec3 rock = mix(vec3(0.42, 0.35, 0.28), vec3(0.60, 0.51, 0.40), band);
        rock *= mix(0.7, 1.0, clamp((FragPos.y + 14.0) / 14.0, 0.0, 1.0));
        base = vec4(mix(rock, grass, smoothstep(0.6, 0.85, n.y)), 1.0);
        specStrength = 0.03;   // rough surfaces: almost no shine
    }

    vec3 N = normalize(Normal);
    vec3 L = normalize(-lightDir);           // towards the sun, the same for every fragment
    vec3 V = normalize(viewPos - FragPos);
    vec3 H = normalize(L + V);               // Blinn-Phong half-vector

    // Shadow only blocks the sun; ambient and torchlight still reach a shadowed surface.
    float sun = useShadows ? sunVisibility(N, L) : 1.0;
    float diff = max(dot(N, L), 0.0) * sun;
    float spec = pow(max(dot(N, H), 0.0), 32.0) * sun;

    vec3 result = base.rgb * (ambient + lightColor * diff) + lightColor * specStrength * spec;

    // Torches: the same Blinn-Phong as the sun, but L points at each torch from THIS fragment.
    for (int i = 0; i < numLights; i++) {
        vec3 toLight = torchPos[i] - FragPos;
        float d = length(toLight);
        if (d >= torchRange) continue;           // too far away: skip the maths
        vec3 Lt = toLight / d;
        vec3 Ht = normalize(Lt + V);
        // Fall-off: 1/d^2 like real light (+1 so it doesn't blow up right next to the flame),
        // times a window that eases it smoothly down to exactly 0 at torchRange.
        float x = d / torchRange;
        float window = 1.0 - x * x * x * x;
        float falloff = window * window / (d * d + 1.0);
        float dt = max(dot(N, Lt), 0.0);
        float st = pow(max(dot(N, Ht), 0.0), 32.0);
        result += (base.rgb * dt + specStrength * st) * torchColor[i] * falloff;
    }

    vec3 glow = emissive * (useEmissiveTex ? texture(emissiveTex, UV).rgb : vec3(1.0));
    result += glow * emissiveScale;
    FragColor = vec4(result, base.a);
}
)";

// Shadow pass: only depth is stored, so there's nothing to colour. It still has to cut out the
// see-through parts of leaf cards, otherwise each card would cast a solid rectangle.
// (It shares the vertex shader above, so skinned characters cast shadows in their current pose.)
static const char* depthFragmentSrc = R"(
#version 330 core
in vec2 UV;
uniform sampler2D tex;
uniform bool useTex;
uniform vec4 color;
uniform float alphaCutoff;

void main() {
    if (alphaCutoff > 0.0) {
        float a = (useTex ? texture(tex, UV).a : 1.0) * color.a;
        if (a < alphaCutoff) discard;
    }
}
)";

static GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, 1024, nullptr, log);
        std::cerr << "Shader compile error:\n" << log << "\n";
    }
    return s;
}

static GLuint makeProgram(const char* vertex, const char* fragment) {
    GLuint vs = compile(GL_VERTEX_SHADER, vertex);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fragment);
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    GLint ok;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(p, 1024, nullptr, log);
        std::cerr << "Shader link error:\n" << log << "\n";
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return p;
}

void drawModel(const Model& model, GLuint program, glm::vec3 pos, float height, float yawDeg) {
    float s = height / (model.bmax.y - model.bmin.y);
    glm::vec3 feet(model.center.x, model.bmin.y, model.center.z);

    glm::mat4 M(1.0f);
    M = glm::translate(M, pos);
    M = glm::rotate(M, glm::radians(yawDeg), glm::vec3(0, 1, 0));
    M = glm::scale(M, glm::vec3(s));
    M = glm::translate(M, -feet);
    model.draw(program, M);
}

Camera camera;
double lastX = 0.0, lastY = 0.0;
bool firstMouse = true;
bool mouseCaptured = true;
glm::vec2 mouseDelta(0.0f);   // movement since the last frame; the camera controller uses it up
float scrollDelta = 0.0f;

void mouseCallback(GLFWwindow*, double x, double y) {
    if (firstMouse) { lastX = x; lastY = y; firstMouse = false; }   // avoid a huge jump on frame one
    if (mouseCaptured) mouseDelta += glm::vec2((float)(x - lastX), (float)(lastY - y));   // screen y grows downward
    lastX = x; lastY = y;
}

void scrollCallback(GLFWwindow*, double, double dy) { scrollDelta += (float)dy; }

void updateTitle(GLFWwindow* window, CameraController::Mode mode, int fps) {
    std::string title = "FPS: " + std::to_string(fps) + "  |  Minotaur Maze  |  Camera: " + CameraController::name(mode) +
    std::string("Minotaur Maze  |  Camera: ") + CameraController::name(mode) +
        "  |  1 Fly  2 Walk  3 Top-down  4 Chase  C cycle  |  WASD move, Shift sprint, Scroll zoom, "
        "Q/E down/up, Space jump, Tab " + (mouseCaptured ? "free mouse" : "capture mouse") + ", R new maze, N day/night, O shadows";
    glfwSetWindowTitle(window, title.c_str());
}

int main() {
    glfwInit();
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(1000, 700, "Minotaur Maze", nullptr, nullptr);
    if (!window) { std::cerr << "Window failed\n"; return -1; }
    glfwMakeContextCurrent(window);
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);  // hide and capture the mouse
    glfwSetCursorPosCallback(window, mouseCallback);
    glfwSetScrollCallback(window, scrollCallback);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::cerr << "GLAD failed\n"; return -1;
    }

    glEnable(GL_DEPTH_TEST);

    GLuint program = makeProgram(vertexSrc, fragmentSrc);
    GLuint depthProgram = makeProgram(vertexSrc, depthFragmentSrc);   // for the shadow pass
    ShadowMap shadow;
    shadow.init();
    Maze maze;
    FloatingIsland island(maze);

    Model minotaurModel(std::string(ASSET_DIR) + "/minotaur/scene.gltf");
    Minotaur minotaur;           // its brain: lurks by Stella's route and pushes walls into her way
    Model stella(std::string(ASSET_DIR) + "/stella/scene.gltf");
    Explorer explorer(stella);   // animates stella's skeleton and walks her through the maze
    Props props(ASSET_DIR);      // torches, ladders and trees

    // Ground textures. Any that fail to load stay 0, and that surface keeps its plain colour.
    const std::string assets(std::string(ASSET_DIR) + "/textures");
    island.grassTex = loadTextureFile(assets + "/Ground037_2K-JPG_Color.jpg");
    maze.floorTex   = loadTextureFile(assets + "/stone_tiles_02_diff_2k.jpg");
    maze.wallTex    = loadTextureFile(assets + "/broken_wall_diff_2k.jpg");
    maze.postTex    = loadTextureFile(assets + "/dark_rock_diff_2k.jpg");

    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "tex"), 0);
    glUniform1i(glGetUniformLocation(program, "emissiveTex"), 1);   // glow maps use texture unit 1
    glUniform1f(glGetUniformLocation(program, "emissiveScale"), 1.0f);
    glUniform1i(glGetUniformLocation(program, "shadowMap"), 2);     // the shadow map uses unit 2
    glUseProgram(depthProgram);
    glUniform1i(glGetUniformLocation(depthProgram, "tex"), 0);      // leaf textures, for cut-outs
    glUseProgram(program);

    // Late-afternoon sun: low enough to rake across the walls, warm in colour; the ambient is a
    // cool sky blue, so the shadowed sides read as shade rather than going black.
    // It shines from the entrance side (-x, -z), so the view walking in is the sunlit one.
    // At night (N) the same direction is a dim, cool moon and the sky goes dark, so the torches
    // carry the scene. 'night' fades between the two: 0 = day, 1 = night.
    glm::vec3 lightDir = glm::normalize(glm::vec3(0.5f, -0.7f, 0.4f));
    struct Mood { glm::vec3 light, ambient, sky; };
    const Mood day       { {1.00f, 0.92f, 0.78f}, {0.36f, 0.39f, 0.46f}, {0.52f, 0.63f, 0.78f} };
    const Mood nightMood { {0.22f, 0.27f, 0.40f}, {0.06f, 0.07f, 0.11f}, {0.03f, 0.04f, 0.09f} };
    float night = 0.0f, nightGoal = 0.0f;
    bool shadowsOn = true;

    // Torch lights: warm orange, reaching about two cells.
    const int MAX_TORCH_LIGHTS = 24;              // must match MAX_LIGHTS in the fragment shader
    const glm::vec3 torchColor(1.0f, 0.62f, 0.28f);
    const float torchBrightness = 2.5f;
    const float torchRange = 4.5f;
    float lastFrame = (float)glfwGetTime();

    unsigned seed = 42;
    minotaur.reset(maze, maze.pickSpawn(seed), seed);
    explorer.reset(maze);
    props.layout(maze, island, seed);
    auto report = [&]() {
        std::cout << "Maze seed " << seed << ": entrance->exit path is "
                  << maze.findPath({0, 0}, {Maze::N - 1, Maze::N - 1}).size() << " cells"
                  << (maze.isSolvable() ? "" : " (UNSOLVABLE)")
                  << ", minotaur spawns at (" << minotaur.walker.cell.x << ", " << minotaur.walker.cell.y << ")"
                  << std::endl;
    };
    report();

    // A round has three phases: Stella walks to the exit while the minotaur rearranges walls to
    // redirect her; once she's out, the minotaur navigates the rearranged maze itself; once it's
    // out too, a short pause, then a fresh maze.
    enum class Phase { EXPLORER, MINOTAUR, FINISHED };
    Phase phase = Phase::EXPLORER;
    float finishedTime = 0.0f;

    // New maze, everyone back to the start. (R does this too.)
    auto newRound = [&]() {
        maze.generate(++seed);
        minotaur.reset(maze, maze.pickSpawn(seed), seed);
        explorer.reset(maze);
        props.layout(maze, island, seed);   // the walls moved, so the torches and ladders must too
        phase = Phase::EXPLORER;
        report();
    };

    int fps = 0, frames = 0;
    float fpsTimer = 0.0f;

    // Start in fly mode, up and outside the entrance corner, looking across the island.
    camera.setPreset(glm::vec3(-9.0f, 7.0f, -7.0f), 45.0f, -20.0f);
    CameraController cameraControl(camera);
    updateTitle(window, cameraControl.mode(), fps);

    // Keys that act once per press (not every frame they're held) remember last frame's state.
    bool wasDown[GLFW_KEY_LAST + 1] = {};
    auto pressed = [&](int k) {
        bool down = glfwGetKey(window, k) == GLFW_PRESS;
        bool fresh = down && !wasDown[k];
        wasDown[k] = down;
        return fresh;
    };


    while (!glfwWindowShouldClose(window)) {
        if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
            glfwSetWindowShouldClose(window, true);

        // Camera modes: 1-4 pick one, C cycles through them.
        for (int m = 0; m < CameraController::MODE_COUNT; m++)
            if (pressed(GLFW_KEY_1 + m)) { cameraControl.setMode((CameraController::Mode)m, maze); updateTitle(window, cameraControl.mode(), fps); }
        if (pressed(GLFW_KEY_C)) {
            cameraControl.setMode((CameraController::Mode)((cameraControl.mode() + 1) % CameraController::MODE_COUNT), maze);
            updateTitle(window, cameraControl.mode(), fps);
        }

        // Tab: let go of the mouse (e.g. to move the window), or grab it again.
        if (pressed(GLFW_KEY_TAB)) {
            mouseCaptured = !mouseCaptured;
            glfwSetInputMode(window, GLFW_CURSOR, mouseCaptured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
            firstMouse = true;
            updateTitle(window, cameraControl.mode(), fps);
        }

        // R: new random maze.
        if (pressed(GLFW_KEY_R)) newRound();
        // N: fade between day and night.
        if (pressed(GLFW_KEY_N)) nightGoal = 1.0f - nightGoal;
        // O: shadows on/off (handy for before/after comparisons).
        if (pressed(GLFW_KEY_O)) shadowsOn = !shadowsOn;

        float now = (float)glfwGetTime();
        float dt = std::min(now - lastFrame, 0.1f);   // cap, so a stall doesn't fling the camera through a wall
        float realDt = now - lastFrame;       // before lastFrame is overwritten
        frames++;
        fpsTimer += realDt;
        if (fpsTimer >= 0.5f) {
            fps = (int)(frames / fpsTimer + 0.5f);
            frames = 0;
            fpsTimer = 0.0f;
            updateTitle(window, cameraControl.mode(), fps);
        }
        lastFrame = now;
        frames++;

        // Move 'night' steadily towards its goal (2 seconds end to end), then ease it with smoothstep
        // so the change starts and finishes gently.
        night += glm::clamp(nightGoal - night, -dt / 2.0f, dt / 2.0f);
        float j = night * night * (3.0f - 2.0f * night);
        glm::vec3 lightColor = glm::mix(day.light, nightMood.light, j);
        glm::vec3 ambient    = glm::mix(day.ambient, nightMood.ambient, j);
        glm::vec3 skyColor   = glm::mix(day.sky, nightMood.sky, j);

        maze.updateRotation(dt);
        explorer.update(dt, maze, minotaur.walker);
        minotaur.update(dt, maze, explorer.walker);

        // Move the round on when someone gets out.
        if (phase == Phase::EXPLORER && explorer.hasEscaped()) {
            minotaur.startEscape();
            phase = Phase::MINOTAUR;
            std::cout << "Stella escaped! Now the minotaur navigates the maze it rearranged." << std::endl;
        } else if (phase == Phase::MINOTAUR && minotaur.hasEscaped()) {
            phase = Phase::FINISHED;
            finishedTime = 0.0f;
            std::cout << "The minotaur is out too. New maze shortly." << std::endl;
        } else if (phase == Phase::FINISHED && (finishedTime += dt) > 4.0f) {
            newRound();
        }

        auto key = [&](int k) { return glfwGetKey(window, k) == GLFW_PRESS ? 1.0f : 0.0f; };
        CameraController::Input in;
        in.forward  = key(GLFW_KEY_W) - key(GLFW_KEY_S);
        in.strafe   = key(GLFW_KEY_D) - key(GLFW_KEY_A);
        in.vertical = key(GLFW_KEY_E) - key(GLFW_KEY_Q);
        in.sprint   = key(GLFW_KEY_LEFT_SHIFT) > 0.0f || key(GLFW_KEY_RIGHT_SHIFT) > 0.0f;
        in.jump     = key(GLFW_KEY_SPACE) > 0.0f;
        in.mouse    = mouseDelta;
        in.scroll   = scrollDelta;
        mouseDelta = glm::vec2(0.0f);
        scrollDelta = 0.0f;
        // The chase camera follows whoever is navigating the maze right now.
        const PathWalker& star = (phase == Phase::EXPLORER) ? explorer.walker : minotaur.walker;
        cameraControl.update(dt, in, maze, island, star);

        int w, h;
        glfwGetFramebufferSize(window, &w, &h);
        if (w == 0 || h == 0) { glfwPollEvents(); continue; }
        glViewport(0, 0, w, h);

        // Everything in the world, drawn with 'prog'. Called twice per frame: once into the
        // shadow map (depth only), once to the screen. Each draw call looks up its uniforms in
        // whichever program it's given, so the same code serves both.
        auto drawScene = [&](GLuint prog) {
            glUniform1f(glGetUniformLocation(prog, "alphaCutoff"), 0.0f);   // only leaves set it
            island.draw(prog, now);
            maze.draw(prog);
            props.draw(prog, now);

            glUniform1i(glGetUniformLocation(prog, "styleMode"), 1);
            glUniform1f(glGetUniformLocation(prog, "baseY"), 0.0f);
            glUniform1f(glGetUniformLocation(prog, "bodyHeight"), 1.8f);
            drawModel(minotaurModel, prog, minotaur.drawPosition(), minotaur.height, minotaur.drawYawDegrees());
            glUniform1i(glGetUniformLocation(prog, "styleMode"), 0);

            drawModel(stella, prog, explorer.drawPosition(), explorer.height, explorer.drawYawDegrees());
        };

        // Pass 1: the scene from the sun, into the shadow map. The light's matrix goes in as
        // 'view' with an identity 'projection', since the vertex shader multiplies them together.
        // The box covers the whole island (its radius is about 20), so trees and rocks cast shadows too.
        glm::mat4 lightMatrix = ShadowMap::lightSpace(island.getCenter(), lightDir, 22.0f);
        if (shadowsOn) {
            shadow.begin();
            glUseProgram(depthProgram);
            glUniformMatrix4fv(glGetUniformLocation(depthProgram, "view"), 1, GL_FALSE, glm::value_ptr(lightMatrix));
            glUniformMatrix4fv(glGetUniformLocation(depthProgram, "projection"), 1, GL_FALSE, glm::value_ptr(glm::mat4(1.0f)));
            drawScene(depthProgram);
            shadow.end(w, h);
        }

        // Pass 2: the scene from the camera, as normal, testing each pixel against the shadow map.
        glClearColor(skyColor.r, skyColor.g, skyColor.b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glUseProgram(program);
        shadow.bind(2);
        glUniform1i(glGetUniformLocation(program, "useShadows"), shadowsOn);
        glUniformMatrix4fv(glGetUniformLocation(program, "lightSpace"), 1, GL_FALSE, glm::value_ptr(lightMatrix));

        glm::mat4 view = camera.view();
        glm::mat4 projection = glm::perspective(glm::radians(camera.fov), (float)w / (float)h, 0.1f, 200.0f);
        glUniformMatrix4fv(glGetUniformLocation(program, "view"), 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(glGetUniformLocation(program, "projection"), 1, GL_FALSE, glm::value_ptr(projection));
        glUniform3fv(glGetUniformLocation(program, "lightDir"), 1, glm::value_ptr(lightDir));
        glUniform3fv(glGetUniformLocation(program, "lightColor"), 1, glm::value_ptr(lightColor));
        glUniform3fv(glGetUniformLocation(program, "ambient"), 1, glm::value_ptr(ambient));
        glUniform3fv(glGetUniformLocation(program, "viewPos"), 1, glm::value_ptr(camera.position));

        // Torch lights: positions from Props, colours flickering in step with the flames.
        // A uniform array is set in one call: its location, how many, and the first element
        // (a std::vector keeps its vec3s packed side by side, exactly as the array expects).
        const std::vector<glm::vec3>& torches = props.lights();
        int numLights = std::min((int)torches.size(), MAX_TORCH_LIGHTS);
        std::vector<glm::vec3> torchColors(numLights);
        for (int i = 0; i < numLights; i++)
            torchColors[i] = torchColor * (torchBrightness * Props::flicker(i, now));
        glUniform1i(glGetUniformLocation(program, "numLights"), numLights);
        glUniform1f(glGetUniformLocation(program, "torchRange"), torchRange);
        if (numLights > 0) {
            glUniform3fv(glGetUniformLocation(program, "torchPos"), numLights, glm::value_ptr(torches[0]));
            glUniform3fv(glGetUniformLocation(program, "torchColor"), numLights, glm::value_ptr(torchColors[0]));
        }

        drawScene(program);

        glfwSwapBuffers(window);
        glfwPollEvents();

    }
    glfwTerminate();
}
