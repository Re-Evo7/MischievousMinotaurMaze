#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

struct Camera {
    glm::vec3 position{0.0f, 2.0f, 6.0f};
    float yaw   = -90.0f;
    float pitch = 0.0f;
    float moveSpeed = 4.0f;
    float lookSensitivity = 0.1f;
    float fov = 45.0f;

    glm::vec3 front{0.0f, 0.0f, -1.0f};
    glm::vec3 right{1.0f, 0.0f, 0.0f};
    const glm::vec3 worldUp{0.0f, 1.0f, 0.0f};

    Camera() { updateVectors(); }

    glm::mat4 view() const {
        return glm::lookAt(position, position + front, worldUp);
    }

    void setPreset(glm::vec3 pos, float newYaw, float newPitch) {
        position = pos;
        yaw  = newYaw;
        pitch = newPitch;
        updateVectors();
    }


private:
    void updateVectors() {
        float y = glm::radians(yaw), p = glm::radians(pitch);
        front = glm::normalize(glm::vec3(cos(y) * cos(p), sin(p), sin(y) * cos(p)));
        right = glm::normalize(glm::cross(front, worldUp));
    }
};