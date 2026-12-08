#pragma once
#include <glad/glad.h>
// The only place stb_image.h is included. main.cpp defines STB_IMAGE_IMPLEMENTATION, which makes
// this header produce the library's code as well as its declarations, and that code half has no
// include guard: including it a second time would compile every function twice.
#include <stb_image.h>
#include <iostream>
#include <string>

// Send decoded RGBA pixels to the GPU as a repeating, mipmapped texture. Returns its id.
// Mipmaps are smaller copies of the image the GPU picks from for distant surfaces, so far-off
// floor tiles don't shimmer.
inline GLuint uploadTexture(const unsigned char* rgba, int w, int h) {
    GLuint id;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);   // UVs past 1 tile the image
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return id;
}

// Load an image file (jpg/png) as a texture. Returns 0, and says why, if it can't be read.
inline GLuint loadTextureFile(const std::string& path) {
    int w = 0, h = 0, n = 0;
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &n, 4);   // 4 = always give RGBA
    if (!data) {
        std::cerr << "Texture failed to load: " << path << " (" << stbi_failure_reason() << ")\n";
        return 0;
    }
    GLuint id = uploadTexture(data, w, h);
    stbi_image_free(data);
    return id;
}
