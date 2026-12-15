#pragma once

#include "camera.h"
#include "pathtracer.h"

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

class RenderWorker {
public:
    RenderWorker(Scene& scene, const Camera& camera, int width, int height);
    ~RenderWorker();

    RenderWorker(const RenderWorker&) = delete;
    RenderWorker& operator=(const RenderWorker&) = delete;

    void request(const Camera& camera);
    void setEnvironmentIntensity(float intensity);
    void setExposureEV(float exposureEV);
    bool copyLatestImage(std::vector<std::uint8_t>& image, std::uint64_t& version);

private:
    static constexpr double renderInterval = 1.0 / 12.0;

    Scene& scene;
    PathTracer pathTracer;
    Camera requestedCamera;
    std::vector<std::uint8_t> publishedImage;
    std::optional<float> pendingEnvironmentIntensity;
    std::optional<float> pendingExposureEV;
    std::mutex mutex;
    std::condition_variable condition;
    std::uint64_t requestedGeneration = 1;
    std::uint64_t publishedVersion = 0;
    bool stopping = false;
    std::thread thread;

    void run();
};
