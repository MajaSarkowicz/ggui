
#pragma once

#include "scene.h"
#include "camera.h"

#include <tbb/parallel_for.h>
#include <vector>
#include <random>
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <optional>
#include <stdexcept>

struct TransientFilmConfig {
    int binCount = 0;
    double startTimeSeconds = 0.0;
    double binWidthSeconds = 1e-10;

    bool isValid() const {
        return binCount >= 0
            && std::isfinite(startTimeSeconds)
            && std::isfinite(binWidthSeconds)
            && binWidthSeconds > 0.0;
    }
};

class PathTracer {
public:

    PathTracer(int w, int h, const TransientFilmConfig& filmConfig = {})
        : width(w), height(h), transientFilmConfig(filmConfig)
    {
        if (width <= 0 || height <= 0 || !transientFilmConfig.isValid()) {
            throw std::invalid_argument("Invalid image dimensions or transient film configuration");
        }
        accumulationBuffer.resize(
            width * height,
            Vec3f(0.0f)
        );

        displayBuffer.resize(
            width * height * 4,
            0
        );
        transientBuffer.resize(
            static_cast<std::size_t>(width)
                * static_cast<std::size_t>(height)
                * static_cast<std::size_t>(transientFilmConfig.binCount),
            Vec3f(0.0f)
        );
    }

    void renderPass(
        const Scene& scene,
        const Camera& camera,
        int maxDepth
    ) {
        const int currentSample = ++sampleCount;

        tbb::parallel_for(0, height, [&](int y) {

            for (int x = 0; x < width; ++x) {

                // Osobny generator dla każdego piksela
                std::uint64_t seed = static_cast<std::uint64_t>(
                    static_cast<std::uint64_t>(y * width + x) + 1u
                );
                seed ^= static_cast<std::uint64_t>(currentSample) * 0x9e3779b97f4a7c15ULL;
                seed ^= seed >> 30;
                seed *= 0xbf58476d1ce4e5b9ULL;
                seed ^= seed >> 27;
                seed *= 0x94d049bb133111ebULL;
                seed ^= seed >> 31;
                std::mt19937 rng(static_cast<unsigned int>(seed));

                float u = (x + generateFloat(rng))
                    / static_cast<float>(width);

                float v = (y + generateFloat(rng))
                    / static_cast<float>(height);

                Ray ray = camera.generateRay(u, v);
                WavelengthSample wavelength = sampleVisibleWavelength(rng);
                const int idx = y * width + x;

                const float radiancePerNm = tracePath(
                    ray,
                    scene,
                    rng,
                    0,
                    maxDepth,
                    0.0f,
                    Vec3f(0.0f),
                    wavelength,
                    static_cast<std::size_t>(idx),
                    0.0,
                    1.0f
                );
                const Vec3f xyz = spectralRadianceToXYZ(radiancePerNm, wavelength);

                accumulationBuffer[idx] += xyz;

                Vec3f avg =
                    accumulationBuffer[idx]
                    / static_cast<float>(currentSample);
                avg = xyzToLinearSrgb(avg);
                avg *= exposureScale;
                avg.x /= 1.0f + avg.x;
                avg.y /= 1.0f + avg.y;
                avg.z /= 1.0f + avg.z;
                avg.x = linearToSrgb(std::max(0.0f, avg.x));
                avg.y = linearToSrgb(std::max(0.0f, avg.y));
                avg.z = linearToSrgb(std::max(0.0f, avg.z));

                displayBuffer[idx * 4 + 0] =
                    static_cast<uint8_t>(avg.x * 255.0f);

                displayBuffer[idx * 4 + 1] =
                    static_cast<uint8_t>(avg.y * 255.0f);

                displayBuffer[idx * 4 + 2] =
                    static_cast<uint8_t>(avg.z * 255.0f);

                displayBuffer[idx * 4 + 3] = 255;
            }
        });
    }

    void reset() {

        std::fill(
            accumulationBuffer.begin(),
            accumulationBuffer.end(),
            Vec3f(0.0f)
        );

        std::fill(
            displayBuffer.begin(),
            displayBuffer.end(),
            0
        );
        std::fill(
            transientBuffer.begin(),
            transientBuffer.end(),
            Vec3f(0.0f)
        );

        sampleCount = 0;
    }

    const uint8_t* getDisplayData() const {
        return displayBuffer.data();
    }

    int getSampleCount() const {
        return sampleCount;
    }

    int getTransientBinCount() const {
        return transientFilmConfig.binCount;
    }

    void setExposureEV(float exposureEV) {
        if (!std::isfinite(exposureEV) || exposureEV < -16.0f || exposureEV > 16.0f) {
            throw std::invalid_argument("Exposure EV must be finite and within [-16, 16]");
        }
        exposureScale = std::pow(2.0f, exposureEV);
    }

    // Transient bins contain time-integrated XYZ energy, averaged over render samples.
    Vec3f getTransientBin(int x, int y, int bin) const {
        if (x < 0 || x >= width || y < 0 || y >= height
            || bin < 0 || bin >= transientFilmConfig.binCount) {
            throw std::out_of_range("Transient film coordinates are outside the image");
        }
        if (sampleCount == 0) {
            throw std::logic_error("No samples have been rendered");
        }

        const std::size_t pixel = static_cast<std::size_t>(y * width + x);
        const std::size_t index = pixel
            * static_cast<std::size_t>(transientFilmConfig.binCount)
            + static_cast<std::size_t>(bin);
        return transientBuffer.at(index) / static_cast<float>(sampleCount);
    }

    Vec3f getLinearPixel(int x, int y) const {
        return xyzToLinearSrgb(getLinearXYZ(x, y));
    }

    Vec3f getLinearXYZ(int x, int y) const {
        if (x < 0 || x >= width || y < 0 || y >= height) {
            throw std::out_of_range("Pixel coordinates are outside the image");
        }
        if (sampleCount == 0) {
            throw std::logic_error("No samples have been rendered");
        }

        const int index = y * width + x;
        return accumulationBuffer.at(static_cast<std::size_t>(index))
            / static_cast<float>(sampleCount);
    }

private:

    int width;
    int height;
    int sampleCount = 0;
    float exposureScale = 1.0f;
    TransientFilmConfig transientFilmConfig;

    std::vector<Vec3f> accumulationBuffer;
    std::vector<uint8_t> displayBuffer;
    std::vector<Vec3f> transientBuffer;

    float generateFloat(std::mt19937& rng) {

        return std::uniform_real_distribution<float>(
            0.0f, 1.0f
        )(rng);
    }

    static float powerHeuristic(float firstPdf, float secondPdf) {
        if (secondPdf <= 0.0f) {
            return 1.0f;
        }
        if (firstPdf <= 0.0f) {
            return 0.0f;
        }
        const float firstSquared = firstPdf * firstPdf;
        const float secondSquared = secondPdf * secondPdf;
        return firstSquared / (firstSquared + secondSquared);
    }

    void recordTransientContribution(
        std::size_t pixelIndex,
        float radiancePerNm,
        double pathLengthMeters,
        const TemporalPulse& pulse,
        const WavelengthSample& wavelength,
        float groupIndex
    ) {
        if (transientBuffer.empty() || radiancePerNm <= 0.0f) {
            return;
        }

        constexpr double speedOfLightMetersPerSecond = 299792458.0;
        const double pulseStart = pulse.startTimeSeconds
            + pathLengthMeters * static_cast<double>(groupIndex)
                / speedOfLightMetersPerSecond;
        const auto addBin = [&](int bin, double energyFraction) {
            if (bin < 0 || bin >= transientFilmConfig.binCount || energyFraction <= 0.0) {
                return;
            }
            const std::size_t index = pixelIndex
                    * static_cast<std::size_t>(transientFilmConfig.binCount)
                + static_cast<std::size_t>(bin);
            transientBuffer[index] += spectralRadianceToXYZ(
                radiancePerNm * static_cast<float>(energyFraction),
                wavelength
            );
        };

        if (pulse.durationSeconds == 0.0) {
            const double relativeTime = (pulseStart - transientFilmConfig.startTimeSeconds)
                / transientFilmConfig.binWidthSeconds;
            if (relativeTime >= 0.0 && relativeTime < transientFilmConfig.binCount) {
                addBin(static_cast<int>(std::floor(relativeTime)), 1.0);
            }
            return;
        }

        const double pulseEnd = pulseStart + pulse.durationSeconds;
        for (int bin = 0; bin < transientFilmConfig.binCount; ++bin) {
            const double binStart = transientFilmConfig.startTimeSeconds
                + bin * transientFilmConfig.binWidthSeconds;
            const double binEnd = binStart + transientFilmConfig.binWidthSeconds;
            const double overlap = std::max(
                0.0,
                std::min(pulseEnd, binEnd) - std::max(pulseStart, binStart)
            );
            addBin(bin, overlap / pulse.durationSeconds);
        }
    }

    void recordPhosphorTransientContribution(
        const Scene& scene,
        std::size_t pixelIndex,
        unsigned int geomID,
        std::uint32_t primID,
        float radianceScale,
        double pathLengthMeters,
        float groupIndex,
        const WavelengthSample& wavelength
    ) {
        if (transientBuffer.empty() || radianceScale <= 0.0f) {
            return;
        }

        constexpr double speedOfLightMetersPerSecond = 299792458.0;
        const double timeOfFlightSeconds = pathLengthMeters
            * static_cast<double>(groupIndex) / speedOfLightMetersPerSecond;
        for (int bin = 0; bin < transientFilmConfig.binCount; ++bin) {
            const double binStartSeconds = transientFilmConfig.startTimeSeconds
                + bin * transientFilmConfig.binWidthSeconds;
            const double binEndSeconds = binStartSeconds
                + transientFilmConfig.binWidthSeconds;
            const float emittedEnergyPerNm = scene.getPhosphorEmissionEnergyPerNm(
                geomID,
                primID,
                wavelength.wavelengthNm,
                binStartSeconds - timeOfFlightSeconds,
                binEndSeconds - timeOfFlightSeconds
            );
            if (emittedEnergyPerNm <= 0.0f) {
                continue;
            }

            const std::size_t index = pixelIndex
                    * static_cast<std::size_t>(transientFilmConfig.binCount)
                + static_cast<std::size_t>(bin);
            transientBuffer[index] += spectralRadianceToXYZ(
                radianceScale * emittedEnergyPerNm,
                wavelength
            );
        }
    }

    float traceMediumScatter(
        const Ray& ray,
        const Scene& scene,
        std::mt19937& rng,
        int depth,
        int maxDepth,
        WavelengthSample& wavelength,
        std::size_t pixelIndex,
        double traveledDistanceMeters,
        float pathThroughput,
        float scatterDistance
    ) {
        constexpr float pi = 3.14159265359f;
        constexpr float rayOffset = 0.001f;
        const HomogeneousMedium& medium = scene.getMedium();
        const float absorptionTransmittance = std::exp(
            -medium.absorptionCoefficientPerMeter * scatterDistance
        );
        float directLighting = 0.0f;
        const std::optional<AreaLightSample> light = scene.sampleLight(
            wavelength.wavelengthNm,
            generateFloat(rng),
            generateFloat(rng),
            generateFloat(rng)
        );

        if (light) {
            const Vec3f point = ray.origin + ray.direction * scatterDistance;
            const Vec3f toLight = light->position - point;
            const float distanceSquared = dot(toLight, toLight);
            if (distanceSquared > 0.0f && light->pdfArea > 0.0f) {
                const float distance = std::sqrt(distanceSquared);
                const Vec3f lightDirection = toLight / distance;
                const float lightCosine = std::max(dot(light->normal, -lightDirection), 0.0f);
                if (lightCosine > 0.0f && distance > 2.0f * rayOffset) {
                    const Ray shadowRay{
                        point + lightDirection * rayOffset,
                        rayOffset,
                        lightDirection,
                        distance - 2.0f * rayOffset
                    };
                    if (!scene.intersect(shadowRay).hit) {
                        const float lightPdf = light->pdfArea
                            * distanceSquared / lightCosine;
                        const float phasePdf = 1.0f / (4.0f * pi);
                        const float weight = powerHeuristic(lightPdf, phasePdf);
                        const float scale = phasePdf * lightCosine * weight
                            / (distanceSquared * light->pdfArea);
                        const float extinction = medium.absorptionCoefficientPerMeter
                            + medium.scatteringCoefficientPerMeter;
                        const float lightTransmittance = std::exp(-extinction * distance);
                        directLighting = light->emissionPerNm * scale * lightTransmittance;
                        if (light->pulse) {
                            recordTransientContribution(
                                pixelIndex,
                                pathThroughput * absorptionTransmittance * directLighting,
                                traveledDistanceMeters + scatterDistance + distance,
                                *light->pulse,
                                wavelength,
                                medium.groupIndex
                            );
                        }
                    }
                }
            }
        }

        const float z = 1.0f - 2.0f * generateFloat(rng);
        const float phi = 2.0f * pi * generateFloat(rng);
        const float radial = std::sqrt(std::max(0.0f, 1.0f - z * z));
        const Vec3f direction(
            radial * std::cos(phi),
            radial * std::sin(phi),
            z
        );
        const Vec3f point = ray.origin + ray.direction * scatterDistance;
        const float phasePdf = 1.0f / (4.0f * pi);
        const Ray scattered{
            point + direction * rayOffset,
            rayOffset,
            direction,
            1e8f
        };
        const float incoming = tracePath(
            scattered,
            scene,
            rng,
            depth + 1,
            maxDepth,
            phasePdf,
            point,
            wavelength,
            pixelIndex,
            traveledDistanceMeters + scatterDistance + rayOffset,
            pathThroughput * absorptionTransmittance
        );
        return absorptionTransmittance * (directLighting + incoming);
    }

    // Losowanie kierunku na półkuli cosinusowej
    Vec3f sampleCosineHemisphere(
        const Vec3f& normal,
        std::mt19937& rng
    ) {

        const float PI = 3.14159265359f;

        float r1 = generateFloat(rng);
        float r2 = generateFloat(rng);

        float phi = 2.0f * PI * r1;

        float r = std::sqrt(r2);

        float x = r * std::cos(phi);
        float y = r * std::sin(phi);
        float z = std::sqrt(1.0f - r2);

        Vec3f helper =
            std::abs(normal.x) > 0.9f
            ? Vec3f(0, 1, 0)
            : Vec3f(1, 0, 0);

        Vec3f tangent = normalize(cross(helper, normal));

        Vec3f bitangent = cross(normal, tangent);

        return normalize(
            tangent * x +
            bitangent * y +
            normal * z
        );
    }

    float tracePath(
        const Ray& ray,
        const Scene& scene,
        std::mt19937& rng,
        int depth,
        int maxDepth,
        float previousBsdfPdf,
        const Vec3f& previousPoint,
        WavelengthSample& wavelength,
        std::size_t pixelIndex,
        double traveledDistanceMeters,
        float pathThroughput
    ) {

        if (depth >= maxDepth) {
            return 0.0f;
        }

        const HomogeneousMedium& medium = scene.getMedium();
        Intersection isect = scene.intersect(ray);
        if (medium.scatteringCoefficientPerMeter > 0.0f) {
            const float scatterDistance = -std::log(1.0f - generateFloat(rng))
                / medium.scatteringCoefficientPerMeter;
            const float segmentLimit = isect.hit ? isect.t : ray.tfar;
            if (scatterDistance < segmentLimit) {
                return traceMediumScatter(
                    ray,
                    scene,
                    rng,
                    depth,
                    maxDepth,
                    wavelength,
                    pixelIndex,
                    traveledDistanceMeters,
                    pathThroughput,
                    scatterDistance
                );
            }
        }

        if (!isect.hit) {
            const float sky = 0.5f * (ray.direction.y + 1.0f);
            const float transmittance = std::exp(
                -medium.absorptionCoefficientPerMeter * ray.tfar
            );
            return scene.getEnvironmentRadiancePerNm(wavelength.wavelengthNm)
                * (0.85f * (1.0f - sky) + 0.35f * sky)
                * transmittance;
        }

        const float segmentTransmittance = std::exp(
            -medium.absorptionCoefficientPerMeter * isect.t
        );
        const double distanceAtHitMeters = traveledDistanceMeters + isect.t;
        const Material& mat =
            scene.getMaterial(isect.geomID);

        if (mat.phosphor
            && scene.getPhosphorPopulation(
                static_cast<unsigned int>(isect.geomID),
                static_cast<std::uint32_t>(isect.primID)
            ) > 0.0) {
            wavelength = sampleSpectralWavelength(
                rng,
                mat.phosphor->emissionPhotonSpectrum
            );
        }

        float phosphorEmission = 0.0f;
        if (scene.hasEmission(isect.geomID, static_cast<std::uint32_t>(isect.primID))) {
            const float lightPdf = depth == 0
                ? 0.0f
                : scene.lightPdfSolidAngle(previousPoint, isect);
            const float emissionPerNm = scene.getEmissionRadiancePerNm(
                static_cast<unsigned int>(isect.geomID),
                static_cast<std::uint32_t>(isect.primID),
                wavelength.wavelengthNm
            )
                * powerHeuristic(previousBsdfPdf, lightPdf);
            if (!mat.phosphor) {
                if (mat.pulse) {
                    recordTransientContribution(
                        pixelIndex,
                        pathThroughput * segmentTransmittance * emissionPerNm,
                        distanceAtHitMeters,
                        *mat.pulse,
                        wavelength,
                        medium.groupIndex
                    );
                }
                return segmentTransmittance * emissionPerNm;
            }

            phosphorEmission = emissionPerNm;
            recordPhosphorTransientContribution(
                scene,
                pixelIndex,
                static_cast<unsigned int>(isect.geomID),
                static_cast<std::uint32_t>(isect.primID),
                pathThroughput * segmentTransmittance
                    * powerHeuristic(previousBsdfPdf, lightPdf),
                distanceAtHitMeters,
                medium.groupIndex,
                wavelength
            );
            if (mat.pulse) {
                const float staticEmissionPerNm = scene.getStaticEmissionPerNm(
                    static_cast<unsigned int>(isect.geomID),
                    wavelength.wavelengthNm
                );
                recordTransientContribution(
                    pixelIndex,
                    pathThroughput * segmentTransmittance
                        * staticEmissionPerNm
                        * powerHeuristic(previousBsdfPdf, lightPdf),
                    distanceAtHitMeters,
                    *mat.pulse,
                    wavelength,
                    medium.groupIndex
                );
            }
        }

        float albedo = mat.albedo.evaluate(wavelength.wavelengthNm);
        if (mat.checkerboard) {
            const int tileX = static_cast<int>(std::floor(isect.p.x / 2.0f));
            const int tileZ = static_cast<int>(std::floor(isect.p.z / 2.0f));
            if ((tileX + tileZ) % 2 != 0) {
                albedo *= 0.65f;
            }
        }

        constexpr float pi = 3.14159265359f;
        float directLighting = 0.0f;
        const std::optional<AreaLightSample> light = scene.sampleLight(
            wavelength.wavelengthNm,
            generateFloat(rng),
            generateFloat(rng),
            generateFloat(rng)
        );
        if (light) {
            const Vec3f toLight = light->position - isect.p;
            const float distanceSquared = dot(toLight, toLight);
            if (distanceSquared > 0.0f && light->pdfArea > 0.0f) {
                const float distance = std::sqrt(distanceSquared);
                const Vec3f lightDirection = toLight / distance;
                const float surfaceCosine = std::max(dot(isect.n, lightDirection), 0.0f);
                const float lightCosine = std::max(dot(light->normal, -lightDirection), 0.0f);
                if (surfaceCosine > 0.0f && lightCosine > 0.0f) {
                    constexpr float rayOffset = 0.001f;
                    const Vec3f shadowOrigin = isect.p + isect.n * rayOffset;
                    const Vec3f shadowToLight = light->position - shadowOrigin;
                    const float shadowDistance = length(shadowToLight);
                    if (shadowDistance > 2.0f * rayOffset) {
                        const Ray shadowRay{
                            shadowOrigin,
                            rayOffset,
                            shadowToLight / shadowDistance,
                            shadowDistance - rayOffset
                        };
                        if (!scene.intersect(shadowRay).hit) {
                            const float lightPdf = light->pdfArea
                                * distanceSquared / lightCosine;
                            const float bsdfPdf = surfaceCosine / pi;
                            const float weight = powerHeuristic(lightPdf, bsdfPdf);
                            const float scale = surfaceCosine * lightCosine * weight
                                / (pi * distanceSquared * light->pdfArea);
                            const float lightTransmittance = std::exp(
                                -(medium.absorptionCoefficientPerMeter
                                    + medium.scatteringCoefficientPerMeter) * distance
                            );
                            const float lightScale = scale * lightTransmittance;
                            directLighting = albedo * light->emissionPerNm
                                * lightScale;
                            if (light->pulse) {
                                const float staticDirectLighting = albedo
                                    * scene.getStaticEmissionPerNm(
                                        light->geomID,
                                        wavelength.wavelengthNm
                                    )
                                    * lightScale;
                                recordTransientContribution(
                                    pixelIndex,
                                    pathThroughput * segmentTransmittance
                                        * staticDirectLighting,
                                    distanceAtHitMeters + distance,
                                    *light->pulse,
                                    wavelength,
                                    medium.groupIndex
                                );
                            }
                            recordPhosphorTransientContribution(
                                scene,
                                pixelIndex,
                                light->geomID,
                                light->primID,
                                pathThroughput * segmentTransmittance
                                    * albedo * lightScale,
                                distanceAtHitMeters + distance,
                                medium.groupIndex,
                                wavelength
                            );
                        }
                    }
                }
            }
        }

        constexpr float rayOffset = 0.001f;
        Ray scattered;
        scattered.origin = isect.p + isect.n * rayOffset;
        scattered.direction = sampleCosineHemisphere(isect.n, rng);

        const float bsdfPdf = std::max(dot(isect.n, scattered.direction), 0.0f) / pi;
        const double offsetDistanceMeters = rayOffset
            * std::max(dot(isect.n, scattered.direction), 0.0f);
        float incoming = tracePath(
            scattered,
            scene,
            rng,
            depth + 1,
            maxDepth,
            bsdfPdf,
            isect.p,
            wavelength,
            pixelIndex,
            distanceAtHitMeters + offsetDistanceMeters,
            pathThroughput * segmentTransmittance * albedo
        );

        return segmentTransmittance
            * (phosphorEmission + directLighting + albedo * incoming);
    }
};
