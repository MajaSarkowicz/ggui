#include "render_worker.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>
#include <tbb/global_control.h>
#include <GLFW/glfw3.h>

namespace {

// Strong daylight illumination makes diffuse reflection dominate the
// phosphorescent component; OFF switches to dark-adaptation exposure.
constexpr float demoSkyIntensity = 4.5f;
constexpr float skyOnExposureEV = -0.5f;
constexpr float skyOffExposureEV = 3.8f;

struct RenderControls {
    Camera* camera;
    RenderWorker* renderer;
    bool dragging = false;
    bool hasLastCursorPosition = false;
    double lastX = 0.0;
    double lastY = 0.0;
    bool skyEnabled = true;
    float exposureEV = skyOnExposureEV;
};

RenderControls* getControls(GLFWwindow* window) {
    return static_cast<RenderControls*>(glfwGetWindowUserPointer(window));
}

void onCursorMove(GLFWwindow* window, double x, double y) {
    RenderControls* controls = getControls(window);
    if (!controls) {
        return;
    }
    if (!controls->hasLastCursorPosition) {
        controls->lastX = x;
        controls->lastY = y;
        controls->hasLastCursorPosition = true;
        return;
    }

    if (controls->dragging) {
        controls->camera->look(
            static_cast<float>(x - controls->lastX) * 0.0025f,
            static_cast<float>(controls->lastY - y) * 0.0025f
        );
        controls->renderer->request(*controls->camera);
    }
    controls->lastX = x;
    controls->lastY = y;
}

void onMouseButton(GLFWwindow* window, int button, int action, int) {
    if (button != GLFW_MOUSE_BUTTON_LEFT) {
        return;
    }
    RenderControls* controls = getControls(window);
    if (!controls) {
        return;
    }

    controls->dragging = action == GLFW_PRESS;
    glfwGetCursorPos(window, &controls->lastX, &controls->lastY);
    controls->hasLastCursorPosition = true;
}

void onKey(GLFWwindow* window, int key, int, int action, int) {
    if (key != GLFW_KEY_L || action != GLFW_PRESS) {
        return;
    }

    RenderControls* controls = getControls(window);
    if (!controls) {
        return;
    }
    controls->skyEnabled = !controls->skyEnabled;
    controls->exposureEV =
        controls->skyEnabled ? skyOnExposureEV : skyOffExposureEV;
    controls->renderer->setEnvironmentIntensity(
        controls->skyEnabled ? demoSkyIntensity : 0.0f
    );
    controls->renderer->setExposureEV(controls->exposureEV);
    glfwSetWindowTitle(
        window,
        controls->skyEnabled
            ? "Sphere Path Tracer | Spectral sky: ON | L: toggle sky | WASD: move | Space/C: up/down | Left-drag: look"
            : "Sphere Path Tracer | Spectral sky: OFF | L: toggle sky | WASD: move | Space/C: up/down | Left-drag: look"
    );
}

void generateSphere(
    float radius,
    const Vec3f& center,
    int rings,
    int sectors,
    std::vector<Vec3f>& vertices,
    std::vector<Index3>& indices
) {
    constexpr float pi = 3.14159265359f;

    for (int ring = 0; ring <= rings; ++ring) {
        const float phi = static_cast<float>(ring) / rings * pi;
        for (int sector = 0; sector <= sectors; ++sector) {
            const float theta = static_cast<float>(sector) / sectors * 2.0f * pi;
            vertices.emplace_back(
                center.x + radius * std::cos(theta) * std::sin(phi),
                center.y + radius * std::cos(phi),
                center.z + radius * std::sin(theta) * std::sin(phi)
            );
        }
    }

    for (int ring = 0; ring < rings; ++ring) {
        for (int sector = 0; sector < sectors; ++sector) {
            const auto current = static_cast<unsigned int>(ring * (sectors + 1) + sector);
            const auto next = current + static_cast<unsigned int>(sectors + 1);
            indices.emplace_back(current, next, current + 1);
            indices.emplace_back(current + 1, next, next + 1);
        }
    }
}

} // namespace

int main() {
    constexpr int imageWidth = 320;
    constexpr int imageHeight = 240;

    Scene scene;
    scene.setEnvironmentSpectrum({
        {360.0f, 0.65f}, {420.0f, 0.85f}, {480.0f, 1.0f},
        {550.0f, 1.0f}, {600.0f, 0.98f}, {650.0f, 0.92f},
        {700.0f, 0.85f}, {830.0f, 0.65f}
    });
    scene.setEnvironmentIntensity(demoSkyIntensity);

    Material sphereMaterial;
    sphereMaterial.albedo = {
        {360.0f, 0.80f}, {380.0f, 0.80f}, {415.0f, 0.80f},
        {465.0f, 0.80f}, {500.0f, 0.82f}, {520.0f, 0.85f},
        {550.0f, 0.82f}, {565.0f, 0.80f}, {830.0f, 0.80f}
    };
    PhosphorProperties phosphor;
    phosphor.absorption = {
        {360.0f, 0.0f}, {380.0f, 0.0f}, {400.0f, 0.12f},
        {415.0f, 0.20f}, {435.0f, 0.15f}, {465.0f, 0.0f},
        {830.0f, 0.0f}
    };
    // SrAl2O4:Eu,Dy-style green emission band, supported from 485 to 565 nm.
    phosphor.emissionPhotonSpectrum = {
        {485.0f, 0.0f}, {520.0f, 1.0f}, {565.0f, 0.0f}
    };
    // Optional blue-turquoise BGW9 variant: 455-530 nm, peak at 488 nm.
    // phosphor.emissionPhotonSpectrum = {
    //     {455.0f, 0.0f}, {488.0f, 1.0f}, {530.0f, 0.0f}
    // };
    phosphor.quantumYield = 0.8;
    phosphor.lifetimeSeconds = 25.0;
    phosphor.siteDensityPerSquareMeter = 1.2e22;
    phosphor.excitationEnergyJoules = 3.2e-19;
    sphereMaterial.phosphor = phosphor;

    std::vector<Vec3f> vertices;
    std::vector<Index3> indices;
    generateSphere(1.5f, Vec3f(0.0f, 0.0f, 4.0f), 12, 16, vertices, indices);

    scene.addTriangleMesh(vertices, indices, sphereMaterial);

    Material groundMaterial;
    groundMaterial.albedo = 0.72f;
    groundMaterial.checkerboard = true;
    const std::vector<Vec3f> groundVertices = {
        Vec3f(-100.0f, -1.6f, -100.0f),
        Vec3f(100.0f, -1.6f, -100.0f),
        Vec3f(100.0f, -1.6f, 100.0f),
        Vec3f(-100.0f, -1.6f, 100.0f)
    };
    const std::vector<Index3> groundIndices = {
        Index3(0, 2, 1),
        Index3(0, 3, 2)
    };
    scene.addTriangleMesh(groundVertices, groundIndices, groundMaterial);

    scene.commit();

    if (!glfwInit()) {
        std::cerr << "Failed to initialize GLFW\n";
        return 1;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    GLFWwindow* window = glfwCreateWindow(
        960,
        720,
        "Sphere Path Tracer | Spectral sky: ON | L: toggle sky | WASD: move | Left-drag: look",
        nullptr,
        nullptr
    );
    if (!window) {
        std::cerr << "Failed to create a window\n";
        glfwTerminate();
        return 1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    Camera camera(static_cast<float>(imageWidth) / imageHeight, Vec3f(0.0f, 0.0f, 0.0f));
    RenderWorker renderer(scene, camera, imageWidth, imageHeight);
    RenderControls controls{&camera, &renderer};
    glfwSetWindowUserPointer(window, &controls);
    glfwSetCursorPosCallback(window, onCursorMove);
    glfwSetMouseButtonCallback(window, onMouseButton);
    glfwSetKeyCallback(window, onKey);

    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        GL_RGBA,
        imageWidth,
        imageHeight,
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        nullptr
    );

    glDisable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);

    double previousFrameTime = glfwGetTime();
    std::uint64_t imageVersion = 0;
    std::vector<std::uint8_t> latestImage;
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        const double currentFrameTime = glfwGetTime();
        const float deltaTime = static_cast<float>(currentFrameTime - previousFrameTime);
        previousFrameTime = currentFrameTime;

        Vec3f movement(0.0f);
        if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) movement.z += 1.0f;
        if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) movement.z -= 1.0f;
        if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) movement.x += 1.0f;
        if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) movement.x -= 1.0f;
        if (glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS) movement.y += 1.0f;
        if (glfwGetKey(window, GLFW_KEY_C) == GLFW_PRESS) movement.y -= 1.0f;

        if (length(movement) > 0.0f) {
            movement = normalize(movement) * (3.0f * deltaTime);
            camera.moveLocal(movement);
            renderer.request(camera);
        }

        if (renderer.copyLatestImage(latestImage, imageVersion)) {
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexSubImage2D(
                GL_TEXTURE_2D,
                0,
                0,
                0,
                imageWidth,
                imageHeight,
                GL_RGBA,
                GL_UNSIGNED_BYTE,
                latestImage.data()
            );
        }

        int framebufferWidth;
        int framebufferHeight;
        glfwGetFramebufferSize(window, &framebufferWidth, &framebufferHeight);
        glViewport(0, 0, framebufferWidth, framebufferHeight);
        glClear(GL_COLOR_BUFFER_BIT);

        glBegin(GL_QUADS);
        glTexCoord2f(0.0f, 1.0f);
        glVertex2f(-1.0f, -1.0f);
        glTexCoord2f(1.0f, 1.0f);
        glVertex2f(1.0f, -1.0f);
        glTexCoord2f(1.0f, 0.0f);
        glVertex2f(1.0f, 1.0f);
        glTexCoord2f(0.0f, 0.0f);
        glVertex2f(-1.0f, 1.0f);
        glEnd();

        glfwSwapBuffers(window);
    }

    glDeleteTextures(1, &texture);
    glfwDestroyWindow(window);
    glfwTerminate();
}
