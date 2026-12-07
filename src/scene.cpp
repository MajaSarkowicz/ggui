// src/scene.cpp
#include "scene.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace {

constexpr double planckConstant = 6.62607015e-34;
constexpr double speedOfLightMetersPerSecond = 299792458.0;
constexpr double pi = 3.14159265358979323846;

double integrateSpectrum(const SpectralDistribution& spectrum) {
    double integral = 0.0;
    constexpr double stepNm = 1.0;
    for (double wavelength = visibleWavelengthMinNm;
         wavelength <= visibleWavelengthMaxNm;
         wavelength += stepNm) {
        const double weight =
            wavelength == visibleWavelengthMinNm || wavelength == visibleWavelengthMaxNm
            ? 0.5
            : 1.0;
        integral += spectrum.evaluate(static_cast<float>(wavelength)) * weight * stepNm;
    }
    return integral;
}

double meanPhotonEnergy(const SpectralDistribution& photonSpectrum) {
    double energyIntegral = 0.0;
    constexpr double stepNm = 1.0;
    for (double wavelength = visibleWavelengthMinNm;
         wavelength <= visibleWavelengthMaxNm;
         wavelength += stepNm) {
        const double weight =
            wavelength == visibleWavelengthMinNm || wavelength == visibleWavelengthMaxNm
            ? 0.5
            : 1.0;
        const double wavelengthMeters = wavelength * 1e-9;
        energyIntegral += photonSpectrum.evaluate(static_cast<float>(wavelength))
            * (planckConstant * speedOfLightMetersPerSecond / wavelengthMeters)
            * weight * stepNm;
    }
    const double normalization = integrateSpectrum(photonSpectrum);
    return normalization > 0.0 ? energyIntegral / normalization : 0.0;
}

void validatePhosphor(const Material& material) {
    if (!material.phosphor) {
        return;
    }
    const PhosphorProperties& phosphor = *material.phosphor;
    if (phosphor.absorption.maximumValue() > 1.0f
        || !std::isfinite(phosphor.quantumYield)
        || phosphor.quantumYield < 0.0 || phosphor.quantumYield > 1.0
        || !std::isfinite(phosphor.lifetimeSeconds) || phosphor.lifetimeSeconds <= 0.0
        || !std::isfinite(phosphor.siteDensityPerSquareMeter)
        || phosphor.siteDensityPerSquareMeter <= 0.0
        || !std::isfinite(phosphor.excitationEnergyJoules)
        || phosphor.excitationEnergyJoules <= 0.0) {
        throw std::invalid_argument("Invalid phosphor absorption, yield, lifetime, or population parameters");
    }
    const double emissionNormalization = integrateSpectrum(phosphor.emissionPhotonSpectrum);
    if (emissionNormalization <= 0.0
        || phosphor.quantumYield * meanPhotonEnergy(phosphor.emissionPhotonSpectrum)
            > phosphor.excitationEnergyJoules * (1.0 + 1e-6)) {
        throw std::invalid_argument("Phosphor emission violates photon normalization or energy balance");
    }

    for (int wavelength = static_cast<int>(visibleWavelengthMinNm);
         wavelength <= static_cast<int>(visibleWavelengthMaxNm);
         ++wavelength) {
        const float lambda = static_cast<float>(wavelength);
        if (material.albedo.evaluate(lambda) + phosphor.absorption.evaluate(lambda) > 1.0f + 1e-6f) {
            throw std::invalid_argument("Phosphor absorption plus material reflectance must not exceed one");
        }
    }
}

} // namespace

Scene::Scene() {
    device = rtcNewDevice(nullptr);
    scene = rtcNewScene(device);
}

Scene::~Scene() {
    rtcReleaseScene(scene);
    rtcReleaseDevice(device);
}

unsigned int Scene::addTriangleMesh(
    const std::vector<Vec3f>& vertices,
    const std::vector<Index3>& indices,
    const Material& mat
) {
    if (mat.albedo.maximumValue() > 1.0f) {
        throw std::invalid_argument("Material reflectance must not exceed one");
    }
    validatePhosphor(mat);
    if (mat.pulse && !mat.pulse->isValid()) {
        throw std::invalid_argument("Temporal pulse start and duration must be finite and duration non-negative");
    }

    RTCGeometry geom = rtcNewGeometry(device, RTC_GEOMETRY_TYPE_TRIANGLE);
    
    Vec3f* vertexBuffer = (Vec3f*)rtcSetNewGeometryBuffer(geom, RTC_BUFFER_TYPE_VERTEX, 0, RTC_FORMAT_FLOAT3, sizeof(Vec3f), vertices.size());
    std::copy(vertices.begin(), vertices.end(), vertexBuffer);
    
    auto* indexBuffer = static_cast<std::uint32_t*>(
        rtcSetNewGeometryBuffer(geom, RTC_BUFFER_TYPE_INDEX, 0, RTC_FORMAT_UINT3, 3 * sizeof(std::uint32_t), indices.size()));
    for (std::size_t i = 0; i < indices.size(); ++i) {
        indexBuffer[3 * i] = indices[i].x;
        indexBuffer[3 * i + 1] = indices[i].y;
        indexBuffer[3 * i + 2] = indices[i].z;
    }
    
    rtcCommitGeometry(geom);
    unsigned int geomID = rtcAttachGeometry(scene, geom);
    rtcReleaseGeometry(geom);
    
    if (geomID >= materials.size()) materials.resize(geomID + 1);
    materials[geomID] = mat;
    lightEnabled.resize(geomID + 1, true);
    surfaces.resize(geomID + 1);
    phosphorPopulations.resize(geomID + 1);
    phosphorStepInitialPopulations.resize(geomID + 1);
    phosphorExcitationRates.resize(geomID + 1);
    phosphorEnergyBalances.resize(geomID + 1);
    emissionSpectrumNormalizations.resize(geomID + 1, 0.0);
    meanEmissionPhotonEnergies.resize(geomID + 1, 0.0);
    surfaces[geomID].resize(indices.size());
    phosphorPopulations[geomID].assign(indices.size(), 0.0);
    phosphorStepInitialPopulations[geomID].assign(indices.size(), 0.0);
    phosphorExcitationRates[geomID].assign(indices.size(), 0.0);
    phosphorEnergyBalances[geomID].assign(indices.size(), PhosphorEnergyBalance{});
    if (mat.phosphor) {
        emissionSpectrumNormalizations[geomID] =
            1.0 / integrateSpectrum(mat.phosphor->emissionPhotonSpectrum);
        meanEmissionPhotonEnergies[geomID] =
            meanPhotonEnergy(mat.phosphor->emissionPhotonSpectrum);
    }

    for (std::size_t i = 0; i < indices.size(); ++i) {
        const Index3& index = indices[i];
        const Vec3f& a = vertices[index.x];
        const Vec3f& b = vertices[index.y];
        const Vec3f& c = vertices[index.z];
        const Vec3f crossProduct = cross(b - a, c - a);
        const float twiceArea = length(crossProduct);
        if (twiceArea <= 0.0f) {
            continue;
        }

        const Vec3f normal = crossProduct / twiceArea;
        const float area = 0.5f * twiceArea;
        surfaces[geomID][i] = {
            (a + b + c) / 3.0f,
            normal,
            area
        };
        if (mat.hasEmissionPotential()) {
            totalLightArea += area;
            lights.push_back({
                a,
                b,
                c,
                normal,
                mat.pulse,
                totalLightArea,
                geomID,
                static_cast<std::uint32_t>(i)
            });
        }
    }
    return geomID;
}

void Scene::setMedium(const HomogeneousMedium& mediumValue) {
    if (!mediumValue.isValid()) {
        throw std::invalid_argument("Medium group index and absorption must be valid");
    }
    medium = mediumValue;
}

const HomogeneousMedium& Scene::getMedium() const {
    return medium;
}

void Scene::setEnvironmentSpectrum(const SpectralDistribution& spectrum) {
    environmentSpectrum = spectrum;
}

void Scene::setEnvironmentIntensity(float intensity) {
    if (!std::isfinite(intensity) || intensity < 0.0f) {
        throw std::invalid_argument("Environment intensity must be finite and non-negative");
    }
    environmentIntensity = intensity;
}

float Scene::getEnvironmentIntensity() const {
    return environmentIntensity;
}

float Scene::getEnvironmentRadiancePerNm(float wavelengthNm) const {
    if (!std::isfinite(wavelengthNm) || wavelengthNm <= 0.0f) {
        throw std::invalid_argument("Environment wavelength must be finite and positive");
    }
    return environmentIntensity * environmentSpectrum.evaluate(wavelengthNm);
}

void Scene::setLightEnabled(unsigned int geomID, bool enabled) {
    if (geomID >= materials.size()) {
        throw std::out_of_range("Geometry ID is outside the scene");
    }
    lightEnabled[geomID] = enabled;
}

double Scene::getSimulationTimeSeconds() const {
    return simulationTimeSeconds;
}

double Scene::getPhosphorPopulation(unsigned int geomID, std::uint32_t primID) const {
    return phosphorPopulations.at(geomID).at(primID);
}

double Scene::getPhosphorExcitationRatePerSecond(
    unsigned int geomID,
    std::uint32_t primID
) const {
    return phosphorExcitationRates.at(geomID).at(primID);
}

PhosphorEnergyBalance Scene::getPhosphorEnergyBalance(
    unsigned int geomID,
    std::uint32_t primID
) const {
    return phosphorEnergyBalances.at(geomID).at(primID);
}

float Scene::getStaticEmissionPerNm(unsigned int geomID, float wavelengthNm) const {
    if (!lightEnabled.at(geomID)) {
        return 0.0f;
    }
    return materials.at(geomID).emission.evaluate(wavelengthNm);
}

float Scene::getEmissionRadiancePerNm(
    unsigned int geomID,
    std::uint32_t primID,
    float wavelengthNm
) const {
    if (!std::isfinite(wavelengthNm) || wavelengthNm <= 0.0f) {
        throw std::invalid_argument("Emission wavelength must be finite and positive");
    }
    const Material& material = materials.at(geomID);
    float radiance = getStaticEmissionPerNm(geomID, wavelengthNm);
    if (material.phosphor) {
        const double population = phosphorPopulations.at(geomID).at(primID);
        const PhosphorProperties& phosphor = *material.phosphor;
        const double photonEnergy = planckConstant * speedOfLightMetersPerSecond
            / (wavelengthNm * 1e-9);
        const double emittedPowerPerArea = phosphor.siteDensityPerSquareMeter
            * population / phosphor.lifetimeSeconds
            * phosphor.quantumYield * photonEnergy
            * phosphor.emissionPhotonSpectrum.evaluate(wavelengthNm)
            * emissionSpectrumNormalizations.at(geomID);
        radiance += static_cast<float>(emittedPowerPerArea / pi);
    }
    return radiance;
}

float Scene::getPhosphorEmissionEnergyPerNm(
    unsigned int geomID,
    std::uint32_t primID,
    float wavelengthNm,
    double startTimeSeconds,
    double endTimeSeconds
) const {
    if (!std::isfinite(wavelengthNm) || wavelengthNm <= 0.0f
        || !std::isfinite(startTimeSeconds) || !std::isfinite(endTimeSeconds)
        || endTimeSeconds < startTimeSeconds) {
        throw std::invalid_argument("Phosphor emission wavelength and interval must be valid");
    }
    const Material& material = materials.at(geomID);
    if (!material.phosphor || lastTimeStepSeconds <= 0.0) {
        return 0.0f;
    }

    const double intervalStart = std::clamp(
        startTimeSeconds - lastTimeStepStartSeconds,
        0.0,
        lastTimeStepSeconds
    );
    const double intervalEnd = std::clamp(
        endTimeSeconds - lastTimeStepStartSeconds,
        0.0,
        lastTimeStepSeconds
    );
    if (intervalEnd <= intervalStart) {
        return 0.0f;
    }

    const PhosphorProperties& phosphor = *material.phosphor;
    const double excitationRate = phosphorExcitationRates.at(geomID).at(primID);
    const double inverseLifetime = 1.0 / phosphor.lifetimeSeconds;
    const double totalRate = excitationRate + inverseLifetime;
    const double equilibriumPopulation = excitationRate / totalRate;
    const double initialPopulation =
        phosphorStepInitialPopulations.at(geomID).at(primID);
    const double decayedPopulation = (
        equilibriumPopulation * (intervalEnd - intervalStart)
        + (initialPopulation - equilibriumPopulation)
            * (std::exp(-totalRate * intervalStart)
                - std::exp(-totalRate * intervalEnd)) / totalRate
    ) * inverseLifetime;
    const double wavelengthMeters = wavelengthNm * 1e-9;
    const double energyPerAreaPerNm = phosphor.siteDensityPerSquareMeter
        * decayedPopulation * phosphor.quantumYield
        * planckConstant * speedOfLightMetersPerSecond / wavelengthMeters
        * phosphor.emissionPhotonSpectrum.evaluate(wavelengthNm)
        * emissionSpectrumNormalizations.at(geomID) / pi;
    return static_cast<float>(energyPerAreaPerNm);
}

bool Scene::hasEmission(unsigned int geomID, std::uint32_t primID) const {
    const Material& material = materials.at(geomID);
    if (lightEnabled.at(geomID) && material.emission.maximumValue() > 0.0f) {
        return true;
    }
    return material.phosphor
        && phosphorPopulations.at(geomID).at(primID) > 0.0
        && material.phosphor->quantumYield > 0.0;
}

void Scene::advanceTime(double deltaTimeSeconds) {
    if (!std::isfinite(deltaTimeSeconds) || deltaTimeSeconds < 0.0) {
        throw std::invalid_argument("Simulation time step must be finite and non-negative");
    }
    if (deltaTimeSeconds == 0.0) {
        return;
    }
    if (!std::isfinite(simulationTimeSeconds + deltaTimeSeconds)) {
        throw std::overflow_error("Simulation time exceeded the supported range");
    }

    constexpr float rayOffset = 0.001f;
    const double extinction = medium.absorptionCoefficientPerMeter
        + medium.scatteringCoefficientPerMeter;
    std::vector<std::vector<double>> excitationRates(materials.size());
    std::vector<std::vector<double>> meanExcitationEnergies(materials.size());
    for (unsigned int geomID = 0; geomID < materials.size(); ++geomID) {
        excitationRates[geomID].resize(surfaces[geomID].size(), 0.0);
        meanExcitationEnergies[geomID].resize(surfaces[geomID].size(), 0.0);
    }
    constexpr std::size_t visibleSampleCount =
        static_cast<std::size_t>(visibleWavelengthMaxNm - visibleWavelengthMinNm) + 1;
    std::vector<std::vector<float>> sourceSpectra(
        lights.size(),
        std::vector<float>(visibleSampleCount, 0.0f)
    );
    std::vector<std::size_t> excitationLightIndices;
    for (std::size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex) {
        const LightTriangle& source = lights[lightIndex];
        if (materials[source.geomID].phosphor || !lightEnabled[source.geomID]) {
            continue;
        }
        excitationLightIndices.push_back(lightIndex);
        for (std::size_t wavelengthIndex = 0;
             wavelengthIndex < visibleSampleCount;
             ++wavelengthIndex) {
            const float wavelength = visibleWavelengthMinNm
                + static_cast<float>(wavelengthIndex);
            sourceSpectra[lightIndex][wavelengthIndex] = getEmissionRadiancePerNm(
                source.geomID,
                source.primID,
                wavelength
            );
        }
    }

    for (unsigned int geomID = 0; geomID < materials.size(); ++geomID) {
        const Material& material = materials[geomID];
        if (!material.phosphor) {
            continue;
        }

        const PhosphorProperties& phosphor = *material.phosphor;
        const double siteDensity = phosphor.siteDensityPerSquareMeter;
        for (std::uint32_t primID = 0; primID < surfaces[geomID].size(); ++primID) {
            const SurfaceTriangle& target = surfaces[geomID][primID];
            if (target.area <= 0.0f) {
                continue;
            }

            struct VisibleSource {
                std::size_t lightIndex;
                double geometryFactor;
            };
            std::vector<VisibleSource> visibleSources;
            for (const std::size_t lightIndex : excitationLightIndices) {
                const LightTriangle& source = lights[lightIndex];

                const Vec3f sourceCenter = (source.a + source.b + source.c) / 3.0f;
                const Vec3f toSource = sourceCenter - target.center;
                const float distanceSquared = dot(toSource, toSource);
                if (distanceSquared <= 0.0f) {
                    continue;
                }

                const float distance = std::sqrt(distanceSquared);
                const Vec3f direction = toSource / distance;
                const float lightCosine = std::max(dot(source.normal, -direction), 0.0f);
                const float surfaceCosine = std::abs(dot(target.normal, direction));
                if (lightCosine <= 0.0f || surfaceCosine <= 0.0f
                    || distance <= 2.0f * rayOffset) {
                    continue;
                }

                const Ray shadowRay{
                    target.center + direction * rayOffset,
                    rayOffset,
                    direction,
                    distance - 2.0f * rayOffset
                };
                if (intersect(shadowRay).hit) {
                    continue;
                }

                const float twiceSourceArea = length(cross(
                    source.b - source.a,
                    source.c - source.a
                ));
                const double transmittance = std::exp(-extinction * distance);
                const double geometryFactor = 0.5 * twiceSourceArea
                    * lightCosine * surfaceCosine * transmittance / distanceSquared;
                visibleSources.push_back({lightIndex, geometryFactor});
            }

            double absorbedPowerPerArea = 0.0;
            double absorbedPhotonRatePerArea = 0.0;
            constexpr double wavelengthStepNm = 1.0;
            for (std::size_t wavelengthIndex = 0;
                 wavelengthIndex < visibleSampleCount;
                 ++wavelengthIndex) {
                const double wavelengthNm = visibleWavelengthMinNm
                    + static_cast<double>(wavelengthIndex);
                const double endpointWeight =
                    wavelengthNm == visibleWavelengthMinNm
                        || wavelengthNm == visibleWavelengthMaxNm
                    ? 0.5
                    : 1.0;
                const float wavelength = static_cast<float>(wavelengthNm);
                double incidentRadiancePerNm = pi
                    * getEnvironmentRadiancePerNm(wavelength);
                for (const VisibleSource& source : visibleSources) {
                    incidentRadiancePerNm += source.geometryFactor
                        * sourceSpectra[source.lightIndex][wavelengthIndex];
                }

                const double absorbedRadiance = incidentRadiancePerNm
                    * phosphor.absorption.evaluate(wavelength)
                    * endpointWeight * wavelengthStepNm;
                absorbedPowerPerArea += absorbedRadiance;
                absorbedPhotonRatePerArea += absorbedRadiance
                    * (wavelengthNm * 1e-9)
                    / (planckConstant * speedOfLightMetersPerSecond);
            }

            const double excitationRate = absorbedPhotonRatePerArea / siteDensity;
            const double meanExcitationPhotonEnergy = absorbedPhotonRatePerArea > 0.0
                ? absorbedPowerPerArea / absorbedPhotonRatePerArea
                : 0.0;
            if (excitationRate > 0.0
                && meanExcitationPhotonEnergy + 1e-30 < phosphor.excitationEnergyJoules) {
                throw std::invalid_argument(
                    "Excitation light photon energy is below the phosphor excitation energy"
                );
            }
            excitationRates[geomID][primID] = excitationRate;
            meanExcitationEnergies[geomID][primID] = meanExcitationPhotonEnergy;
        }
    }

    for (unsigned int geomID = 0; geomID < materials.size(); ++geomID) {
        const Material& material = materials[geomID];
        if (!material.phosphor) {
            continue;
        }
        const PhosphorProperties& phosphor = *material.phosphor;
        const double siteDensity = phosphor.siteDensityPerSquareMeter;
        for (std::uint32_t primID = 0; primID < surfaces[geomID].size(); ++primID) {
            if (surfaces[geomID][primID].area <= 0.0f) {
                continue;
            }
            const double excitationRate = excitationRates[geomID][primID];
            const double meanExcitationPhotonEnergy = meanExcitationEnergies[geomID][primID];
            const double oldPopulation = phosphorPopulations[geomID][primID];
            const double inverseLifetime = 1.0 / phosphor.lifetimeSeconds;
            const double totalRate = excitationRate + inverseLifetime;
            const double equilibriumPopulation = excitationRate / totalRate;
            const double decay = std::exp(-totalRate * deltaTimeSeconds);
            const double newPopulation = equilibriumPopulation
                + (oldPopulation - equilibriumPopulation) * decay;
            const double decayedPopulation = (
                equilibriumPopulation * deltaTimeSeconds
                + (oldPopulation - equilibriumPopulation) * (1.0 - decay) / totalRate
            ) * inverseLifetime;
            const double absorbedEventsPerSite = std::max(
                newPopulation - oldPopulation + decayedPopulation,
                0.0
            );

            phosphorPopulations[geomID][primID] = std::clamp(newPopulation, 0.0, 1.0);
            phosphorStepInitialPopulations[geomID][primID] = oldPopulation;
            phosphorExcitationRates[geomID][primID] = excitationRate;
            phosphorEnergyBalances[geomID][primID] = {
                siteDensity * absorbedEventsPerSite * meanExcitationPhotonEnergy,
                siteDensity * decayedPopulation * phosphor.quantumYield
                    * meanEmissionPhotonEnergies[geomID],
                siteDensity * (newPopulation - oldPopulation)
                    * phosphor.excitationEnergyJoules
            };
            const PhosphorEnergyBalance& balance =
                phosphorEnergyBalances[geomID][primID];
            const double heatLoss = balance.absorbedEnergyJoulesPerSquareMeter
                - balance.emittedEnergyJoulesPerSquareMeter
                - balance.storedEnergyChangeJoulesPerSquareMeter;
            if (heatLoss < -1e-12) {
                throw std::logic_error("Phosphor update violated the energy balance");
            }
        }
    }

    lastTimeStepStartSeconds = simulationTimeSeconds;
    lastTimeStepSeconds = deltaTimeSeconds;
    simulationTimeSeconds += deltaTimeSeconds;
}

void Scene::commit() {
    rtcCommitScene(scene);
}

Intersection Scene::intersect(const Ray& ray) const {
    RTCIntersectContext context;
    rtcInitIntersectContext(&context);
    
    RTCRayHit rayhit{};
    rayhit.ray.org_x = ray.origin.x; rayhit.ray.org_y = ray.origin.y; rayhit.ray.org_z = ray.origin.z;
    rayhit.ray.dir_x = ray.direction.x; rayhit.ray.dir_y = ray.direction.y; rayhit.ray.dir_z = ray.direction.z;
    rayhit.ray.tnear = ray.tnear;
    rayhit.ray.tfar = ray.tfar;
    rayhit.ray.time = 0; rayhit.ray.mask = -1;
    rayhit.ray.id = 0; rayhit.ray.flags = 0;
    rayhit.hit.geomID = RTC_INVALID_GEOMETRY_ID;
    
    rtcIntersect1(scene, &context, &rayhit);
    
    Intersection isect;
    if (rayhit.hit.geomID != RTC_INVALID_GEOMETRY_ID) {
        isect.hit = true;
        isect.t = rayhit.ray.tfar;
        isect.p = ray.origin + ray.direction * isect.t;
        isect.n = normalize(Vec3f(
            rayhit.hit.Ng_x,
            rayhit.hit.Ng_y,
            rayhit.hit.Ng_z
        ));
        if (dot(isect.n, ray.direction) > 0.0f) {
            isect.n = -isect.n;
        }
        isect.geomID = rayhit.hit.geomID;
        isect.primID = rayhit.hit.primID;
    }
    return isect;
}

const Material& Scene::getMaterial(int geomID) const {
    return materials[geomID];
}

std::optional<AreaLightSample> Scene::sampleLight(
    float wavelengthNm,
    float select,
    float u,
    float v
) const {
    if (lights.empty() || totalLightArea <= 0.0f) {
        return std::nullopt;
    }

    const float targetArea = std::clamp(select, 0.0f, std::nextafter(1.0f, 0.0f))
        * totalLightArea;
    const auto light = std::lower_bound(
        lights.begin(),
        lights.end(),
        targetArea,
        [](const LightTriangle& triangle, float area) {
            return triangle.cumulativeArea < area;
        }
    );
    const LightTriangle& triangle = light == lights.end() ? lights.back() : *light;

    const float rootU = std::sqrt(u);
    const float weightA = 1.0f - rootU;
    const float weightB = rootU * (1.0f - v);
    const float weightC = rootU * v;
    return AreaLightSample{
        triangle.a * weightA + triangle.b * weightB + triangle.c * weightC,
        triangle.normal,
        getEmissionRadiancePerNm(triangle.geomID, triangle.primID, wavelengthNm),
        triangle.pulse,
        triangle.geomID,
        triangle.primID,
        1.0f / totalLightArea
    };
}

float Scene::lightPdfSolidAngle(
    const Vec3f& referencePoint,
    const Intersection& lightHit
) const {
    const auto light = std::find_if(
        lights.begin(),
        lights.end(),
        [&lightHit](const LightTriangle& triangle) {
            return triangle.geomID == static_cast<unsigned int>(lightHit.geomID)
                && triangle.primID == static_cast<std::uint32_t>(lightHit.primID);
        }
    );
    if (light == lights.end() || totalLightArea <= 0.0f) {
        return 0.0f;
    }

    const Vec3f toReference = referencePoint - lightHit.p;
    const float distanceSquared = dot(toReference, toReference);
    if (distanceSquared <= 0.0f) {
        return 0.0f;
    }

    const float cosineOnLight = dot(light->normal, toReference / std::sqrt(distanceSquared));
    if (cosineOnLight <= 0.0f) {
        return 0.0f;
    }
    return distanceSquared / (totalLightArea * cosineOnLight);
}