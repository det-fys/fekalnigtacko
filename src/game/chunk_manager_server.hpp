#pragma once

#include "mapgen/chunk_manager.hpp"
#include "map_object_collision.hpp"
#include "chunk_compound_collision.hpp"

namespace game
{

class World;

struct ServerChunkObjData
{
    FarTransform trans;
    net::ObjNum objnum = 0;
    std::shared_ptr<const assets::Model> model;
    std::unique_ptr<MapObjectCollision> col;
    bool is_in_compound = false;
};

struct ServerChunkData
{
    glm::ivec2 coord{0};
    glm::dvec3 center{0.0};
    std::unique_ptr<MapObjectCollision> col;

    std::vector<ServerChunkObjData> objs;

    std::unique_ptr<ChunkCompoundCollision> compound_col;
};

class ServerChunkManager : public mg::ChunkManager
{
public:
    ServerChunkManager(std::shared_ptr<const mg::ResourceSet> res, const mg::MapConfig& map_cfg, World& world);
    DELETE_COPY_MOVE(ServerChunkManager)

    void PregenerateAllChunks();

    void SpawnObj(net::ObjNum objnum);
    std::unique_ptr<MapObjectCollision> DestroyObj(net::ObjNum objnum, const MapObjectBreakInfo& info);

protected:
    virtual void GetChunkParams(mg::ChunkParams& out_params) override;

    virtual bool LoadCachedChunk(const mg::ChunkParams& params, mg::Chunk& mg_chunk) override;
    bool LoadCachedChunk(const mg::ChunkParams& params, mg::Chunk& mg_chunk, bool dry_run);
    virtual void SaveCachedChunk(const mg::ChunkParams& params, const mg::Chunk& mg_chunk) override;

    virtual void OnChunkGenerated(const mg::ChunkGenData& gen_data) override;
    virtual void OnChunkRemoved(const glm::ivec2& coord) override;

private:
    std::string GetCachePath(const mg::ChunkParams& params) const;

    void CreateObjCollision(ServerChunkObjData& obj_data);

private:
    World& world_;

    std::unordered_map<glm::ivec2, ServerChunkData> chunks_;

    std::vector<char> cache_buf_;
};

} // namespace game