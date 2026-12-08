cmake_minimum_required(VERSION 3.20)
project(MinotaurMaze LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

# Build every dependency as a static library, so there are no .dll files to copy next to the .exe
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

# ---- GLFW (window + input) ----
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4
    GIT_SHALLOW TRUE)

# ---- GLM (vector/matrix maths) ----
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.1
    GIT_SHALLOW TRUE)

# ---- Assimp (model file importer) ----
# Only the importers we need are built, which keeps compile time down.
set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ASSIMP_INSTALL OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
set(ASSIMP_NO_EXPORT ON CACHE BOOL "" FORCE)
set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_GLTF_IMPORTER ON CACHE BOOL "" FORCE)
FetchContent_Declare(assimp
    GIT_REPOSITORY https://github.com/assimp/assimp.git
    GIT_TAG v5.4.3
    GIT_SHALLOW TRUE)

# ---- stb_image (single header, loads PNG/JPG textures) ----
FetchContent_Declare(stb
    URL https://raw.githubusercontent.com/nothings/stb/master/stb_image.h
    DOWNLOAD_NO_EXTRACT TRUE)

FetchContent_MakeAvailable(glfw glm assimp stb)

add_executable(maze src/main.cpp src/glad.c)
target_include_directories(maze PRIVATE include ${stb_SOURCE_DIR})
target_link_libraries(maze PRIVATE glfw glm::glm assimp::assimp)

# Lets the code find the assets folder no matter where the .exe is run from
target_compile_definitions(maze PRIVATE ASSET_DIR="${CMAKE_SOURCE_DIR}/assets")