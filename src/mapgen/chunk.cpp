#include "chunk.hpp"

#include <cmath>
#include <cstdint>
#include <optional>
#include <set>
#include <random>
#include <chrono>

#include "samplers.hpp"
#include <tpp_interface.hpp>

#include "utils/spline.hpp"
#include "utils/math.hpp"

namespace
{

using namespace mg;

struct PoissonCellData
{
    glm::dvec2 pos;
    double priority;
};

// Fast, deterministic pseudo-random number generator for a specific grid cell
PoissonCellData GetPoissonCellCandidate(int cx, int cy, double cell_size, uint32_t seed)
{
    // Spatial hash seed based on grid coordinates
    uint32_t h = seed + static_cast<uint32_t>(cx) * 374761393U + static_cast<uint32_t>(cy) * 668265263U;
    h = (h ^ (h >> 13)) * 1274126177U;
    h = h ^ (h >> 16);

    auto next_float = [&h]() -> double {
        h = h * 747796405U + 2891336453U;
        uint32_t word1 = ((h >> ((h >> 28) + 4)) ^ h) * 277803737U;
        uint32_t res1 = (word1 >> 22) ^ word1;

        h = h * 747796405U + 2891336453U;
        uint32_t word2 = ((h >> ((h >> 28) + 4)) ^ h) * 277803737U;
        uint32_t res2 = (word2 >> 22) ^ word2;

        uint64_t bits = (static_cast<uint64_t>(res1) << 21) | (res2 >> 11);

        return static_cast<double>(bits) / 9007199254740992.0;
    };

    double ox = next_float();
    double oy = next_float();
    double priority = next_float();

    // Convert grid coordinates + local offset to world space
    glm::dvec2 pos = glm::dvec2(cx + ox, cy + oy) * cell_size;
    return {pos, priority};
}

void ChunkPoissonVariable(uint32_t seed, glm::ivec2 coord, double chunk_size, double r_min, double r_max,
                          double border_size, std::vector<glm::dvec2>& out_points,
                          std::function<double(glm::dvec2)> radius_fn, std::function<bool(glm::dvec2)> filter_fn)
{
    // Base cell size on minimum radius to guarantee <= 1 candidate per cell
    double cell_size = r_min / std::sqrt(2.0);

    // Calculate maximum search radius in terms of grid cells
    int search_k = static_cast<int>(std::ceil(r_max / cell_size));

    // Strict chunk bounds
    glm::dvec2 chunk_min = glm::dvec2(coord) * chunk_size;
    glm::dvec2 chunk_max = chunk_min + glm::dvec2(chunk_size);

    // Expanded bounds including border
    glm::dvec2 eval_min = chunk_min - glm::dvec2(border_size);
    glm::dvec2 eval_max = chunk_max + glm::dvec2(border_size);

    // Grid coverage using EXPANDED bounds
    int start_cx = static_cast<int>(std::floor(eval_min.x / cell_size));
    int start_cy = static_cast<int>(std::floor(eval_min.y / cell_size));
    int end_cx = static_cast<int>(std::ceil(eval_max.x / cell_size));
    int end_cy = static_cast<int>(std::ceil(eval_max.y / cell_size));

    for (int cy = start_cy; cy < end_cy; ++cy)
    {
        for (int cx = start_cx; cx < end_cx; ++cx)
        {
            PoissonCellData target = GetPoissonCellCandidate(cx, cy, cell_size, seed);

            // BOUNDARY CHECK: Evaluate against expanded bounds
            if (target.pos.x < eval_min.x || target.pos.x >= eval_max.x || target.pos.y < eval_min.y ||
                target.pos.y >= eval_max.y)
            {
                continue;
            }

            // Query local radius at target position
            double r_target = glm::clamp(radius_fn(target.pos), r_min, r_max);

            bool is_valid = true;

            // Dynamically scaled neighborhood search kernel [-search_k, search_k]
            for (int ny = cy - search_k; ny <= cy + search_k && is_valid; ++ny)
            {
                for (int nx = cx - search_k; nx <= cx + search_k; ++nx)
                {
                    if (nx == cx && ny == cy)
                    {
                        continue;
                    }

                    PoissonCellData neighbor = GetPoissonCellCandidate(nx, ny, cell_size, seed);

                    // Deterministic tie-breaker for identical priorities across chunk boundaries
                    bool neighbor_wins = (neighbor.priority > target.priority) ||
                                         (neighbor.priority == target.priority && (nx > cx || (nx == cx && ny > cy)));

                    if (!neighbor_wins)
                    {
                        continue; // Target has higher priority; neighbor cannot suppress it
                    }

                    // Quick bounding box check before calculating squared distance
                    double dx = target.pos.x - neighbor.pos.x;
                    double dy = target.pos.y - neighbor.pos.y;

                    if (glm::abs(dx) > r_max || glm::abs(dy) > r_max)
                    {
                        continue;
                    }

                    double r_neighbor = glm::clamp(radius_fn(neighbor.pos), r_min, r_max);

                    // Effective clearance between the two points
                    double eff_r = glm::min(r_target, r_neighbor);

                    if ((dx * dx + dy * dy) < (eff_r * eff_r))
                    {
                        is_valid = false;
                        break; // Exits nx loop; outer ny loop exits via '&& is_valid'
                    }
                }
            }

            if (is_valid && (!filter_fn || filter_fn(target.pos)))
            {
                out_points.emplace_back(target.pos);
            }
        }
    }
}

struct JunctionGenInfo
{
    uint32_t base_vertex = INVALID_ID;
};

struct RawMeshVertex
{
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec2 uv;
    uint32_t color = 0xFFFFFFFF;

    uint32_t hm_vertex_idx = INVALID_ID;
    uint32_t out_vertex_idx = INVALID_ID;
};

struct RawMeshTriangle
{
    mg::Triangle tri;
    mg::TemplateMaterialRef material;
};

using HeightmeshTriangleFlags = uint8_t;
enum HeightmeshTriangleFlag : HeightmeshTriangleFlags
{
    HMTF_NONE = 0,
    HMTF_HEIGHT = 1,
    HMTF_CUT = 2,
    HMTF_DEFOREST = 4,
    HMTF_OBSTRUCT = 8,
};

struct HeightmeshTriangle
{
    mg::Triangle tri{};
    HeightmeshTriangleFlags flags = HMTF_NONE;
    GroundType ground_type = GROUND_GRASS;
    VegetationType vegetation_type = VEGETATION_GRASS;
};

struct ChunkGenerator
{
    const ResourceSet& res;
    const ChunkParams& params;
    mg::Chunk& chunk;
    AABBD2 bounds;
    AABBD2 extended_bounds;
    glm::dvec2 chunk_center;
    AABB2 local_bounds; // in local chunk space

    // lod
    bool collision_only = false;
    bool gen_tree_objs = false;
    bool gen_tree_billboards = false;
    bool gen_grass = false;
    float grass_cull_chance = 0.0f;
    float terrain_density_scale = 1.0f;
    float path_segment_length_scale = 1.0f;

    // samplers
    TerrainHeightSampler height_sampler;
    ForestSampler forest_sampler;
    TerrainColorSampler color_sampler;
    GrassSampler grass_sampler;

    // tiles
    double tile_size_m;
    uint32_t tiles_border;
    uint32_t tiles_stride;
    std::vector<mg::ChunkTile> tiles;
    AABBD2 tiles_aabb;
    AABB2 local_tiles_aabb; // in local chunk space

    // J&Ps
    std::vector<JunctionGenInfo> junctions_gen;
    std::array<SplinePath, 4> temp_paths;

    // raw mesh - both visual/collision and heightmesh
    std::vector<RawMeshVertex> raw_verts;
    std::vector<RawMeshTriangle> raw_tris;

    // heightmesh
    std::vector<glm::vec3> hm_verts;
    std::vector<HeightmeshTriangle> hm_tris;

    ChunkGenerator(const mg::ResourceSet& res, const mg::ChunkParams& params, mg::Chunk& chunk)
        : res(res), params(params), chunk(chunk), bounds(GetChunkAABB(params.cfg, params.coord)),
          extended_bounds(GetChunkAABB(params.cfg, params.coord, true)), height_sampler(params.cfg),
          forest_sampler(params.cfg.seed), color_sampler(params.cfg.seed), grass_sampler(params.cfg.seed),
          tiles_border(params.cfg.chunk_border), tiles_stride(params.cfg.chunk_tiles + params.cfg.chunk_border * 2),
          tiles(tiles_stride * tiles_stride),
          tile_size_m(params.cfg.chunk_size_m / static_cast<double>(params.cfg.chunk_tiles)),
          tiles_aabb(bounds.min - glm::dvec2(params.cfg.chunk_border) * static_cast<double>(tile_size_m),
                     bounds.max + glm::dvec2(params.cfg.chunk_border) * static_cast<double>(tile_size_m)),
          chunk_center((bounds.min + bounds.max) * 0.5),
          local_tiles_aabb(glm::vec2(tiles_aabb.min - chunk_center), glm::vec2(tiles_aabb.max - chunk_center)),
          local_bounds(glm::vec2(bounds.min - chunk_center), glm::vec2(bounds.max - chunk_center))
    {
        chunk.center = glm::dvec3(chunk_center, 0.0);
    }

    void Generate()
    {
        auto start_time = std::chrono::high_resolution_clock::now();

        SetupLod();
        InitHeightmap();
        GenerateJunctionAndPathMeshes();
        GenerateHeightmesh();
        GenerateAreaHeightmeshes();
        AppendObjects();
        AppendObjectsHeightmeshes();
        RasterizeHeightmesh();
        SetupLevels();
        GenerateForest();
        GenerateGrass();
        TriangulateTerrain();
        GenerateOutputMesh();

        auto end_time = std::chrono::high_resolution_clock::now();

        std::chrono::duration<double, std::milli> elapsed = end_time - start_time;
        std::cout << "Chunk generation time: " << elapsed.count() << " ms" << std::endl;
    }

    void SetupLod()
    {
        gen_tree_objs = params.lod <= 1;
        gen_tree_billboards = (params.lod <= 3) && !collision_only;
        gen_grass = (params.lod <= 2) && !collision_only;
        grass_cull_chance = params.lod == 0 ? 0.0f : params.lod == 1 ? 0.5f : 0.9f;
        terrain_density_scale = params.lod <= 1 ? 1.0f : (params.lod <= 2 ? 0.75f : 0.25f);
        path_segment_length_scale = 1.0f / terrain_density_scale;
    }

    uint32_t GetTileIndexAtPos(const glm::dvec2& pos) const
    {
        if (!tiles_aabb.Contains(pos))
        {
            return INVALID_ID;
        }

        glm::ivec2 tile_idx = glm::floor((pos - tiles_aabb.min) / tile_size_m);
        if (tile_idx.x < 0 || tile_idx.x >= static_cast<int>(tiles_stride) || tile_idx.y < 0 ||
            tile_idx.y >= static_cast<int>(tiles_stride))
        {
            return INVALID_ID;
        }

        return static_cast<uint32_t>(tile_idx.y * tiles_stride + tile_idx.x);
    }

    ChunkTile* GetTileAtPos(const glm::dvec2& pos)
    { 
        auto tile_idx = GetTileIndexAtPos(pos);
        return tile_idx != INVALID_ID ? &tiles[tile_idx] : nullptr;
    }

    const ChunkTile* GetTileAtPos(const glm::dvec2& pos) const
    {
        auto tile_idx = GetTileIndexAtPos(pos);
        return tile_idx != INVALID_ID ? &tiles[tile_idx] : nullptr;
    }

    void InitHeightmap()
    {
        // sample supertiles with expensive base height
        static constexpr uint32_t supertile_tiles = 8;
        auto supertile_res = tiles_stride / supertile_tiles + 1;
        
        std::vector<float> supertiles(supertile_res * supertile_res);
        for (uint32_t y = 0; y < supertile_res; ++y)
        {
            for (uint32_t x = 0; x < supertile_res; ++x)
            {
                auto pos = tiles_aabb.min + glm::dvec2(x, y) * (tile_size_m * static_cast<double>(supertile_tiles));
                supertiles[y * supertile_res + x] = height_sampler.GetBase(pos);
            }
        }

        for (uint32_t y = 0; y < tiles_stride; ++y)
        {
            for (uint32_t x = 0; x < tiles_stride; ++x)
            {
                auto& tile = tiles[y * tiles_stride + x];
                auto pos = tiles_aabb.min + glm::dvec2(x, y) * tile_size_m;
                auto detail_height = height_sampler.GetDetail(pos);
            
                //interpolate base height
                auto sx = x / supertile_tiles;
                auto sy = y / supertile_tiles;

                auto stx = x % supertile_tiles;
                auto sty = y % supertile_tiles;

                auto base_height = glm::mix(
                    glm::mix(supertiles[sy * supertile_res + sx], supertiles[sy * supertile_res + (sx + 1)], stx / static_cast<float>(supertile_tiles)),
                    glm::mix(supertiles[(sy + 1) * supertile_res + sx], supertiles[(sy + 1) * supertile_res + (sx + 1)], stx / static_cast<float>(supertile_tiles)),
                    sty / static_cast<float>(supertile_tiles)
                );

                tile.height = base_height + detail_height;
            }
        }
    }

    void AddTriangle(uint32_t v0, uint32_t v1, uint32_t v2, mg::TemplateMaterialRef material)
    {
        // smooth vertex normals
        auto normal =
            glm::normalize(glm::cross(raw_verts[v1].pos - raw_verts[v0].pos, raw_verts[v2].pos - raw_verts[v0].pos));
        raw_verts[v0].normal += normal;
        raw_verts[v1].normal += normal;
        raw_verts[v2].normal += normal;

        // check if triangle is within chunk bounds
        // heightmesh triangles always added for correct terrain triangulation and tiling
        if (material.type != mg::TPL_MATERIAL_HEIGHTMESH)
        {
            auto centroid = (raw_verts[v0].pos + raw_verts[v1].pos + raw_verts[v2].pos) / 3.0f;
            if (!bounds.Contains(chunk_center + glm::dvec2(centroid)))
            {
                return; // triangle outside chunk bounds
            }
        }

        // add triangle
        auto& tri = raw_tris.emplace_back();
        tri.tri[0] = v0;
        tri.tri[1] = v1;
        tri.tri[2] = v2;
        tri.material = material;
    }

    glm::dvec3 DeformJunctionVertex(const mg::TemplateMesh& mesh, const Junction& junction,
                                    const glm::vec3& pos, std::span<const float> link_weights)
    {
        glm::dvec3 far_pos(0.0);
        double total_w = 0.0;

        for (uint32_t i = 0; i < mesh.links.size(); ++i)
        {
            auto& mesh_link = mesh.links[i];
            auto& junction_link = junction.links[i];

            if (junction_link.path_id == INVALID_ID)
                continue; // no path for this link

            glm::vec3 spline_pos;
            if (!junction_link.path_from_end)
            {
                spline_pos = mesh_link.start_matrix * glm::vec4(pos, 1.0f);
            }
            else
            {
                spline_pos = mesh_link.end_matrix * glm::vec4(pos, 1.0f);
                spline_pos.y += temp_paths[i].GetTotalLength();
            }

            double w = link_weights[i];
            far_pos += temp_paths[i].DeformVertex(spline_pos) * w;
            total_w += w;
        }

        if (total_w > 0.0)
        {
            far_pos /= total_w;
        }
        else
        {
            // default to junction position 
            far_pos = glm::dvec3(pos) + junction.pos;
        }

        return far_pos;
    }

    void GenerateJunctionMesh(const Junction& junction, JunctionGenInfo& junction_gen)
    {
        const auto& mesh = res.GetMeshes().GetByIndex(junction.mesh_id);

        // check if within chunk bounds
        constexpr double radius = 15.0; // TODO: calculate actual radius from mesh bounds
        if (!extended_bounds.CollidesWith(AABBD2(junction.pos - radius, junction.pos + radius)))
        {
            return; // junction mesh outside chunk bounds
        }

        // init link splines
        for (uint32_t i = 0; i < mesh.links.size(); ++i)
        {
            auto& junction_link = junction.links[i];
            if (junction_link.path_id == INVALID_ID)
                continue; // no path for this link
            const auto& path = params.layout.jp.paths[junction_link.path_id];
            temp_paths[i].SetPoints(params.layout.jp.GetPathPoints(junction_link.path_id));
        }

        junction_gen.base_vertex = static_cast<uint32_t>(raw_verts.size());

        for (const auto& vert : mesh.verts)
        {
            auto& chunk_vert = raw_verts.emplace_back();
            chunk_vert.uv = vert.uv;
            // chunk_vert.color = 0xFFFFFFFF; // TODO
            chunk_vert.normal = glm::vec3(0.0f);

            auto far_pos = DeformJunctionVertex(mesh, junction, vert.pos, vert.link_weights);
            far_pos.z += height_sampler.GetBump(far_pos);

            chunk_vert.pos = far_pos - glm::dvec3(chunk_center, 0.0);
        }

        for (const auto& tri : mesh.tris)
        {
            AddTriangle(junction_gen.base_vertex + tri.tri[0], junction_gen.base_vertex + tri.tri[1],
                        junction_gen.base_vertex + tri.tri[2], tri.material);
        }
    }

    void LoadJunctionLinkProfileVertices(const Junction& junction, const JunctionGenInfo& junction_gen,
                                         uint32_t link_idx, std::span<uint32_t> out_verts) const
    {
        const auto& mesh = res.GetMeshes().GetByIndex(junction.mesh_id);
        const auto& mesh_link = mesh.links[link_idx];
        for (uint32_t i = 0; i < mesh_link.profile_vert_mappings.size(); ++i)
        {
            const auto& profile_vert = mesh_link.profile_vert_mappings[i];
            out_verts[i] = junction_gen.base_vertex + profile_vert;
        }
    }

    void InsertPathProfileVertices(const mg::TemplateProfile& profile, const SplinePath& spline, double t, float uv_t,
                                   std::span<uint32_t> out_verts)
    {
        auto base_vertex = static_cast<uint32_t>(raw_verts.size());
        raw_verts.resize(base_vertex + profile.verts.size());
        for (uint32_t i = 0; i < profile.verts.size(); ++i)
        {
            const auto& profile_vert = profile.verts[i];
            auto& chunk_vert = raw_verts[base_vertex + i];

            auto far_pos = spline.DeformVertex(glm::dvec3(profile_vert.pos.x, t, profile_vert.pos.z));
            far_pos.z += height_sampler.GetBump(far_pos);

            chunk_vert.pos = far_pos - glm::dvec3(chunk_center, 0.0);
            chunk_vert.normal = glm::vec3(0.0f); // profile_vert.normal; // TODO: transform normal
            chunk_vert.uv = profile_vert.uv + profile_vert.uv_advance * uv_t;
            // chunk_vert.color = 0xFFFFFFFF; // TODO: color

            out_verts[i] = base_vertex + i;
        }
    }

    void TriangulatePathSegment(const mg::TemplateProfile& profile, std::span<uint32_t> start_verts,
                                std::span<uint32_t> end_verts, bool is_final, float uv_t = 0.0f)
    {
        // copy vertices to be able to fix uvs
        auto final_end_base = static_cast<uint32_t>(raw_verts.size());
        if (is_final)
        {
            for (uint32_t i = 0; i < profile.verts.size(); ++i)
            {
                const auto& profile_vert = profile.verts[i];
                const auto& orig_vert = raw_verts[end_verts[i]];
                
                raw_verts.emplace_back(orig_vert);
            }
        }

        for (uint32_t i = 0; i < profile.edges.size(); ++i)
        {
            const auto& start_edge = profile.edges[i];
            const auto& end_edge = is_final ? profile.edges_reverse[i] : profile.edges[i];

            std::array<uint32_t, 2> chunk_start_verts = {start_verts[start_edge.verts[0]],
                                                         start_verts[start_edge.verts[1]]};
            std::array<uint32_t, 2> chunk_end_verts = {end_verts[end_edge.verts[0]], end_verts[end_edge.verts[1]]};

            // use fixed end verts for final segment
            if (is_final && end_edge.material.type == mg::TPL_MATERIAL_NORMAL)
            {
                for (uint32_t j = 0; j < 2; ++j)
                {
                    auto profile_vert_idx = end_edge.verts[j];
                    auto fixed_vert_idx = final_end_base + profile_vert_idx;

                    const auto& start_profile_vert = profile.verts[start_edge.verts[j]];
                    // fix uv
                    raw_verts[fixed_vert_idx].uv = start_profile_vert.uv + start_profile_vert.uv_advance * uv_t;

                    chunk_end_verts[j] = fixed_vert_idx;
                }
            }

            AddTriangle(chunk_start_verts[0], chunk_start_verts[1], chunk_end_verts[0], start_edge.material);
            AddTriangle(chunk_end_verts[1], chunk_end_verts[0], chunk_start_verts[1], end_edge.material);
        }
    }

    void GeneratePathMesh(uint32_t path_id)
    {
        const auto& path = params.layout.jp.paths[path_id];

        const auto& start_endpoint = path.endpoints[0];
        const auto& end_endpoint = path.endpoints[1];

        const auto& start_junction = params.layout.jp.junctions[start_endpoint.junction_id];
        const auto& start_junction_gen = junctions_gen[start_endpoint.junction_id];
        const auto& start_junction_mesh = res.GetMeshes().GetByIndex(start_junction.mesh_id);
        const auto& end_junction = params.layout.jp.junctions[end_endpoint.junction_id];
        const auto& end_junction_gen = junctions_gen[end_endpoint.junction_id];
        const auto& end_junction_mesh = res.GetMeshes().GetByIndex(end_junction.mesh_id);

        const auto& profile = res.GetProfiles().GetByIndex(start_junction_mesh.links[start_endpoint.link_idx].profile_id);

        const auto verts_count = static_cast<uint32_t>(profile.verts.size());
        std::vector<uint32_t> vertices(verts_count * 2);
        std::span<uint32_t> start_verts(vertices.data(), verts_count);
        std::span<uint32_t> end_verts(vertices.data() + verts_count, verts_count);

        auto& spline = temp_paths[0];
        spline.SetPoints(params.layout.jp.GetPathPoints(path_id));

        bool have_start_verts = false;

        // load start verts from junction mesh
        if (start_junction_gen.base_vertex != INVALID_ID)
        {
            LoadJunctionLinkProfileVertices(start_junction, start_junction_gen, start_endpoint.link_idx, start_verts);
            have_start_verts = true;
        }

        const auto step_size = 3.0 * path_segment_length_scale; // meters
        const auto min_step = step_size * 0.5;
        const auto start_margin = start_junction_mesh.links[start_endpoint.link_idx].margin;
        const auto start_t = start_margin + step_size;
        const auto end_margin = end_junction_mesh.links[end_endpoint.link_idx].margin;
        const auto end_with_margin =  spline.GetTotalLength() - end_margin;
        const auto end_t = end_with_margin - min_step;

        for (double t = start_t; t < end_t; t += step_size)
        {
            bool have_end_verts = false;

            // check if this segment collides with the chunk
            auto pos = spline.DeformVertex(glm::dvec3(0.0, t, 0.0));
            constexpr double margin = 10.0; // meters
            if (extended_bounds.CollidesWith(AABBD2(pos - margin, pos + margin)))
            {
                InsertPathProfileVertices(profile, spline, t, t - start_margin, end_verts);
                have_end_verts = true;
            }

            // try generate segment if have both start and end verts
            if (have_start_verts && have_end_verts)
            {
                TriangulatePathSegment(profile, start_verts, end_verts, false);
            }

            std::swap(start_verts, end_verts);
            have_start_verts = have_end_verts;
        }

        // make final segment connecting to the end junction
        if (end_junction_gen.base_vertex != INVALID_ID && have_start_verts)
        {
            LoadJunctionLinkProfileVertices(end_junction, end_junction_gen, end_endpoint.link_idx, end_verts);
            TriangulatePathSegment(profile, start_verts, end_verts, true, end_with_margin - start_margin);
        }
    }

    void GenerateJunctionAndPathMeshes()
    {
        junctions_gen.resize(params.layout.jp.junctions.size());
        for (uint32_t i = 0; i < params.layout.jp.junctions.size(); ++i)
        {
            GenerateJunctionMesh(params.layout.jp.junctions[i], junctions_gen[i]);
        }

        for (uint32_t i = 0; i < params.layout.jp.paths.size(); ++i)
        {
            GeneratePathMesh(i);
        }
    }

    void GenerateHeightmesh()
    {
        for (const auto& tri : raw_tris)
        {
            if (tri.material.type != mg::TPL_MATERIAL_HEIGHTMESH)
                continue; // not heightmesh

            const auto& v0 = raw_verts[tri.tri[0]];
            const auto& v1 = raw_verts[tri.tri[1]];
            const auto& v2 = raw_verts[tri.tri[2]];

            HeightmeshTriangle hm_tri{};
            for (uint32_t i = 0; i < 3; ++i)
            {
                auto& v = raw_verts[tri.tri[i]];
                if (v.hm_vertex_idx == INVALID_ID)
                {
                    v.hm_vertex_idx = static_cast<uint32_t>(hm_verts.size());
                    hm_verts.emplace_back(v.pos);
                }
                hm_tri.tri[i] = v.hm_vertex_idx;
            }

            hm_tri.flags = HMTF_HEIGHT | HMTF_CUT | HMTF_OBSTRUCT;
            hm_tris.emplace_back(hm_tri);
        }
    }

    double SignedArea(std::span<const glm::dvec3> verts)
    {
        if (verts.size() < 3)
            return 0.0;

        double area = 0.0;

        for (size_t i = 0; i < verts.size(); ++i)
        {
            const auto& v0 = verts[i];
            const auto& v1 = verts[(i + 1) % verts.size()];

            area += v0.x * v1.y - v1.x * v0.y;
        }

        return area * 0.5;
    }

    void GenerateAreaHeightmeshes()
    {
        std::vector<glm::dvec3> area_verts;
        std::vector<size_t> polygon;

        for (auto& area : params.layout.areas)
        {
            if (area.area_type_id == INVALID_RES_ID)
                continue;

            const auto& area_type = res.GetAreaTypes().GetByIndex(area.area_type_id);
            const HeightmeshTriangleFlags hm_flags = (area_type.deforest ? HMTF_DEFOREST : 0);
            const GroundType ground_type = area_type.ground_type;
            const VegetationType vegetation_type = area_type.vegetation_type;

            area_verts.clear();

            auto signed_area = SignedArea(area.verts);
            if (area.verts.size() < 3 || !std::isfinite(signed_area) || signed_area == 0.0)
                continue;

            if (signed_area >= 0.0)
            {
                std::copy(area.verts.begin(), area.verts.end(), std::back_inserter(area_verts));
            }
            else
            {
                // reverse
                std::reverse_copy(area.verts.begin(), area.verts.end(), std::back_inserter(area_verts));
            }

            // Ear clipping works on a CCW polygon. Keep source vertex indices so
            // that the emitted triangles can use the original heights.
            polygon.clear();
            polygon.reserve(area_verts.size());

            bool valid = true;
            for (size_t i = 0; i < area_verts.size(); ++i)
            {
                const auto& p = area_verts[i];
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
                {
                    valid = false;
                    break;
                }

                // Consecutive duplicate XY points cannot form an ear. Discard
                // them deterministically (the first point retains its Z).
                if (polygon.empty() || area_verts[polygon.back()].x != p.x || area_verts[polygon.back()].y != p.y)
                    polygon.push_back(i);
            }
            if (!valid)
                continue;

            if (polygon.size() > 1 && area_verts[polygon.front()].x == area_verts[polygon.back()].x &&
                area_verts[polygon.front()].y == area_verts[polygon.back()].y)
            {
                polygon.pop_back();
            }
            if (polygon.size() < 3)
                continue;

            auto cross = [&area_verts](size_t a, size_t b, size_t c) {
                const auto& p0 = area_verts[a];
                const auto& p1 = area_verts[b];
                const auto& p2 = area_verts[c];
                return (p1.x - p0.x) * (p2.y - p0.y) - (p1.y - p0.y) * (p2.x - p0.x);
            };

            // Remove between-neighbor collinear vertices. Besides avoiding
            // zero-area ears, this makes polygons with redundant edge points
            // behave the same as their simplified outlines.
            bool changed = true;
            while (changed && polygon.size() > 3)
            {
                changed = false;
                for (size_t i = 0; i < polygon.size(); ++i)
                {
                    const size_t prev = polygon[(i + polygon.size() - 1) % polygon.size()];
                    const size_t curr = polygon[i];
                    const size_t next = polygon[(i + 1) % polygon.size()];
                    const auto& p0 = area_verts[prev];
                    const auto& p1 = area_verts[curr];
                    const auto& p2 = area_verts[next];
                    const double turn = cross(prev, curr, next);
                    const double between = (p1.x - p0.x) * (p1.x - p2.x) + (p1.y - p0.y) * (p1.y - p2.y);
                    if (turn == 0.0 && between <= 0.0)
                    {
                        polygon.erase(polygon.begin() + i);
                        changed = true;
                        break;
                    }
                }
            }
            if (polygon.size() < 3)
                continue;

            // Reject a degenerate or numerically invalid outline before adding
            // vertices, so malformed input never leaves partial heightmesh data.
            double polygon_area = 0.0;
            for (size_t i = 0; i < polygon.size(); ++i)
            {
                const auto& p0 = area_verts[polygon[i]];
                const auto& p1 = area_verts[polygon[(i + 1) % polygon.size()]];
                polygon_area += p0.x * p1.y - p1.x * p0.y;
            }
            if (!std::isfinite(polygon_area) || polygon_area <= 0.0)
                continue;

            const size_t max_index = static_cast<size_t>(~uint32_t{0});
            if (hm_verts.size() > max_index || area_verts.size() > max_index - hm_verts.size())
                continue;

            const uint32_t base_idx = static_cast<uint32_t>(hm_verts.size());
            for (const auto& vert : area_verts)
                hm_verts.emplace_back(glm::vec3(vert - glm::dvec3(chunk_center, 0.0)));

            auto point_in_or_on_triangle = [&area_verts, &cross](size_t p, size_t a, size_t b, size_t c) {
                return cross(a, b, p) >= 0.0 && cross(b, c, p) >= 0.0 && cross(c, a, p) >= 0.0;
            };

            // Clip one ear at a time. The scan order is stable, and the
            // containment check considers only remaining polygon vertices.
            while (polygon.size() > 3)
            {
                bool clipped = false;
                for (size_t i = 0; i < polygon.size(); ++i)
                {
                    const size_t prev = polygon[(i + polygon.size() - 1) % polygon.size()];
                    const size_t curr = polygon[i];
                    const size_t next = polygon[(i + 1) % polygon.size()];
                    if (cross(prev, curr, next) <= 0.0)
                        continue;

                    bool contains_vertex = false;
                    for (size_t j = 0; j < polygon.size(); ++j)
                    {
                        const size_t candidate = polygon[j];
                        if (candidate == prev || candidate == curr || candidate == next)
                            continue;
                        if (point_in_or_on_triangle(candidate, prev, curr, next))
                        {
                            contains_vertex = true;
                            break;
                        }
                    }
                    if (contains_vertex)
                        continue;

                    HeightmeshTriangle& hm_tri = hm_tris.emplace_back();
                    hm_tri.tri[0] = base_idx + static_cast<uint32_t>(prev);
                    hm_tri.tri[1] = base_idx + static_cast<uint32_t>(curr);
                    hm_tri.tri[2] = base_idx + static_cast<uint32_t>(next);
                    hm_tri.flags = hm_flags;
                    hm_tri.ground_type = ground_type;
                    hm_tri.vegetation_type = vegetation_type;

                    polygon.erase(polygon.begin() + i);
                    clipped = true;
                    break;
                }

                // Self-intersections and other invalid outlines can have no
                // valid ear. Stop in a deterministic state instead of looping.
                if (!clipped)
                    break;
            }

            if (polygon.size() == 3 && cross(polygon[0], polygon[1], polygon[2]) > 0.0)
            {
                HeightmeshTriangle& hm_tri = hm_tris.emplace_back();
                hm_tri.tri[0] = base_idx + static_cast<uint32_t>(polygon[0]);
                hm_tri.tri[1] = base_idx + static_cast<uint32_t>(polygon[1]);
                hm_tri.tri[2] = base_idx + static_cast<uint32_t>(polygon[2]);
                hm_tri.flags = hm_flags;
                hm_tri.ground_type = ground_type;
                hm_tri.vegetation_type = vegetation_type;

            }

        }
    }

    void AppendObjects()
    {
        for (const auto& obj : params.layout.objs)
        {
            if (!bounds.Contains(obj.trans.position))
                continue; // not primary chunk for this obj

            auto& chunk_obj = chunk.objs.emplace_back();
            chunk_obj.trans = obj.trans;
            chunk_obj.model_id = obj.model_id;
            chunk_obj.color = 0xFFFFFFFF;
        }
    }

    void AppendObjectsHeightmeshes()
    {
        for (const auto& obj : params.layout.objs)
        {
            const auto& mgmodel = res.GetModels().GetByIndex(obj.model_id);

            if (!mgmodel.heightmesh)
                continue;

            auto& verts = mgmodel.heightmesh->GetVerts();
            auto& tris = mgmodel.heightmesh->GetTris();

            uint32_t base_idx = static_cast<uint32_t>(hm_verts.size());

            for (const auto& vert : verts)
            {
                auto world_pos = obj.trans.TransformPoint(vert);
                hm_verts.emplace_back(world_pos - glm::dvec3(chunk_center, 0.0));
            }

            for (const auto& tri : tris)
            {
                auto& hm_tri = hm_tris.emplace_back();
                hm_tri.tri[0] = base_idx + tri[0];
                hm_tri.tri[1] = base_idx + tri[1];
                hm_tri.tri[2] = base_idx + tri[2];
                hm_tri.flags = HMTF_HEIGHT | HMTF_OBSTRUCT;
            }
        }
    }

    static float SignedDistanceToLine(const glm::vec2& p0, const glm::vec2& p1, const glm::vec2& p)
    {
        glm::vec2 seg = p1 - p0;
        glm::vec2 to_p = p - p0;
        float cross = seg.x * to_p.y - seg.y * to_p.x;
        return cross / glm::length(seg);
    }

    void RasterizeHeightmesh()
    {
        struct TileUpdate
        {
            float override_height[3] = {0.0f, 0.0f, 0.0f};
            float override_height_weight[3] = {0.0f, 0.0f, 0.0f};
        };

        const float tile_size = static_cast<float>(tile_size_m);

        std::vector<TileUpdate> tile_updates(tiles.size());

        const glm::ivec2 grid_size(tiles_stride);
        const float eps = 1e-6f;

        // TODO: make faster
        for (const auto& hm_tri : hm_tris)
        {
            std::array<glm::vec2, 3> pos_ts;
            AABB2 tri_aabb_ts;

            for (int i = 0; i < 3; ++i)
            {
                glm::vec3 world_pos = hm_verts[hm_tri.tri[i]];
                glm::vec2 tile_pos = (glm::vec2(world_pos) - local_tiles_aabb.min) / tile_size;
                pos_ts[i] = tile_pos;
                tri_aabb_ts.AddPoint(tile_pos);
            }

            AABB2 grid_aabb{glm::vec2(0.0f), glm::vec2(grid_size)};
            if (!grid_aabb.CollidesWith(tri_aabb_ts))
                continue;

            float area2 = (pos_ts[1].x - pos_ts[0].x) * (pos_ts[2].y - pos_ts[0].y) -
                          (pos_ts[1].y - pos_ts[0].y) * (pos_ts[2].x - pos_ts[0].x);

            if (std::abs(area2) < eps)
                continue; // Skip degenerate triangles

            const int margin = 5;
            auto p0 = glm::clamp(glm::ivec2(glm::floor(tri_aabb_ts.min)) - margin, glm::ivec2(0), grid_size);
            auto p1 = glm::clamp(glm::ivec2(glm::ceil(tri_aabb_ts.max)) + margin + 1, glm::ivec2(0), grid_size);

            for (int y = p0.y; y < p1.y; ++y)
            {
                for (int x = p0.x; x < p1.x; ++x)
                {
                    glm::vec2 tile_center = glm::vec2(x, y) + 0.5f;

                    // Edge functions for barycentric coordinates
                    float e0 = (pos_ts[1].x - pos_ts[0].x) * (tile_center.y - pos_ts[0].y) -
                               (pos_ts[1].y - pos_ts[0].y) * (tile_center.x - pos_ts[0].x);
                    float e1 = (pos_ts[2].x - pos_ts[1].x) * (tile_center.y - pos_ts[1].y) -
                               (pos_ts[2].y - pos_ts[1].y) * (tile_center.x - pos_ts[1].x);
                    float e2 = (pos_ts[0].x - pos_ts[2].x) * (tile_center.y - pos_ts[2].y) -
                               (pos_ts[0].y - pos_ts[2].y) * (tile_center.x - pos_ts[2].x);

                    // Handle back-facing triangles
                    if (area2 < 0.0f)
                    {
                        e0 = -e0;
                        e1 = -e1;
                        e2 = -e2;
                    }

                    bool inside = (e0 >= 0.0f && e1 >= 0.0f && e2 >= 0.0f);

                    auto& tile = tiles[y * tiles_stride + x];
                    auto& tile_update = tile_updates[y * tiles_stride + x];

                    if (inside)
                    {
                        // Calculate normalized barycentric weights
                        float inv_area = 1.0f / std::abs(area2);
                        float v = e0 * inv_area; // weight for vert 2
                        float w = e1 * inv_area; // weight for vert 0
                        float u = e2 * inv_area; // weight for vert 1

                        float height = u * hm_verts[hm_tri.tri[0]].z + w * hm_verts[hm_tri.tri[1]].z +
                                       v * hm_verts[hm_tri.tri[2]].z;

                        if (hm_tri.flags & HMTF_HEIGHT)
                        {
                            tile_update.override_height[0] += height;
                            tile_update.override_height_weight[0] += 1.0f;
                        }
                        
                        if (hm_tri.flags & HMTF_OBSTRUCT)
                        {
                            tile.obstruction_level = 255;
                        }

                        if (hm_tri.flags & HMTF_DEFOREST)
                        {
                            tile.deforestation_level = 255;
                        }

                        tile.ground_type = hm_tri.ground_type;
                        tile.vegetation_type = hm_tri.vegetation_type;
                    }
                }
            }
        }

        // bleed obstruction levels
        for (uint32_t i = 0; i < 4; ++i)
        {
            for (int x = 0; x < static_cast<int>(tiles_stride); ++x)
            {
                for (int y = 0; y < static_cast<int>(tiles_stride); ++y)
                {
                    auto& tile = tiles[y * tiles_stride + x];

                    //if (tile.obstruction_level == 255)
                    //    continue;

                    for (int dy = -1; dy <= 1; ++dy)
                    {
                        for (int dx = -1; dx <= 1; ++dx)
                        {
                            if (dx == 0 && dy == 0)
                                continue;
                            int nx = x + dx;
                            int ny = y + dy;
                            if (nx >= 0 && nx < static_cast<int>(tiles_stride) && ny >= 0 &&
                                ny < static_cast<int>(tiles_stride))
                            {
                                auto& neighbor_tile = tiles[ny * tiles_stride + nx];
                                tile.obstruction_level = glm::max(
                                    tile.obstruction_level, static_cast<uint8_t>(neighbor_tile.obstruction_level / 2));
                                tile.deforestation_level = glm::max(
                                    tile.deforestation_level, static_cast<uint8_t>(neighbor_tile.deforestation_level / 2));
                            }
                        }
                    }
                }
            }
        }
        //
        // Linear Height Ramp via 2-Pass Distance Field
        //
        constexpr int radius = 30;
        int size = static_cast<int>(tiles_stride);
        float radius_tiles = static_cast<float>(radius);

        struct DistTile
        {
            float dist = 1e9f; // Distance in tile units
            float height = 0.0f;
        };
        std::vector<DistTile> dt(size * size);

        // 1. Initialize building source tiles
        for (int i = 0; i < size * size; ++i)
        {
            if (tiles[i].obstruction_level == 255)
            {
                dt[i].dist = 0.0f;
                dt[i].height = tile_updates[i].override_height[0];
            }
        }

        constexpr float d_ortho = 1.0f;      // Straight neighbor distance
        constexpr float d_diag = 1.4142135f; // Diagonal neighbor distance

        // 2. Pass 1: Forward Sweep (Top-Left to Bottom-Right)
        for (int y = 0; y < size; ++y)
        {
            for (int x = 0; x < size; ++x)
            {
                int idx = y * size + x;
                if (dt[idx].dist == 0.0f)
                    continue;

                auto propagate = [&](int nx, int ny, float step) {
                    if (nx >= 0 && nx < size && ny >= 0 && ny < size)
                    {
                        int nidx = ny * size + nx;
                        if (dt[nidx].dist + step < dt[idx].dist)
                        {
                            dt[idx].dist = dt[nidx].dist + step;
                            dt[idx].height = dt[nidx].height;
                        }
                    }
                };

                propagate(x - 1, y, d_ortho);    // Left
                propagate(x, y - 1, d_ortho);    // Top
                propagate(x - 1, y - 1, d_diag); // Top-Left
                propagate(x + 1, y - 1, d_diag); // Top-Right
            }
        }

        // 3. Pass 2: Backward Sweep (Bottom-Right to Top-Left)
        for (int y = size - 1; y >= 0; --y)
        {
            for (int x = size - 1; x >= 0; --x)
            {
                int idx = y * size + x;

                auto propagate = [&](int nx, int ny, float step) {
                    if (nx >= 0 && nx < size && ny >= 0 && ny < size)
                    {
                        int nidx = ny * size + nx;
                        if (dt[nidx].dist + step < dt[idx].dist)
                        {
                            dt[idx].dist = dt[nidx].dist + step;
                            dt[idx].height = dt[nidx].height;
                        }
                    }
                };

                propagate(x + 1, y, d_ortho);    // Right
                propagate(x, y + 1, d_ortho);    // Bottom
                propagate(x + 1, y + 1, d_diag); // Bottom-Right
                propagate(x - 1, y + 1, d_diag); // Bottom-Left
            }
        }

        // 4. Apply True Linear Blend
        for (int i = 0; i < size * size; ++i)
        {
            auto& tile = tiles[i];

            // Keep building footprints perfectly flat
            if (tile.obstruction_level == 255)
                continue;

            if (dt[i].dist <= radius_tiles)
            {
                // Exact linear falloff from 1.0 at building wall to 0.0 at radius
                float dist = dt[i].dist;
                float weight = 1.0f - (dist / radius_tiles);

                weight = glm::smoothstep(0.0f, 1.0f, weight); // Smooth the transition

                tile.height = glm::mix(tile.height, dt[i].height, weight);
            }
        }
    }

    void SetupLevels()
    {
        for (uint32_t y = 0; y < tiles_stride; ++y)
        {
            for (uint32_t x = 0; x < tiles_stride; ++x)
            {
                auto& tile = tiles[y * tiles_stride + x];
                auto pos = tiles_aabb.min + glm::dvec2(x, y) * tile_size_m;

                auto forest = forest_sampler.Get(pos);
                tile.forest_level = static_cast<uint8_t>(forest.intensity * 255.0f);
                if (tile.deforestation_level > 0)
                {
                    tile.forest_level = glm::min(tile.forest_level, static_cast<uint8_t>(255 - tile.deforestation_level));
                }

                if (tile.forest_level > 77 && tile.ground_type == GROUND_GRASS)
                {
                    tile.ground_type = GROUND_FOREST;

                    if (tile.forest_level > 200)
                    {
                        tile.vegetation_type = VEGETATION_FOREST;
                    }
                }

                // TODO: store density/type

                // TODO: reduce forest intensity by obstruction level
                // int deforestation = static_cast<int>(tile.obstruction_level);
                // tile.forest_level =
                //    static_cast<uint8_t>(glm::clamp(static_cast<int>(tile.forest_level) - deforestation, 0, 255));
            }
        }
    }

    void GenerateForest()
    {
        if (!gen_tree_objs && !gen_tree_billboards)
            return;

        // place trees
        std::vector<glm::dvec2> tree_positions;

        constexpr float tree_radius = 4.0f; // meters

        ChunkPoissonVariable(
            params.cfg.seed, params.coord, params.cfg.chunk_size_m, tree_radius, tree_radius, tree_radius,
            tree_positions,
            [&](glm::dvec2 pos) {
                //auto tile = GetTileAtPos(pos);
                //if (!tile)
                //    return 10.0f; // default radius

                //float density = static_cast<float>(tile->forest_level) / 255.0f;
                //density = glm::clamp(density, 0.0f, 1.0f);
                //return glm::mix(10.0f, 5.0f, density); // radius based on forest density
                return tree_radius; // fixed radius for now
            },
            [&](glm::dvec2 pos) {
                //auto tile = GetTileAtPos(pos);
                //if (!tile)
                //    return false;

                //return tile->forest_level > 0 && tile->obstruction_level < 127;
                return true;
            });

        std::array<uint32_t, 2> conifer_model_indices = {res.GetModels().GetIndexByName("spruce"),
                                                         res.GetModels().GetIndexByName("pine")};

        std::array<uint32_t, 2> deciduous_model_indices = {res.GetModels().GetIndexByName("commontree"),
                                                           res.GetModels().GetIndexByName("biggertree")};

        std::array<uint32_t, 2> bush_model_indices = {res.GetModels().GetIndexByName("bush1"),
                                                      res.GetModels().GetIndexByName("bush2")};

        std::mt19937 rng(params.cfg.seed + params.coord.x * 73856093 + params.coord.y * 19349663);
        std::uniform_real_distribution<float> dist(0.0f, 1.0f);

        for (const auto& pos : tree_positions)
        {
            if (!bounds.Contains(pos))
                continue;

            auto tile = GetTileAtPos(pos);
            if (!tile)
                continue;

            auto height = tile->height;
            height -= 1.0f;
            
            // random params
            auto type_vals = glm::vec3(dist(rng), dist(rng), dist(rng));
            auto scale = glm::mix(0.5f, 1.0f, dist(rng));
            auto angle_z = glm::mix(0.0f, glm::two_pi<float>(), dist(rng));
            auto brightness = glm::mix(0.85f, 1.0f, dist(rng));
            auto color_variation = glm::vec3(dist(rng), dist(rng), dist(rng)) * 0.1f + 0.9f;

            if (tile->forest_level == 0 || tile->obstruction_level >= 31)
                continue;

            if (tile->height < 12.0f)
                continue;

            if (type_vals[0] < 0.15f)
                continue; // skip some for variety

            auto bush_chance = 0.3f;
            auto deciduous_chance = 0.4f;

            if (tile->forest_level > 200)
            {
                bush_chance = 0.2f;
                deciduous_chance = 0.0f;

            }
            else if (tile->forest_level > 100)
            {
                bush_chance = 0.4f;
                deciduous_chance = 0.2f;
            }

            std::span<uint32_t> model_group;

            if (type_vals[1] < bush_chance)
            {
                model_group = bush_model_indices;
                scale *= 1.7f;
            }
            else if (type_vals[1] < (bush_chance + deciduous_chance))
            {
                model_group = deciduous_model_indices;
            }
            else
            {
                model_group = conifer_model_indices;

                if (tile->forest_level > 127)
                {
                    scale *= 1.5f; // larger trees in dense forest
                }
            }
        
            auto model_idx = model_group[static_cast<size_t>(type_vals[2] * 1000000.0f) % model_group.size()];

            auto obj_pos = glm::dvec3(pos, height);

            FarTransform obj_trans{};
            obj_trans.position = obj_pos;
            obj_trans.rotation = glm::angleAxis(angle_z, glm::vec3(0.0f, 0.0f, 1.0f));
            obj_trans.scale = scale;

            auto obj_matrix = obj_trans.ToFarMatrix();

            auto color = glm::packUnorm4x8(glm::vec4(color_variation * brightness, 1.0f));

            if (gen_tree_objs)
            {
                auto& obj = chunk.objs.emplace_back();
                obj.model_id = model_idx;
                obj.trans = obj_matrix;
                obj.color = color;
            }
            else
            {
                auto& obj_model = res.GetModels().GetByIndex(model_idx);
                AddMesh(obj_matrix, obj_model.cross_mesh_id, color);
            }
        }
    }

    void AddMesh(const FarMatrix& matrix, uint32_t mesh_id,
                 uint32_t color, float offset_intensity = 0.0f)
    {
        auto local_matrix = matrix.ToNearMatrix(glm::dvec3(chunk_center, 0.0));

        auto& mesh = res.GetMeshes().GetByIndex(mesh_id);

        auto base_vertex = static_cast<uint32_t>(raw_verts.size());
        for (const auto& mesh_vert : mesh.verts)
        {
            auto& vert = raw_verts.emplace_back();
            vert.pos = glm::vec3(local_matrix * glm::vec4(mesh_vert.pos, 1.0f));
            vert.normal = glm::vec3(local_matrix * glm::vec4(mesh_vert.normal, 0.0f));
            vert.uv = mesh_vert.uv;
            vert.color = color;

            if (offset_intensity > 0.0f)
            {
                auto far_pos = glm::dvec2(vert.pos) + chunk_center;
                vert.pos += glm::vec3(grass_sampler.GetOffset(far_pos) * (offset_intensity * mesh_vert.pos.z), 0.0f);
            }
        }

        for (const auto& mesh_tri : mesh.tris)
        {
            AddTriangle(base_vertex + mesh_tri.tri[0], base_vertex + mesh_tri.tri[1], base_vertex + mesh_tri.tri[2],
                        mesh_tri.material);
        }
    }

    void GenerateGrass()
    {
        if (!gen_grass)
            return;

        constexpr float grass_radius = 1.2f; // meters
        std::vector<glm::dvec2> grass_positions;

        auto grass_seed = params.cfg.seed ^ 0x62455000;

        ChunkPoissonVariable(
            grass_seed, params.coord, params.cfg.chunk_size_m, grass_radius, grass_radius, grass_radius,
            grass_positions,
            [&](glm::dvec2 pos) {
                return grass_radius; // fixed radius for now
            },
            [&](glm::dvec2 pos) {
                return true;
            });

        std::mt19937 rng(grass_seed + params.coord.x * 73856093 + params.coord.y * 19349663);
        std::uniform_real_distribution<float> dist(0.0f, 1.0f);

        for (const auto& pos : grass_positions)
        {
            if (!bounds.Contains(pos))
                continue;

            auto tile = GetTileAtPos(pos);
            if (!tile)
                continue;

            // random vals
            auto cull = dist(rng);
            auto mesh_idx_raw = rng();
            auto scale = glm::mix(1.1f, 1.5f, dist(rng));
            auto angle_z = glm::mix(0.0f, glm::two_pi<float>(), dist(rng));
            auto z_offset = glm::mix(0.0f, 0.1f, dist(rng));
            auto color_variation = glm::vec3(dist(rng), dist(rng), dist(rng)) * 0.1f + 0.95f;

            if (tile->obstruction_level > 50 || tile->vegetation_type == VEGETATION_NONE)
                continue; // skip grass in forest or obstruction
            
            if (tile->vegetation_type == VEGETATION_FOREST)
                continue; // TODO: forest stuff

            uint32_t mesh_idx = 0;
            glm::vec3 color(0.0f);
            bool align_field = false;
            float keep_chance = 1.0f - grass_cull_chance;

            if (cull > keep_chance)
                continue;

            if (tile->vegetation_type == VEGETATION_FIELD_WHEAT)
            {
                // TODO: make wheat meshes
                std::array<uint32_t, 2> mesh_ids = {res.GetMeshes().GetIndexByName("grass1"),
                                                    res.GetMeshes().GetIndexByName("grass5")};

                mesh_idx = mesh_ids[static_cast<size_t>(mesh_idx_raw % mesh_ids.size())];
            
                scale *= 1.3f;
                color = glm::vec3(1.0f, 0.85f, 0.5f);
                align_field = true;
            }
            else // grass
            {
                if (tile->forest_level > 200)
                    continue;

                auto density = grass_sampler.GetDensity(pos);
                auto grass_keep_chance = glm::mix(0.1f, 1.0f, density);

                if (tile->forest_level > 0)
                {
                    // more grass around forests
                    auto forest_factor = static_cast<float>(tile->forest_level) / 255.0f;
                    forest_factor = glm::clamp(UnMix(0.0f, 0.1f, forest_factor), 0.0f, 1.0f);
                    grass_keep_chance = glm::max(grass_keep_chance, forest_factor * 2.0f);
                    scale *= glm::mix(1.0f, 2.0f, forest_factor);
                }
                else
                {
                    scale *= glm::mix(0.5f, 1.0f, density);
                }

                keep_chance *= grass_keep_chance;

                if (cull > keep_chance)
                    continue;

                std::array<uint32_t, 5> mesh_ids = {
                    res.GetMeshes().GetIndexByName("grass4"), res.GetMeshes().GetIndexByName("grass2"),
                    res.GetMeshes().GetIndexByName("grass3"), res.GetMeshes().GetIndexByName("grass1"),
                    res.GetMeshes().GetIndexByName("grass5")};

                constexpr size_t meshes_small = 3;

                const bool allow_big = tile->obstruction_level == 0;
                const auto mesh_idx_max = allow_big ? mesh_ids.size() : meshes_small;
                mesh_idx = mesh_ids[static_cast<size_t>(mesh_idx_raw % mesh_idx_max)];

                color = color_sampler.GetGrassColor(pos);
            }

            color *= grass_sampler.GetBrightness(pos);
            color *= color_variation;
            auto color_packed = glm::packUnorm4x8(glm::vec4(color, 1.0f));
            
            auto height = tile->height;
            height -= 0.3f * scale + z_offset;

            FarTransform obj_trans{};
            obj_trans.position = glm::dvec3(pos, height);
            if (align_field)
            {
                constexpr double spacing = 2.0;
                obj_trans.position.x = glm::round(obj_trans.position.x / spacing) * spacing;
                angle_z = (angle_z / glm::pi<float>() - 1.0f) * glm::radians(5.0f);
            }
            obj_trans.rotation = glm::angleAxis(angle_z, glm::vec3(0.0f, 0.0f, 1.0f));
            obj_trans.scale = scale;

            AddMesh(obj_trans.ToFarMatrix(), mesh_idx, color_packed, 1.0f);
        }
    }

    void TriangulateTerrain()
    {
        std::vector<glm::dvec2> terrain_points;

        const float r = 3.0f / terrain_density_scale;
        const float r_min = 2.0f / terrain_density_scale;
        const float r_border = r * 5.0f / terrain_density_scale;

        // append corners
        const auto terrain_points_margin = static_cast<double>(params.cfg.chunk_size_m);
        auto c0 = bounds.min - terrain_points_margin;
        auto c1 = bounds.max + terrain_points_margin;
        terrain_points.emplace_back(c0);
        terrain_points.emplace_back(glm::dvec2(c1.x, c0.y));
        terrain_points.emplace_back(c1);
        terrain_points.emplace_back(glm::dvec2(c0.x, c1.y));

        ChunkPoissonVariable(
            params.cfg.seed, params.coord, params.cfg.chunk_size_m, r_min, r, r_border, terrain_points,
            [&](glm::dvec2 pos) {
                auto tile = GetTileAtPos(pos);

                float density = tile ? static_cast<float>(tile->obstruction_level) / 64.0f : 0.0f;
                density = glm::clamp(density, 0.0f, 1.0f);
                return glm::mix(r, r_min, density);
            },
            [&](glm::dvec2 pos) {
                auto tile = GetTileAtPos(pos);
                if (!tile)
                {
                    return false;
                }

                return tile->obstruction_level < 127;
            });

        // extract cuts from HM
        std::vector<glm::vec3> cut_verts;
        std::map<uint32_t, uint32_t> hm_to_cut_verts;
        std::set<std::tuple<uint32_t, uint32_t>> cut_edges;
        std::set<mg::Triangle> cut_tris;

        for (const auto& hm_tri : hm_tris)
        {
            if ((hm_tri.flags & HMTF_CUT) == 0)
                continue;

            auto tri = hm_tri.tri;
            for (int i = 0; i < 3; ++i)
            {
                uint32_t v_idx = tri[i];
                auto it = hm_to_cut_verts.find(v_idx);
                if (it == hm_to_cut_verts.end())
                {
                    uint32_t new_idx = static_cast<uint32_t>(cut_verts.size());
                    cut_verts.emplace_back(hm_verts[v_idx]);
                    hm_to_cut_verts[v_idx] = new_idx;
                    tri[i] = new_idx;
                }
                else
                {
                    tri[i] = it->second;
                }
            }

            const auto& v = tri.verts;
            for (int i = 0; i < 3; ++i)
            {
                size_t v0 = v[i];
                size_t v1 = v[(i + 1) % 3];
                if (v0 > v1)
                    std::swap(v0, v1);
                cut_edges.emplace(v0, v1);
            }

            // add sorted tri to set
            tri.Sort();
            cut_tris.insert(tri);
        }

        auto terrain_points_offset = cut_verts.size();

        std::vector<tpp::Delaunay::Point> del_points;
        for (const auto& p : cut_verts)
        {
            del_points.emplace_back(p.x, p.y);
        }

        for (const auto& p : terrain_points)
        {
            del_points.emplace_back(p.x - chunk_center.x, p.y - chunk_center.y);
        }

        tpp::Delaunay delaunay(del_points);

        std::vector<int> segments;

        // add corners segments
        segments.push_back(static_cast<int>(terrain_points_offset + 0));
        segments.push_back(static_cast<int>(terrain_points_offset + 1));
        segments.push_back(static_cast<int>(terrain_points_offset + 1));
        segments.push_back(static_cast<int>(terrain_points_offset + 2));
        segments.push_back(static_cast<int>(terrain_points_offset + 2));
        segments.push_back(static_cast<int>(terrain_points_offset + 3));
        segments.push_back(static_cast<int>(terrain_points_offset + 3));
        segments.push_back(static_cast<int>(terrain_points_offset + 0));

        for (const auto& [v0, v1] : cut_edges)
        {
            segments.push_back(static_cast<int>(v0));
            segments.push_back(static_cast<int>(v1));
        }

        delaunay.setSegmentConstraint(segments);

        delaunay.Triangulate();

        const bool sink_border = terrain_density_scale < 1.0f;
        const float sink_amount = r * 0.75f / terrain_density_scale;

        auto terrain_bounds = local_bounds;
        if (sink_border)
        {
            terrain_bounds.min -= glm::vec2(sink_amount);
            terrain_bounds.max += glm::vec2(sink_amount);
        }

        std::map<uint32_t, uint32_t> vertex_map; // maps delaunay vertex index to raw vertex index
        std::vector<glm::vec3> normals(terrain_points_offset + terrain_points.size(), glm::vec3(0.0f));

        for (const auto& face : delaunay.faces())
        {
            std::array<int, 3> v = {face.Org(), face.Dest(), face.Apex()};
            if (v[0] < 0 || v[1] < 0 || v[2] < 0)
            {
                continue; // skip invalid faces
            }

            std::array<glm::vec3, 3> vert_pos;
            for (int i = 0; i < 3; ++i)
            {
                if (v[i] < static_cast<int>(terrain_points_offset))
                {
                    vert_pos[i] = cut_verts[v[i]];
                }
                else
                {
                    int terrain_idx = v[i] - static_cast<int>(terrain_points_offset);
                    auto tile = GetTileAtPos(terrain_points[terrain_idx]);
                    auto height = tile ? tile->height : 0.0f;
                    vert_pos[i] = glm::vec3(terrain_points[terrain_idx] - chunk_center, height);
                }
            }

            // accumulate normals
            auto tri_normal = glm::normalize(glm::cross(vert_pos[1] - vert_pos[0], vert_pos[2] - vert_pos[0]));
            for (int i = 0; i < 3; ++i)
            {
                normals[v[i]] += tri_normal;
            }

            // check if triangle is not a heightmesh triangle
            mg::Triangle tri_check(v[0], v[1], v[2]);
            tri_check.Sort();

            if (cut_tris.contains(tri_check))
            {
                continue; // skip heightmesh triangles
            }

            auto centroid = (vert_pos[0] + vert_pos[1] + vert_pos[2]) / 3.0f;

            // check if out of bounds
            if (!terrain_bounds.Contains(centroid))
            {
                continue;
            }

            auto& tri = raw_tris.emplace_back();
            tri.material.type = mg::TPL_MATERIAL_TERRAIN;

            // push vertices
            for (int i = 0; i < 3; ++i)
            {
                auto it = vertex_map.find(v[i]);

                if (it == vertex_map.end())
                {
                    uint32_t new_idx = static_cast<uint32_t>(raw_verts.size());

                    auto pos = vert_pos[i];
                    auto& vert = raw_verts.emplace_back();
                    vert.pos = pos;
                    vert.uv = glm::vec2(pos) * 0.1f;

                    vertex_map[v[i]] = new_idx;

                    tri.tri[i] = new_idx;

                    // ctx.chunk->aabb.AddPoint(vert.pos);
                }
                else
                {
                    tri.tri[i] = it->second;
                }
            }
        }

        // finalize normals
        for (const auto& [v_idx, c_idx] : vertex_map)
        {
            auto& vert = raw_verts[c_idx];
            vert.normal = glm::normalize(normals[v_idx]);
        }
    }

    uint32_t GetTerrainColor(const glm::dvec2& pos) const
    {
        const auto tile = GetTileAtPos(pos);
        const auto ground_type = tile ? tile->ground_type : GROUND_GRASS;
        const auto forest_level = tile ? static_cast<float>(tile->forest_level) / 255.0f : 0.0f;

        // auto sea_level = tile ? tile->height : -100.0f;

        auto ground_type_level = ground_type == GROUND_FOREST ? forest_level : 0.0f;

        auto color = color_sampler.Get(pos, ground_type, ground_type_level);
        return glm::packUnorm4x8(glm::vec4(color, 1.0f));
    }

    void GenerateOutputMesh()
    {
        // TODO: get these from somewhere
        auto terrain_material_id = res.GetMaterials().GetIndexByName("grass");
        const float terrain_uv_scale = 0.1f;

        // set material for terrain triangles
        for (auto& tri : raw_tris)
        {
            if (tri.material.type == mg::TPL_MATERIAL_TERRAIN)
            {
                tri.material.id = terrain_material_id;
            }
        }

        // sort by material for batching
        std::sort(raw_tris.begin(), raw_tris.end(),
                  [](const RawMeshTriangle& a, const RawMeshTriangle& b) { return a.material.id < b.material.id; });

        auto& chunk_mesh = chunk.mesh;

        for (const auto& tri : raw_tris)
        {
            if (tri.material.type == mg::TPL_MATERIAL_HEIGHTMESH)
                continue; // dont export that

            // add surface range if material changed
            if (chunk_mesh.surfaces.empty() || chunk_mesh.surfaces.back().material_id != tri.material.id)
            {
                auto& surface = chunk_mesh.surfaces.emplace_back();
                surface.material_id = tri.material.id;
                surface.tri_offset = static_cast<uint32_t>(chunk_mesh.tris.size());
                surface.tri_count = 1;
            }
            else
            {
                ++chunk_mesh.surfaces.back().tri_count;
            }

            const bool is_terrain = tri.material.type == mg::TPL_MATERIAL_TERRAIN;

            auto& out_tri = chunk.mesh.tris.emplace_back();

            for (uint32_t i = 0; i < 3; ++i)
            {
                auto& vert = raw_verts[tri.tri[i]];

                // check if already in output
                if (vert.out_vertex_idx != INVALID_ID)
                {
                    out_tri[i] = vert.out_vertex_idx;
                    continue;
                }

                vert.out_vertex_idx = static_cast<uint32_t>(chunk_mesh.verts.size());
                out_tri[i] = vert.out_vertex_idx;

                auto& out_vert = chunk_mesh.verts.emplace_back();

                // copy position
                out_vert.pos = vert.pos;

                auto far_pos = glm::dvec3(out_vert.pos) + glm::dvec3(chunk_center, 0.0);
                chunk.aabb.AddPoint(glm::vec3(far_pos));

                // normalize normal
                out_vert.normal = glm::dot(vert.normal, vert.normal) > 0.0001f ? glm::normalize(vert.normal)
                                                                               : glm::vec3(0.0f, 0.0f, 1.0f);

                // calc uv
                out_vert.uv = is_terrain ? vert.pos * terrain_uv_scale : vert.uv;

                // set color
                out_vert.color = is_terrain ? GetTerrainColor(glm::dvec2(far_pos)) : vert.color;
            }
        }
    }
};

} // namespace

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
