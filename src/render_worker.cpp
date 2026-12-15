#include "render_worker.h"

#include <chrono>
#include <cmath>
#include <stdexcept>

RenderWorker::RenderWorker(Scene& scene, const Camera& camera, int width, int height)
    : scene(scene),
      pathTracer(width, height),
      requestedCamera(camera),
      publishedImage(static_cast<std::size_t>(width * height * 4), 0),
      thread(&RenderWorker::run, this) {}

RenderWorker::~RenderWorker() {
    {
        std::lock_guard lock(mutex);
        stopping = true;
    }
    condition.notify_one();
    thread.join();
}

void RenderWorker::request(const Camera& camera) {
    {
        std::lock_guard lock(mutex);
        requestedCamera = camera;
        ++requestedGeneration;
    }
    condition.notify_one();
}

void RenderWorker::setEnvironmentIntensity(float intensity) {
    if (!std::isfinite(intensity) || intensity < 0.0f) {
        throw std::invalid_argument("Environment intensity must be finite and non-negative");
    }
    {
        std::lock_guard lock(mutex);
        pendingEnvironmentIntensity = intensity;
        ++requestedGeneration;
    }
    condition.notify_one();
}

void RenderWorker::setExposureEV(float exposureEV) {
    if (!std::isfinite(exposureEV) || exposureEV < -16.0f || exposureEV > 16.0f) {
        throw std::invalid_argument("Exposure EV must be finite and within [-16, 16]");
    }
    {
        std::lock_guard lock(mutex);
        pendingExposureEV = exposureEV;
        ++requestedGeneration;
    }
    condition.notify_one();
}

bool RenderWorker::copyLatestImage(std::vector<std::uint8_t>& image, std::uint64_t& version) {
    std::lock_guard lock(mutex);
    if (version == publishedVersion) {
        return false;
    }

    image = publishedImage;
    version = publishedVersion;
    return true;
}

void RenderWorker::run() {
    std::uint64_t generation = 0;
    auto previousSimulationTime = std::chrono::steady_clock::now();
    double phosphorUpdateAccumulatorSeconds = 0.0;
    auto nextRenderTime = std::chrono::steady_clock::now();
    for (;;) {
        Camera renderCamera(1.0f, Vec3f(0.0f));
        std::optional<float> environmentIntensity;
        std::optional<float> exposureEV;
        {
            std::unique_lock lock(mutex);
            condition.wait_until(lock, nextRenderTime, [&] {
                return stopping || generation != requestedGeneration;
            });
            if (stopping) {
                return;
            }

            if (generation != requestedGeneration) {
                generation = requestedGeneration;
                pathTracer.reset();
            }
            renderCamera = requestedCamera;
            environmentIntensity.swap(pendingEnvironmentIntensity);
            exposureEV.swap(pendingExposureEV);
        }

        if (environmentIntensity) {
            scene.setEnvironmentIntensity(*environmentIntensity);
        }
        if (exposureEV) {
            pathTracer.setExposureEV(*exposureEV);
        }
        const auto currentSimulationTime = std::chrono::steady_clock::now();
        const double deltaTime = std::chrono::duration<double>(
            currentSimulationTime - previousSimulationTime
        ).count();
        if (deltaTime > 0.0) {
            phosphorUpdateAccumulatorSeconds += deltaTime;
            constexpr double phosphorUpdateIntervalSeconds = 1.0 / 30.0;
            if (phosphorUpdateAccumulatorSeconds >= phosphorUpdateIntervalSeconds) {
                scene.advanceTime(phosphorUpdateAccumulatorSeconds);
                phosphorUpdateAccumulatorSeconds = 0.0;
            }
        }
        previousSimulationTime = currentSimulationTime;
        for (int sample = 0; sample < 3; ++sample) {
            pathTracer.renderPass(scene, renderCamera, 3);
        }

        {
            std::lock_guard lock(mutex);
            const auto* begin = pathTracer.getDisplayData();
            publishedImage.assign(begin, begin + publishedImage.size());
            ++publishedVersion;
        }
        nextRenderTime = std::chrono::steady_clock::now()
            + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                std::chrono::duration<double>(renderInterval)
            );
    }
}
