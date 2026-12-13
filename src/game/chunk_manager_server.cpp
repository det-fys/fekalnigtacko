#include "chunk_manager_server.hpp"

#include "collision/object_info.hpp"
#include "world.hpp"

#include "chunk_obj_num.hpp"
#include "net/inmessage.hpp"
#include "net/outmessage.hpp"
#include "utils/files.hpp"

namespace
{

constexpr uint32_t CHUNK_CACHE_MAGIC = static_cast<uint32_t>('KNHC');

template <class T>
void WriteBinArray(net::OutMessage& msg, const std::vector<T>& arr)
{
    msg.Write(static_cast<uint32_t>(arr.size()));
    if (!arr.empty())
    {
        msg.Write(arr.data(), arr.size() * sizeof(T));
    }
}

template <class T>
bool ReadBinArray(net::InMessage& msg, std::vector<T>& arr)
{
    uint32_t count = 0;
    if (!msg.Read(count))
        return false;
    arr.resize(count);
    if (count > 0)
    {
        if (!msg.Read(arr.data(), count * sizeof(T)))
            return false;
    }
    return true;
}

} // namespace

game::ServerChunkManager::ServerChunkManager(std::shared_ptr<const mg::ResourceSet> res, const mg::MapConfig& map_cfg,
                                             World& world)
    : mg::ChunkManager(res, map_cfg), world_(world)
{
}

void game::ServerChunkManager::PregenerateAllChunks()
{
    const auto& map_cfg = GetMapConfig();
    const auto& res = *GetResourceSet();

    for (uint32_t y = 0; y < map_cfg.chunks; ++y)
    {
        for (uint32_t x = 0; x < map_cfg.chunks; ++x)
        {
            glm::ivec2 coord(x, y);
            coord -= map_cfg.chunks / 2; // center at (0,0)

            mg::ChunkParams params{};
            params.cfg = map_cfg;
            params.coord = coord;
            GetChunkParams(params);

            std::cout << "pregenerating chunk [" << coord.x << "," << coord.y << "] (lod=" << params.lod
                      << ", hash=" << params.hash << ") ...";

            mg::Chunk mg_chunk{};
            if (!LoadCachedChunk(params, mg_chunk, true))
            {
                mg_chunk = mg::GenerateChunk(res, params);
                SaveCachedChunk(params, mg_chunk);
                std::cout << " done" << std::endl;
            }
            else
            {
                std::cout << " skipped (already cached)" << std::endl;
            }
        }
    }
}

void game::ServerChunkManager::SpawnObj(net::ObjNum objnum)
{
    auto [chunk_coord, obj_idx] = DecodeChunkObjNum(objnum);
    auto chunk_it = chunks_.find(chunk_coord);
    if (chunk_it == chunks_.end()) // chunk not loaded
        return;

    auto& chunk_data = chunk_it->second;
    if (obj_idx >= chunk_data.objs.size())
        return;

    CreateObjCollision(chunk_data.objs[obj_idx]);
}

std::unique_ptr<game::MapObjectCollision> game::ServerChunkManager::DestroyObj(net::ObjNum objnum,
                                                                               const MapObjectBreakInfo& info)
{
    auto [chunk_coord, obj_idx] = DecodeChunkObjNum(objnum);
    auto chunk_it = chunks_.find(chunk_coord);
    if (chunk_it == chunks_.end()) // chunk not loaded
        return nullptr;

    auto& chunk_data = chunk_it->second;
    if (obj_idx >= chunk_data.objs.size())
        return nullptr;

    auto& obj_data = chunk_data.objs[obj_idx];
    if (obj_data.col)
        obj_data.col->Break(info);
    return std::move(obj_data.col);
}

void game::ServerChunkManager::GetChunkParams(mg::ChunkParams& out_params)
{
    world_.GetChunkParams(out_params);
    out_params.collision_only = true;
}

bool game::ServerChunkManager::LoadCachedChunk(const mg::ChunkParams& params, mg::Chunk& mg_chunk)
{
    return LoadCachedChunk(params, mg_chunk, false);
}

bool game::ServerChunkManager::LoadCachedChunk(const mg::ChunkParams& params, mg::Chunk& mg_chunk, bool dry_run)
{
    auto path = GetCachePath(params);
    if (!fs::FileExists(path))
        return false;

    auto data = fs::ReadFileAsString(path);
    if (data.empty())
        return false;

    // deserialize chunk
    net::InMessage msg(data.data(), data.size());

    // check magic
    uint32_t magic = 0;
    if (!msg.Read(magic) || magic != CHUNK_CACHE_MAGIC)
        return false;

    // check hash
    uint64_t hash = 0;
    if (!msg.Read(hash) || hash != params.hash)
        return false;

    if (dry_run)
    {
        // just check if the chunk is valid, dont actually read it
        return true;
    }

    if (!msg.ReadBin(mg_chunk.coord) || !msg.ReadBin(mg_chunk.center) || !msg.ReadBin(mg_chunk.lod) ||
        !msg.ReadBin(mg_chunk.aabb))
        return false;

    // mesh
    if (!ReadBinArray(msg, mg_chunk.mesh.verts) || !ReadBinArray(msg, mg_chunk.mesh.tris) ||
        !ReadBinArray(msg, mg_chunk.mesh.surfaces))
        return false;

    // objs
    if (!ReadBinArray(msg, mg_chunk.objs))
        return false;

    return true;
}

void game::ServerChunkManager::SaveCachedChunk(const mg::ChunkParams& params, const mg::Chunk& mg_chunk)
{
    auto path = GetCachePath(params);

    // serialize chunk
    cache_buf_.clear();
    net::OutMessage msg(cache_buf_);
    msg.Write(CHUNK_CACHE_MAGIC);
    msg.Write(params.hash);
    msg.WriteBin(mg_chunk.coord);
    msg.WriteBin(mg_chunk.center);
    msg.WriteBin(mg_chunk.lod);
    msg.WriteBin(mg_chunk.aabb);

    // mesh
    WriteBinArray(msg, mg_chunk.mesh.verts);
    WriteBinArray(msg, mg_chunk.mesh.tris);
    WriteBinArray(msg, mg_chunk.mesh.surfaces);

    // objs
    WriteBinArray(msg, mg_chunk.objs);

    fs::WriteFile(path, std::string_view(cache_buf_.data(), cache_buf_.size()));
}

void game::ServerChunkManager::OnChunkGenerated(const mg::ChunkGenData& gen_data)
{
    auto& chunk_data = chunks_[gen_data.coord];
    chunk_data.coord = gen_data.coord;
    chunk_data.center = gen_data.center;

    // generate collision
    FarTransform trans{};
    trans.position = gen_data.center;
    chunk_data.col.reset();
    chunk_data.col = std::make_unique<MapObjectCollision>(world_, gen_data.model, 0, trans, 0);

    // add objs
    chunk_data.objs.clear();
    chunk_data.objs.resize(gen_data.objs.size());
    
    auto compound_col = std::make_unique<ChunkCompoundCollision>(world_.GetBtWorld(), gen_data.center);

    for (uint32_t i = 0; i < gen_data.objs.size(); ++i)
    {
        const auto& gen_obj = gen_data.objs[i];
        auto& obj_data = chunk_data.objs[i];

        obj_data.trans = FarTransform::FromFarMatrix(gen_obj.trans);
        obj_data.model = gen_obj.model;
        obj_data.objnum = EncodeChunkObjNum(gen_data.coord, i);

        if (!obj_data.model)
            continue;

        // add undestructible objects to compound collision if possible
        if (compound_col->AddObject(*obj_data.model, obj_data.trans))
        {
            obj_data.is_in_compound = true;
            continue; // added to compound collision, dont create individual collision
        }

        //auto cshape = obj_data.model->GetColShape();
        //if (!cshape)
        //    continue;

        //auto rel_trans = obj_data.trans;
        //rel_trans.position -= gen_data.center; // relative to chunk center
        //compound_shape->addChildShape(rel_trans.ToBtTransform(), cshape);

        if (!world_.IsObjDestroyed(obj_data.objnum))
        {
            CreateObjCollision(obj_data);
        }
    }

    if (compound_col->AddToWorld())
    {
        chunk_data.compound_col = std::move(compound_col);
    }

    //chunk_data.compound_shape = std::move(compound_shape);
    //chunk_data.compound_col = std::make_unique<btRigidBody>(0, nullptr, chunk_data.compound_shape.get());

    //FarTransform compound_trans{};
    //compound_trans.position = gen_data.center;
    //chunk_data.compound_col->setWorldTransform(compound_trans.ToBtTransform());

    //collision::SetObjectInfo(chunk_data.compound_col.get(), collision::OT_UNDEFINED, 0, nullptr);

    //world_.GetBtWorld().addRigidBody(chunk_data.compound_col.get(), collision::OG_STATIC, ~collision::OG_STATIC);
}

void game::ServerChunkManager::OnChunkRemoved(const glm::ivec2& coord)
{
    auto it = chunks_.find(coord);
    if (it == chunks_.end())
        return;

    chunks_.erase(it);
}

std::string game::ServerChunkManager::GetCachePath(const mg::ChunkParams& params) const
{
    return "cache/chunk_" + std::to_string(params.cfg.seed) + "_" + std::to_string(params.coord.x) + "_" +
           std::to_string(params.coord.y) + ".bin";
}

void game::ServerChunkManager::CreateObjCollision(ServerChunkObjData& obj_data)
{
    if (!obj_data.model || obj_data.col || obj_data.is_in_compound)
        return;

    obj_data.col = std::make_unique<MapObjectCollision>(world_, obj_data.model, obj_data.objnum, obj_data.trans,
                                                        MAPOBJ_DESTRUCTIBLE);
}
