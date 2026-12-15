#pragma once

#include "math_types.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

constexpr float visibleWavelengthMinNm = 360.0f;
constexpr float visibleWavelengthMaxNm = 830.0f;

struct WavelengthSample {
    float wavelengthNm;
    // Probability density with respect to wavelength measured in nm.
    float pdfPerNm;
};

inline WavelengthSample sampleVisibleWavelength(std::mt19937& rng) {
    const float unitSample = std::uniform_real_distribution<float>(0.0f, 1.0f)(rng);
    const float rangeNm = visibleWavelengthMaxNm - visibleWavelengthMinNm;
    const float wavelengthNm = std::min(
        visibleWavelengthMinNm + unitSample * rangeNm,
        std::nextafter(visibleWavelengthMaxNm, visibleWavelengthMinNm)
    );
    return {
        wavelengthNm,
        1.0f / rangeNm
    };
}

struct SpectralPoint {
    float wavelengthNm;
    float value;
};

class SpectralDistribution {
public:
    SpectralDistribution() = default;
    SpectralDistribution(float constantValue) : constant(constantValue) {
        validateValue(constantValue);
    }
    SpectralDistribution(std::initializer_list<SpectralPoint> points)
        : SpectralDistribution(std::vector<SpectralPoint>(points)) {}
    explicit SpectralDistribution(std::vector<SpectralPoint> points)
        : samples(std::move(points)) {
        if (samples.empty()) {
            throw std::invalid_argument("A spectral distribution needs at least one sample");
        }
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (!std::isfinite(samples[i].wavelengthNm)
                || (i > 0 && samples[i - 1].wavelengthNm >= samples[i].wavelengthNm)) {
                throw std::invalid_argument("Spectral wavelengths must be finite and strictly increasing");
            }
            validateValue(samples[i].value);
        }
    }

    float evaluate(float wavelengthNm) const {
        if (!std::isfinite(wavelengthNm)) {
            throw std::invalid_argument("Wavelength must be finite");
        }
        if (samples.empty()) {
            return constant;
        }
        if (wavelengthNm <= samples.front().wavelengthNm) {
            return samples.front().value;
        }
        if (wavelengthNm >= samples.back().wavelengthNm) {
            return samples.back().value;
        }
        const auto upper = std::upper_bound(
            samples.begin(),
            samples.end(),
            wavelengthNm,
            [](float wavelength, const SpectralPoint& point) {
                return wavelength < point.wavelengthNm;
            }
        );
        const SpectralPoint& right = *upper;
        const SpectralPoint& left = *(upper - 1);
        const float amount = (wavelengthNm - left.wavelengthNm)
            / (right.wavelengthNm - left.wavelengthNm);
        return left.value * (1.0f - amount) + right.value * amount;
    }

    float maximumValue() const {
        if (samples.empty()) {
            return constant;
        }
        return std::max_element(
            samples.begin(),
            samples.end(),
            [](const SpectralPoint& lhs, const SpectralPoint& rhs) {
                return lhs.value < rhs.value;
            }
        )->value;
    }

    float integrateVisible() const {
        double integral = 0.0;
        constexpr float stepNm = 1.0f;
        for (float wavelength = visibleWavelengthMinNm;
             wavelength <= visibleWavelengthMaxNm;
             wavelength += stepNm) {
            const float endpointWeight =
                wavelength == visibleWavelengthMinNm
                    || wavelength == visibleWavelengthMaxNm
                ? 0.5f
                : 1.0f;
            integral += evaluate(wavelength) * endpointWeight * stepNm;
        }
        return static_cast<float>(integral);
    }

private:
    float constant = 0.0f;
    std::vector<SpectralPoint> samples;

    static void validateValue(float value) {
        if (!std::isfinite(value) || value < 0.0f) {
            throw std::invalid_argument("Spectral values must be finite and non-negative");
        }
    }
};

inline WavelengthSample sampleSpectralWavelength(
    std::mt19937& rng,
    const SpectralDistribution& distribution
) {
    const float normalization = distribution.integrateVisible();
    if (!std::isfinite(normalization) || normalization <= 0.0f) {
        throw std::invalid_argument("Spectral distribution has no visible emission");
    }

    const float target = std::uniform_real_distribution<float>(
        0.0f,
        normalization
    )(rng);
    double cumulative = 0.0;
    float selectedWavelength = visibleWavelengthMinNm;
    constexpr float stepNm = 1.0f;
    for (float wavelength = visibleWavelengthMinNm;
         wavelength <= visibleWavelengthMaxNm;
         wavelength += stepNm) {
        const float endpointWeight =
            wavelength == visibleWavelengthMinNm
                || wavelength == visibleWavelengthMaxNm
            ? 0.5f
            : 1.0f;
        cumulative += distribution.evaluate(wavelength)
            * endpointWeight * stepNm;
        if (target <= cumulative) {
            selectedWavelength = wavelength;
            break;
        }
    }

    selectedWavelength = std::clamp(
        selectedWavelength,
        visibleWavelengthMinNm,
        std::nextafter(visibleWavelengthMaxNm, visibleWavelengthMinNm)
    );
    const float pdfPerNm =
        distribution.evaluate(selectedWavelength) / normalization;
    if (!std::isfinite(pdfPerNm) || pdfPerNm <= 0.0f) {
        throw std::invalid_argument("Spectral distribution produced an invalid wavelength PDF");
    }
    return {selectedWavelength, pdfPerNm};
}

inline Vec3f cie1931ColorMatching(float wavelengthNm) {
    // Asymmetric Gaussian fits approximate the CIE 1931 2-degree observer.
    const auto gaussian = [wavelengthNm](float mean, float leftWidth, float rightWidth) {
        const float width = wavelengthNm < mean ? leftWidth : rightWidth;
        const float scaled = (wavelengthNm - mean) * width;
        return std::exp(-0.5f * scaled * scaled);
    };

    const float x = 1.056f * gaussian(599.8f, 1.0f / 37.9f, 1.0f / 31.0f)
        + 0.362f * gaussian(442.0f, 1.0f / 16.0f, 1.0f / 26.7f)
        - 0.065f * gaussian(501.1f, 1.0f / 20.4f, 1.0f / 26.2f);
    const float y = 0.821f * gaussian(568.8f, 1.0f / 46.9f, 1.0f / 40.5f)
        + 0.286f * gaussian(530.9f, 1.0f / 16.3f, 1.0f / 31.1f);
    const float z = 1.217f * gaussian(437.0f, 1.0f / 11.8f, 1.0f / 36.0f)
        + 0.681f * gaussian(459.0f, 1.0f / 26.0f, 1.0f / 13.8f);
    return Vec3f(std::max(x, 0.0f), y, z);
}

inline Vec3f cie1931IntegratedResponse() {
    static const Vec3f integral = [] {
        Vec3f result(0.0f);
        constexpr float stepNm = 1.0f;
        for (float wavelength = visibleWavelengthMinNm;
             wavelength <= visibleWavelengthMaxNm;
             wavelength += stepNm) {
            const float endpointWeight =
                wavelength == visibleWavelengthMinNm || wavelength == visibleWavelengthMaxNm
                ? 0.5f
                : 1.0f;
            result += cie1931ColorMatching(wavelength) * (endpointWeight * stepNm);
        }
        return result;
    }();
    return integral;
}

inline Vec3f spectralRadianceToXYZ(float radiancePerNm, const WavelengthSample& sample) {
    if (!std::isfinite(radiancePerNm) || radiancePerNm < 0.0f
        || !std::isfinite(sample.pdfPerNm) || sample.pdfPerNm <= 0.0f
        || sample.wavelengthNm < visibleWavelengthMinNm
        || sample.wavelengthNm >= visibleWavelengthMaxNm) {
        throw std::invalid_argument("Invalid spectral radiance or wavelength sample");
    }

    const float yIntegral = cie1931IntegratedResponse().y;
    const Vec3f detectorResponse = cie1931ColorMatching(sample.wavelengthNm)
        / yIntegral;
    return detectorResponse * (radiancePerNm / sample.pdfPerNm);
}

inline Vec3f xyzToLinearSrgb(const Vec3f& xyz) {
    return Vec3f(
        3.2406f * xyz.x - 1.5372f * xyz.y - 0.4986f * xyz.z,
        -0.9689f * xyz.x + 1.8758f * xyz.y + 0.0415f * xyz.z,
        0.0557f * xyz.x - 0.2040f * xyz.y + 1.0570f * xyz.z
    );
}

inline float linearToSrgb(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    if (value <= 0.0031308f) {
        return 12.92f * value;
    }
    return 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
}
