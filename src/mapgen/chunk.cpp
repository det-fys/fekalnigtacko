#include "chunk.hpp"
#include "chunk_gen.hpp"

AABBD2 mg::GetChunkAABB(const MapConfig& cfg, const glm::ivec2& chunk_pos, bool include_border)
{
    glm::dvec2 min = glm::dvec2(chunk_pos) * static_cast<double>(cfg.chunk_size_m);
    glm::dvec2 max = min + glm::dvec2(cfg.chunk_size_m);

    const double border_m =
        static_cast<double>(cfg.chunk_border) * cfg.chunk_size_m / static_cast<double>(cfg.chunk_tiles);

    if (include_border)
    {
        min -= border_m;
        max += border_m;
    }
    return AABBD2(min, max);
}

std::tuple<glm::ivec2, glm::ivec2> mg::GetChunkRange(const MapConfig& cfg, const AABBD2& aabb, bool include_margin)
{
    auto bounds_min = aabb.min;
    auto bounds_max = aabb.max;

    if (include_margin)
    {
        double border_m = static_cast<double>(cfg.chunk_border) * cfg.chunk_size_m / static_cast<double>(cfg.chunk_tiles);
        // border_m += 30.0f; // additional margin for heightmap bleed
        bounds_min -= border_m;
        bounds_max += border_m;
    }

    int half_chunks = static_cast<int>(cfg.chunks / 2);

    glm::ivec2 min_chunk = glm::clamp(glm::ivec2(glm::floor(bounds_min / static_cast<double>(cfg.chunk_size_m))),
                                      -half_chunks, half_chunks);
    glm::ivec2 max_chunk = glm::clamp(glm::ivec2(glm::floor(bounds_max / static_cast<double>(cfg.chunk_size_m))),
                                      -half_chunks, half_chunks);

    return {min_chunk, max_chunk};
}

mg::Chunk mg::GenerateChunk(const ResourceSet& res, const ChunkParams& params)
{
    mg::Chunk chunk{};
    chunk.coord = params.coord;
    chunk.lod = params.lod;

    ChunkGenerator ctx(res, params, chunk);
    ctx.Generate();

    return chunk;
}
