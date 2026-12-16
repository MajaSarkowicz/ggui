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

struct PhosphorProperties {
    // Fraction of incident radiant power absorbed into excitation.
    SpectralDistribution absorption;
    // Photon probability density over wavelength; normalized by Scene.
    SpectralDistribution emissionPhotonSpectrum{1.0f};
    // Emitted photons per excitation event.
    double quantumYield = 0.8;
    double lifetimeSeconds = 25.0;
    // Excited sites per square meter and energy stored per excited site.
    double siteDensityPerSquareMeter = 1e15;
    double excitationEnergyJoules = 3e-19;
};

struct Material {
    // Emission uses W/(m^2 sr nm), or pulse-integrated radiance when pulse is set.
    // Albedo and phosphor absorption are dimensionless fractions.
    SpectralDistribution emission;
    SpectralDistribution albedo;
    std::optional<TemporalPulse> pulse;
    std::optional<PhosphorProperties> phosphor;
    bool checkerboard = false;
    bool isEmissive() const {
        return emission.maximumValue() > 0.0f;
    }
    bool hasEmissionPotential() const {
        return emission.maximumValue() > 0.0f || phosphor.has_value();
    }
};

struct PhosphorEnergyBalance {
    // Values are per unit surface area over the most recent simulation step.
    double absorbedEnergyJoulesPerSquareMeter = 0.0;
    double emittedEnergyJoulesPerSquareMeter = 0.0;
    double storedEnergyChangeJoulesPerSquareMeter = 0.0;
};

struct AreaLightSample {
    Vec3f position;
    Vec3f normal;
    float emissionPerNm;
    std::optional<TemporalPulse> pulse;
    unsigned int geomID;
    std::uint32_t primID;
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
    
    unsigned int addTriangleMesh(
        const std::vector<Vec3f>& vertices,
        const std::vector<Index3>& indices,
        const Material& mat
    );
    void setMedium(const HomogeneousMedium& medium);
    const HomogeneousMedium& getMedium() const;
    // The environment spectrum is spectral radiance, scaled by the intensity.
    void setEnvironmentSpectrum(const SpectralDistribution& spectrum);
    void setEnvironmentIntensity(float intensity);
    float getEnvironmentIntensity() const;
    float getEnvironmentRadiancePerNm(float wavelengthNm) const;
    void setLightEnabled(unsigned int geomID, bool enabled);
    // Drives populations from the sky and enabled, non-phosphorescent area lights.
    void advanceTime(double deltaTimeSeconds);
    double getSimulationTimeSeconds() const;
    double getPhosphorPopulation(unsigned int geomID, std::uint32_t primID) const;
    double getPhosphorExcitationRatePerSecond(unsigned int geomID, std::uint32_t primID) const;
    PhosphorEnergyBalance getPhosphorEnergyBalance(
        unsigned int geomID,
        std::uint32_t primID
    ) const;
    float getEmissionRadiancePerNm(
        unsigned int geomID,
        std::uint32_t primID,
        float wavelengthNm
    ) const;
    float getPhosphorEmissionEnergyPerNm(
        unsigned int geomID,
        std::uint32_t primID,
        float wavelengthNm,
        double startTimeSeconds,
        double endTimeSeconds
    ) const;
    float getStaticEmissionPerNm(unsigned int geomID, float wavelengthNm) const;
    bool hasEmission(unsigned int geomID, std::uint32_t primID) const;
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
    struct SurfaceTriangle {
        Vec3f center;
        Vec3f normal;
        float area;
    };

    struct LightTriangle {
        Vec3f a;
        Vec3f b;
        Vec3f c;
        Vec3f normal;
        std::optional<TemporalPulse> pulse;
        float cumulativeArea;
        unsigned int geomID;
        std::uint32_t primID;
    };

    RTCDevice device;
    RTCScene scene;
    std::vector<Material> materials;
    std::vector<bool> lightEnabled;
    std::vector<std::vector<SurfaceTriangle>> surfaces;
    std::vector<std::vector<double>> phosphorPopulations;
    std::vector<std::vector<double>> phosphorStepInitialPopulations;
    std::vector<std::vector<double>> phosphorExcitationRates;
    std::vector<std::vector<PhosphorEnergyBalance>> phosphorEnergyBalances;
    std::vector<double> emissionSpectrumNormalizations;
    std::vector<double> meanEmissionPhotonEnergies;
    std::vector<LightTriangle> lights;
    float totalLightArea = 0.0f;
    HomogeneousMedium medium;
    SpectralDistribution environmentSpectrum{1.0f};
    float environmentIntensity = 1.0f;
    double simulationTimeSeconds = 0.0;
    double lastTimeStepStartSeconds = 0.0;
    double lastTimeStepSeconds = 0.0;
};