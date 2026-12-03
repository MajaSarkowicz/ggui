// include/scene.h
#pragma once
#include "math_types.h"
#include "spectral.h"
#include <embree3/rtcore.h>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>
#include <memory>

struct TemporalPulse {
    // A zero duration is an impulse; positive durations describe a normalized rectangular pulse.
    double startTimeSeconds = 0.0;
    double durationSeconds = 0.0;

    bool isValid() const {
        return std::isfinite(startTimeSeconds)
            && std::isfinite(durationSeconds)
            && durationSeconds >= 0.0;
    }
};

struct Material {
    // Emission is scene-relative radiance per nm, or pulse-integrated radiance when pulse is set.
    // Albedo is dimensionless reflectance.
    SpectralDistribution emission;
    SpectralDistribution albedo;
    std::optional<TemporalPulse> pulse;
    bool checkerboard = false;
    bool isEmissive() const { return emission.maximumValue() > 0.0f; }
};

struct AreaLightSample {
    Vec3f position;
    Vec3f normal;
    float emissionPerNm;
    std::optional<TemporalPulse> pulse;
    float pdfArea = 0.0f;
};

struct HomogeneousMedium {
    // Scene distances are meters; both coefficients are in inverse meters.
    float groupIndex = 1.0f;
    float absorptionCoefficientPerMeter = 0.0f;
    float scatteringCoefficientPerMeter = 0.0f;

    bool isValid() const {
        return std::isfinite(groupIndex) && groupIndex > 0.0f
            && std::isfinite(absorptionCoefficientPerMeter)
            && absorptionCoefficientPerMeter >= 0.0f
            && std::isfinite(scatteringCoefficientPerMeter)
            && scatteringCoefficientPerMeter >= 0.0f;
    }
};

class Scene {
public:
    Scene();
    ~Scene();
    
    void addTriangleMesh(const std::vector<Vec3f>& vertices, const std::vector<Index3>& indices, const Material& mat);
    void setMedium(const HomogeneousMedium& medium);
    const HomogeneousMedium& getMedium() const;
    void commit();
    Intersection intersect(const Ray& ray) const;
    const Material& getMaterial(int geomID) const;
    std::optional<AreaLightSample> sampleLight(
        float wavelengthNm,
        float select,
        float u,
        float v
    ) const;
    float lightPdfSolidAngle(const Vec3f& referencePoint, const Intersection& lightHit) const;

private:
    struct LightTriangle {
        Vec3f a;
        Vec3f b;
        Vec3f c;
        Vec3f normal;
        SpectralDistribution emission;
        std::optional<TemporalPulse> pulse;
        float cumulativeArea;
        unsigned int geomID;
        std::uint32_t primID;
    };

    RTCDevice device;
    RTCScene scene;
    std::vector<Material> materials;
    std::vector<LightTriangle> lights;
    float totalLightArea = 0.0f;
    HomogeneousMedium medium;
};