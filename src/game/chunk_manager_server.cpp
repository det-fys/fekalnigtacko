#include "chunk_manager_server.hpp"

#include "collision/object_info.hpp"
#include "world.hpp"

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

game::ServerChunkManager::~ServerChunkManager()
{
    // remove collisions
    for (auto& [coord, chunk_data] : chunks_)
    {
        RemoveChunkCollision(chunk_data);
    }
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

    RemoveChunkCollision(chunk_data); // ensure old one is removed first
    chunk_data.col_mesh = gen_data.model->GetColMeshShared();
    CreateChunkCollision(chunk_data);
}

void game::ServerChunkManager::OnChunkRemoved(const glm::ivec2& coord)
{
    auto it = chunks_.find(coord);
    if (it == chunks_.end())
        return;

    RemoveChunkCollision(it->second);
    chunks_.erase(it);
}

void game::ServerChunkManager::CreateChunkCollision(ServerChunkData& chunk_data)
{
    if (!chunk_data.col_mesh)
        return;

    // TODO: make class or use MapCollisionObject

    btVector3 local_inertia(0, 0, 0);

    chunk_data.col_body = std::make_unique<btRigidBody>(
        btRigidBody::btRigidBodyConstructionInfo(0.0f, nullptr, chunk_data.col_mesh->GetShape(), local_inertia));

    // trans
    FarTransform trans{};
    trans.position = chunk_data.center;

    chunk_data.col_body->setWorldTransform(trans.ToBtTransform());

    int col_mask = ~collision::OG_STATIC;

    collision::SetObjectInfo(chunk_data.col_body.get(), collision::OT_UNDEFINED, col_mask, nullptr);
    world_.GetBtWorld().addRigidBody(chunk_data.col_body.get(), collision::OG_STATIC, col_mask);
}

void game::ServerChunkManager::RemoveChunkCollision(ServerChunkData& chunk_data)
{
    if (!chunk_data.col_body)
        return;

    world_.GetBtWorld().removeRigidBody(chunk_data.col_body.get());
    chunk_data.col_body.reset();
}

std::string game::ServerChunkManager::GetCachePath(const mg::ChunkParams& params) const
{
    return "cache/chunk_" + std::to_string(params.cfg.seed) + "_" + std::to_string(params.coord.x) + "_" +
           std::to_string(params.coord.y) + ".bin";
}
