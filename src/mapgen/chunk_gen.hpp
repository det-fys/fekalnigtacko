#pragma once

#include "chunk.hpp"
#include "samplers.hpp"
#include "utils/spline.hpp"

namespace mg
{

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

    uint32_t out_vertex_idx = INVALID_ID;
};

constexpr uint32_t TERRAIN_MAT_ID = INVALID_RES_ID;

struct RawMeshTriangle
{
    mg::Triangle tri;
    uint32_t mat_id = TERRAIN_MAT_ID; // either material id or area type id
};

class ChunkGenerator
{
public:
    ChunkGenerator(const mg::ResourceSet& res, const mg::ChunkParams& params, mg::Chunk& chunk);
    void Generate();

private:
    // utils
    uint32_t GetTileIndexAtPos(const glm::dvec2& pos) const;
    ChunkTile* GetTileAtPos(const glm::dvec2& pos);
    const ChunkTile* GetTileAtPos(const glm::dvec2& pos) const;

    void AddTriangle(uint32_t v0, uint32_t v1, uint32_t v2, mg::TemplateMaterialRef material);
    void AddMesh(const FarMatrix& matrix, uint32_t mesh_id, uint32_t color, float offset_intensity = 0.0f);

    uint32_t GetTerrainColor(const glm::dvec2& pos) const;

    // init
    void SetupLod();
    void InitHeightmap();

    // J&Ps
    void GenerateJunctionAndPathMeshes();
    void GenerateJunctionMesh(const Junction& junction, JunctionGenInfo& junction_gen);
    glm::dvec3 DeformJunctionVertex(const mg::TemplateMesh& mesh, const Junction& junction, const glm::vec3& pos,
                                    std::span<const float> link_weights) const;
    void GeneratePathMesh(uint32_t path_id);
    void LoadJunctionLinkProfileVertices(const Junction& junction, const JunctionGenInfo& junction_gen,
                                         uint32_t link_idx, std::span<uint32_t> out_verts) const;
    void InsertPathProfileVertices(const mg::TemplateProfile& profile, const SplinePath& spline, double t, float uv_t,
                                   std::span<uint32_t> out_verts);
    void TriangulatePathSegment(const mg::TemplateProfile& profile, std::span<uint32_t> start_verts,
                                std::span<uint32_t> end_verts, bool is_final, float uv_t = 0.0f);

    void GenerateAreas();
    
    void AppendObjects();
    
    void RasterizeAreaMesh();
    
    void SetupLevels();
    void GenerateForest();
    void GenerateGrass();

    void TriangulateTerrain();
    void GenerateOutputMesh();

private:
    const ResourceSet& res_;
    const ChunkParams& params_;
    mg::Chunk& chunk_;
    AABBD2 bounds_;
    AABBD2 extended_bounds_;
    glm::dvec2 chunk_center_;
    AABB2 local_bounds_; // in local chunk space

    // lod
    bool collision_only_ = false;
    bool gen_tree_objs_ = false;
    bool gen_tree_billboards_ = false;
    bool gen_grass_ = false;
    float grass_cull_chance_ = 0.0f;
    float terrain_density_scale_ = 1.0f;
    float path_segment_length_scale_ = 1.0f;

    // samplers
    TerrainHeightSampler height_sampler_;
    ForestSampler forest_sampler_;
    TerrainColorSampler color_sampler_;
    GrassSampler grass_sampler_;

    // tiles
    double tile_size_m_;
    uint32_t tiles_border_;
    uint32_t tiles_stride_;
    std::vector<mg::ChunkTile> tiles_;
    AABBD2 tiles_aabb_;
    AABB2 local_tiles_aabb_; // in local chunk space

    // J&Ps
    std::vector<JunctionGenInfo> junctions_gen_;
    std::array<SplinePath, 4> temp_paths_;

    // raw mesh - both visual/collision and heightmesh
    std::vector<RawMeshVertex> verts_;
    std::vector<RawMeshTriangle> tris_;
    std::vector<RawMeshTriangle> area_tris_;
};

}