#pragma once

#include <cstdint>
#include <array>

#include "FastNoiseLite.h"
#include <glm/glm.hpp>

#include "map_config.hpp"
#include "resources.hpp"

namespace mg
{

class TerrainHeightSampler
{
public:
    TerrainHeightSampler(const MapConfig& cfg);

    float GetBase(const glm::dvec2& pos) const;
    float GetDetail(const glm::dvec2& pos) const;
    float GetBump(const glm::dvec2& pos) const;
    float Get(const glm::dvec2& pos) const;

private:
    float GetMountainMask(const glm::dvec2& pos) const;

    const double world_size_m_;

    FastNoiseLite region_noise_;
    FastNoiseLite lowland_noise_;
    FastNoiseLite peak_noise_;
    FastNoiseLite detail_noise_;
    FastNoiseLite bump_noise_;
};

struct ForestSample
{
    float intensity = 0.0f;
    float density = 0.0f;
    float type = 0.0f;
};

class ForestSampler
{
public:
    ForestSampler(uint32_t seed);

    ForestSample Get(const glm::dvec2& pos) const;
    float GetIntensity(const glm::dvec2& pos) const;
    float GetDensity(const glm::dvec2& pos) const;
    float GetType(const glm::dvec2& pos) const;

private:
    FastNoiseLite intensity_noise_;
    FastNoiseLite density_noise_;
    FastNoiseLite type_noise_;
};

class TerrainColorSampler
{
public:
    TerrainColorSampler(uint32_t seed);

    glm::vec3 Get(const glm::dvec2& pos, GroundType ground_type, float level) const;
    glm::vec3 GetGrassColor(const glm::dvec2& pos) const;
    glm::vec3 GetForestGroundColor(const glm::dvec2& pos, float level) const;
    glm::vec3 GetSandColor(const glm::dvec2& pos, float level) const;

private:
    FastNoiseLite main_noise_;
    FastNoiseLite detail_noise_;
};

class GrassSampler
{
public:
    GrassSampler(uint32_t seed);
    
    float GetDensity(const glm::dvec2& pos) const;
    glm::vec2 GetOffset(const glm::dvec2& pos) const;
    float GetBrightness(const glm::dvec2& pos) const;
    float GetFlowerDensity(const glm::dvec2& pos) const;
    float GetFlowerType(const glm::dvec2& pos) const;

private:
    FastNoiseLite density_noise_;
    FastNoiseLite flower_density_noise_;
    FastNoiseLite flower_type_noise_;

    std::array<FastNoiseLite, 2> offset_noises_;

};

} // namespace mg
