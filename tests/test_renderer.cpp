#include "pathtracer.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void addPlane(Scene& scene, float z, float halfExtent, const Material& material) {
    const std::vector<Vec3f> vertices = {
        Vec3f(-halfExtent, -halfExtent, z),
        Vec3f(halfExtent, -halfExtent, z),
        Vec3f(halfExtent, halfExtent, z),
        Vec3f(-halfExtent, halfExtent, z)
    };
    const std::vector<Index3> indices = {
        Index3(0, 2, 1),
        Index3(0, 3, 2)
    };
    scene.addTriangleMesh(vertices, indices, material);
}

Vec3f integrateSpectralXYZ(const SpectralDistribution& spectrum, float scale) {
    Vec3f integral(0.0f);
    constexpr float stepNm = 1.0f;
    const float yIntegral = cie1931IntegratedResponse().y;
    for (float wavelength = visibleWavelengthMinNm;
         wavelength <= visibleWavelengthMaxNm;
         wavelength += stepNm) {
        const float endpointWeight =
            wavelength == visibleWavelengthMinNm || wavelength == visibleWavelengthMaxNm
            ? 0.5f
            : 1.0f;
        integral += cie1931ColorMatching(wavelength)
            * (spectrum.evaluate(wavelength) * scale * endpointWeight * stepNm / yIntegral);
    }
    return integral;
}

void testEmissiveReferenceImage() {
    constexpr int width = 8;
    constexpr int height = 8;
    constexpr int sampleCount = 512;
    constexpr float emission = 0.5f;

    Scene scene;
    Material emitter;
    emitter.emission = emission;
    addPlane(scene, 4.0f, 10.0f, emitter);
    scene.commit();

    PathTracer tracer(width, height);
    const Camera camera(1.0f, Vec3f(0.0f));
    for (int sample = 0; sample < sampleCount; ++sample) {
        tracer.renderPass(scene, camera, 1);
    }

    require(tracer.getSampleCount() == sampleCount, "Reference render sample count is wrong");
    const Vec3f expectedXYZ = integrateSpectralXYZ(emitter.emission, 1.0f);
    Vec3f meanXYZ(0.0f);
    const std::uint8_t* image = tracer.getDisplayData();
    for (int pixel = 0; pixel < width * height; ++pixel) {
        meanXYZ += tracer.getLinearXYZ(pixel % width, pixel / width);
        require(image[pixel * 4 + 3] == 255, "Rendered pixel alpha is not opaque");
    }
    meanXYZ /= static_cast<float>(width * height);
    require(length(meanXYZ - expectedXYZ) < 0.025f,
            "Flat-spectrum emitter differs from its analytic XYZ response");
}

void testLambertianConvergence() {
    constexpr int width = 8;
    constexpr int height = 8;
    constexpr int earlySampleCount = 64;
    constexpr int finalSampleCount = 1024;
    Scene scene;
    Material diffuse;
    diffuse.albedo = {
        {360.0f, 0.2f},
        {595.0f, 0.8f},
        {830.0f, 0.3f}
    };
    const Vec3f expectedXYZ = integrateSpectralXYZ(diffuse.albedo, 0.6f);
    addPlane(scene, 2.0f, 100.0f, diffuse);
    scene.commit();

    PathTracer tracer(width, height);
    const Camera camera(1.0f, Vec3f(0.0f));
    float earlyRmse = 0.0f;
    float finalRmse = 0.0f;

    for (int sample = 1; sample <= finalSampleCount; ++sample) {
        tracer.renderPass(scene, camera, 2);
        if (sample != earlySampleCount && sample != finalSampleCount) {
            continue;
        }

        float squaredError = 0.0f;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const Vec3f estimate = tracer.getLinearXYZ(x, y);
                squaredError += std::pow(estimate.x - expectedXYZ.x, 2.0f);
                squaredError += std::pow(estimate.y - expectedXYZ.y, 2.0f);
                squaredError += std::pow(estimate.z - expectedXYZ.z, 2.0f);
            }
        }

        const float rmse = std::sqrt(
            squaredError / static_cast<float>(width * height * 3)
        );
        if (sample == earlySampleCount) {
            earlyRmse = rmse;
        } else {
            finalRmse = rmse;
        }
    }

    require(finalRmse < 0.025f, "Lambertian render did not converge to the analytic mean");
    require(finalRmse < earlyRmse, "Lambertian render error did not decrease with more samples");
}

void testAreaLightIlluminatesDiffuseSurface() {
    constexpr int width = 8;
    constexpr int height = 8;
    constexpr int sampleCount = 128;

    const Camera camera(1.0f, Vec3f(0.0f));
    const auto renderMeanLuminance = [&](const Scene& scene) {
        PathTracer tracer(width, height);
        for (int sample = 0; sample < sampleCount; ++sample) {
            tracer.renderPass(scene, camera, 1);
        }

        float meanLuminance = 0.0f;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const Vec3f pixel = tracer.getLinearPixel(x, y);
                meanLuminance += pixel.x + pixel.y + pixel.z;
            }
        }
        return meanLuminance / static_cast<float>(width * height * 3);
    };

    Material diffuse;
    diffuse.albedo = 0.8f;
    Material emitter;
    emitter.emission = 4.0f;
    emitter.pulse = TemporalPulse{0.0, 0.0};
    const std::vector<Vec3f> lightVertices = {
        Vec3f(2.0f, -1.0f, 0.8f),
        Vec3f(2.0f, -1.0f, 1.2f),
        Vec3f(2.0f, 1.0f, 1.2f),
        Vec3f(2.0f, 1.0f, 0.8f)
    };
    const std::vector<Index3> lightIndices = {
        Index3(0, 1, 2),
        Index3(0, 2, 3)
    };

    Scene litScene;
    addPlane(litScene, 2.0f, 100.0f, diffuse);
    litScene.addTriangleMesh(lightVertices, lightIndices, emitter);
    litScene.commit();
    const float litMean = renderMeanLuminance(litScene);
    require(litMean > 0.01f, "Area light did not illuminate the diffuse surface");

    PathTracer transientTracer(width, height, {48, 0.0, 1e-9});
    for (int sample = 0; sample < sampleCount; ++sample) {
        transientTracer.renderPass(litScene, camera, 1);
    }
    float transientLightEnergy = 0.0f;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            for (int bin = 0; bin < transientTracer.getTransientBinCount(); ++bin) {
                const Vec3f value = transientTracer.getTransientBin(x, y, bin);
                transientLightEnergy += value.x + value.y + value.z;
            }
        }
    }
    require(transientLightEnergy > 0.01f,
            "Pulsed area light did not contribute to the transient film");

    Scene shadowedScene;
    addPlane(shadowedScene, 2.0f, 100.0f, diffuse);
    shadowedScene.addTriangleMesh(lightVertices, lightIndices, emitter);
    const std::vector<Vec3f> blockerVertices = {
        Vec3f(1.0f, -10.0f, 0.0f),
        Vec3f(1.0f, 10.0f, 0.0f),
        Vec3f(1.0f, 10.0f, 2.0f),
        Vec3f(1.0f, -10.0f, 2.0f)
    };
    const std::vector<Index3> blockerIndices = {
        Index3(0, 1, 2),
        Index3(0, 2, 3)
    };
    shadowedScene.addTriangleMesh(blockerVertices, blockerIndices, diffuse);
    shadowedScene.commit();
    const float shadowedMean = renderMeanLuminance(shadowedScene);
    require(shadowedMean < litMean * 0.1f, "Area light shadow did not block direct illumination");
}

void testSpectralSamplingAndInterpolation() {
    const SpectralDistribution reflectance = {
        {400.0f, 0.2f},
        {500.0f, 0.8f}
    };
    require(std::abs(reflectance.evaluate(450.0f) - 0.5f) < 1e-6f,
            "Spectral distribution interpolation is incorrect");

    std::mt19937 rng(42);
    const WavelengthSample wavelength = sampleVisibleWavelength(rng);
    require(wavelength.wavelengthNm >= visibleWavelengthMinNm
                && wavelength.wavelengthNm < visibleWavelengthMaxNm,
            "Wavelength sample is outside the visible range");
    require(std::abs(wavelength.pdfPerNm
                         - 1.0f / (visibleWavelengthMaxNm - visibleWavelengthMinNm))
                < 1e-8f,
            "Wavelength sample PDF is incorrect");

    constexpr float radiance = 2.0f;
    const Vec3f measured = spectralRadianceToXYZ(radiance, wavelength);
    const Vec3f expected = cie1931ColorMatching(wavelength.wavelengthNm)
        * (radiance / (wavelength.pdfPerNm * cie1931IntegratedResponse().y));
    require(length(measured - expected) < 1e-5f,
            "Wavelength estimator does not apply the detector response and PDF weight");

    bool rejectedNegativeSpectrum = false;
    try {
        const SpectralDistribution invalid(-0.1f);
        (void)invalid;
    } catch (const std::invalid_argument&) {
        rejectedNegativeSpectrum = true;
    }
    require(rejectedNegativeSpectrum, "Negative spectral values must be rejected");

    Material invalidReflectance;
    invalidReflectance.albedo = 1.1f;
    Scene scene;
    bool rejectedReflectance = false;
    try {
        scene.addTriangleMesh({}, {}, invalidReflectance);
    } catch (const std::invalid_argument&) {
        rejectedReflectance = true;
    }
    require(rejectedReflectance, "Reflectance above one must be rejected");
}

void testTransientFlightTimeAndMediumAttenuation() {
    constexpr int width = 8;
    constexpr int height = 8;
    constexpr int sampleCount = 8;
    constexpr int binCount = 40;
    constexpr double binWidthSeconds = 1e-9;
    const Camera camera(1.0f, Vec3f(0.0f));
    const TransientFilmConfig filmConfig{binCount, 0.0, binWidthSeconds};

    const auto addPulsedEmitter = [](Scene& scene, const HomogeneousMedium& medium) {
        scene.setMedium(medium);
        Material emitter;
        emitter.emission = 1.0f;
        emitter.pulse = TemporalPulse{2e-9, 2.5e-9};
        addPlane(scene, 4.0f, 100.0f, emitter);
        scene.commit();
    };

    Scene vacuumScene;
    Scene absorbingScene;
    addPulsedEmitter(vacuumScene, HomogeneousMedium{});
    addPulsedEmitter(absorbingScene, HomogeneousMedium{1.5f, 0.12f});
    PathTracer vacuumTracer(width, height, filmConfig);
    PathTracer absorbingTracer(width, height, filmConfig);
    float vacuumEnergy = 0.0f;
    float absorbingEnergy = 0.0f;
    bool foundTimeOfFlight = false;

    for (int sample = 0; sample < sampleCount; ++sample) {
        vacuumTracer.renderPass(vacuumScene, camera, 1);
        absorbingTracer.renderPass(absorbingScene, camera, 1);
    }

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            Vec3f vacuumHistogram(0.0f);
            Vec3f absorbingHistogram(0.0f);
            for (int bin = 0; bin < binCount; ++bin) {
                const Vec3f vacuumValue = vacuumTracer.getTransientBin(x, y, bin);
                const Vec3f absorbingValue = absorbingTracer.getTransientBin(x, y, bin);
                vacuumHistogram += vacuumValue;
                absorbingHistogram += absorbingValue;
                if (bin >= 22 && bin <= 30
                    && (absorbingValue.x + absorbingValue.y + absorbingValue.z) > 0.0f) {
                    foundTimeOfFlight = true;
                }
                if (bin < 21 || bin > 30) {
                    require(length(absorbingValue) < 1e-6f,
                            "Transient pulse arrived outside its expected flight-time window");
                }
            }

            const Vec3f vacuumSteady = vacuumTracer.getLinearXYZ(x, y);
            const Vec3f absorbingSteady = absorbingTracer.getLinearXYZ(x, y);
            require(length(vacuumHistogram - vacuumSteady) < 1e-5f,
                    "Vacuum transient bins did not conserve pulse energy");
            require(length(absorbingHistogram - absorbingSteady) < 1e-5f,
                    "Medium transient bins did not conserve attenuated pulse energy");
            vacuumEnergy += vacuumSteady.x + vacuumSteady.y + vacuumSteady.z;
            absorbingEnergy += absorbingSteady.x + absorbingSteady.y + absorbingSteady.z;
        }
    }

    require(foundTimeOfFlight, "Impulse response did not record a delayed pulse");
    const float attenuationRatio = absorbingEnergy / vacuumEnergy;
    require(attenuationRatio > 0.54f && attenuationRatio < 0.64f,
            "Homogeneous-medium absorption did not follow Beer-Lambert attenuation");

    Scene scatteringScene;
    scatteringScene.setMedium(HomogeneousMedium{1.2f, 0.02f, 0.08f});
    Material scatteringEmitter;
    scatteringEmitter.emission = 1.0f;
    scatteringEmitter.pulse = TemporalPulse{0.0, 0.0};
    addPlane(scatteringScene, 4.0f, 5.0f, scatteringEmitter);
    scatteringScene.commit();
    PathTracer scatteringTracer(width, height, {64, 0.0, 2e-9});
    for (int sample = 0; sample < sampleCount; ++sample) {
        scatteringTracer.renderPass(scatteringScene, camera, 3);
    }
    float scatteringEnergy = 0.0f;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            for (int bin = 0; bin < scatteringTracer.getTransientBinCount(); ++bin) {
                const Vec3f value = scatteringTracer.getTransientBin(x, y, bin);
                scatteringEnergy += value.x + value.y + value.z;
            }
        }
    }
    require(std::isfinite(scatteringEnergy) && scatteringEnergy > 0.0f,
            "Scattering medium did not propagate pulsed radiance");

    bool rejectedInvalidMedium = false;
    try {
        absorbingScene.setMedium(HomogeneousMedium{1.0f, 0.0f, -0.1f});
    } catch (const std::invalid_argument&) {
        rejectedInvalidMedium = true;
    }
    require(rejectedInvalidMedium, "Invalid homogeneous-medium parameters must be rejected");
}

} // namespace

int main() {
    testSpectralSamplingAndInterpolation();
    testEmissiveReferenceImage();
    testLambertianConvergence();
    testAreaLightIlluminatesDiffuseSurface();
    testTransientFlightTimeAndMediumAttenuation();
    std::cout << "Renderer reference and convergence tests passed\n";
}
