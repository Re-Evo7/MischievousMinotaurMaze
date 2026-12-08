# Mischievous Minotaur Maze

Zayan Khan

An OpenGL (C++) world: a randomly generated 10x10 maze on a floating island,
with a walking explorer (Stella) animated through a bone hierarchy.

## Build and run (Windows, VS Code + CMake)
Requirements: a C++ compiler (Visual Studio Build Tools), CMake, Git,
and an internet connection for the first configure.

1. Open this folder in VS Code (CMake Tools extension installed).
2. Run "CMake: Configure" and choose the Visual Studio Build Tools kit.
   The first configure downloads GLFW, GLM, Assimp and stb_image, and the
   first build compiles Assimp, so it can take several minutes.
3. Run "CMake: Build", then run the "maze" executable.

GLAD is included in include/glad and src/glad.c.
Models and textures are in assets/.

## Controls
| Key | Action |
| --- | --- |
| 1/2/3/4 | Fly / Walk / Top-down / Chase camera |
| C | Cycle camera modes |
| WASD | Move (Top-down: pan the map) |
| Mouse | Look (Chase: orbit Stella) |
| Shift | Sprint |
| Scroll | Fly/Walk: zoom. Top-down: height. Chase: distance |
| Q/E | Down / up (Fly) |
| Space | Jump (Walk) |
| Tab | Release or recapture the mouse |
| R | Generate a new maze |
| N | Toggle between day and night |
| O | Toggle shadows on/off |
| Esc | Quit |

## Code overview
- src/main.cpp: window, shaders, main loop, camera modes, drawing
- include/Model.h: loads models with Assimp; bone hierarchy and pose update
- include/Maze.h: maze data, generation and drawing
- include/Camera.h: camera initialisation
- include/CameraController.h: sets different ways to control the camera
- include/Explorer.h: creates explorer walking animation and decision making.
- include/FloatingIsland.h: creates world, genereates floating island and rocks with noise
- include/Minotaur.h: creates minotaur bob animation and decision making
- include/PathWalker.h: maze solving function
- include/Primitives.h: primitives 
- include/Props.h: loads props into world
- include/Shadow.h: shadow mapping
- include/Texture.h: texture mapping

## Credits
Models are credited in the report. Libraries: GLFW, GLAD, GLM, Assimp, stb_image.