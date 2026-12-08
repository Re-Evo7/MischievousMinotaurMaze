#pragma once
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>

// A shadow map for one directional light (the sun, or the moon at night). Each frame:
//   1. begin(), draw the scene with the depth-only program and lightSpace() as its camera, end().
//      The texture now holds, for every texel, how far along the sunbeam the nearest surface is.
//   2. bind() it and draw normally. The fragment shader projects each pixel with the same matrix
//      and compares its own distance with the stored one: further away = something nearer is in
//      the way = in shadow.
class ShadowMap {
public:
    int size = 2048;            // texels along each side
    GLuint depthTex = 0;

    void init() {
        glGenTextures(1, &depthTex);
        glBindTexture(GL_TEXTURE_2D, depthTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0,
                     GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        // Read through a sampler2DShadow: the GPU does the depth comparison itself, and with
        // LINEAR filtering it blends the results of the 4 nearest texels, softening the edges.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        // Outside the map counts as "furthest possible" (1.0), so anything beyond it stays lit.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
        const float border[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);

        // A framebuffer is somewhere to draw other than the window. This one has only a depth
        // attachment: no colour is written at all.
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthTex, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            std::cerr << "Shadow map framebuffer is incomplete\n";
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    // The light's "camera": view x projection. Sunbeams are parallel, so the projection is
    // orthographic, a box rather than a pyramid. The box is 2*radius wide and tall, centred on
    // 'center' and looking along 'lightDir' from 2*radius back, deep enough to hold the island's
    // underside too. A bigger radius covers more but spreads the same texels thinner (blurrier).
    static glm::mat4 lightSpace(glm::vec3 center, glm::vec3 lightDir, float radius) {
        glm::vec3 eye = center - glm::normalize(lightDir) * (2.0f * radius);
        glm::mat4 view = glm::lookAt(eye, center, glm::vec3(0.0f, 1.0f, 0.0f));
        glm::mat4 proj = glm::ortho(-radius, radius, -radius, radius, 0.5f * radius, 4.0f * radius);
        return proj * view;
    }

    // Start drawing into the shadow map.
    void begin() const {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, size, size);
        glClear(GL_DEPTH_BUFFER_BIT);
        // Push the stored depths slightly away from the light (more on slopes) so a surface
        // isn't "behind itself" by rounding error: that's what causes stripy "shadow acne".
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(2.0f, 4.0f);
    }

    // Back to drawing into the window, which is w x h pixels.
    void end(int w, int h) const {
        glDisable(GL_POLYGON_OFFSET_FILL);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, w, h);
    }

    // Make the map readable by the shader's 'shadowMap' sampler on texture unit 'unit'.
    void bind(int unit) const {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, depthTex);
        glActiveTexture(GL_TEXTURE0);
    }

private:
    GLuint fbo = 0;
};
