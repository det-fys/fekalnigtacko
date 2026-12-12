#pragma once

#include <concepts>
#include <set>
#include <optional>

#include "mapinstance.hpp"
#include "collision/dynamicsworld.hpp"
#include "entity.hpp"
#include "net/defs.hpp"
#include "player_input.hpp"
#include "usable.hpp"
#include "item_instance.hpp"
#include "chunk_manager_server.hpp"
#include "world_info.hpp"
#include "mapgen/samplers.hpp"
#include "mapgen/map_layout.hpp"
#include "mapgen/path_gen.hpp"
#include "mapgen/map_layout_chunkizer.hpp"

namespace game
{

enum DamageType
{
    DAMAGE_OTHER,
    DAMAGE_BULLET,
    DAMAGE_CRASH,
    DAMAGE_EXPLOSION,
};

class HumanCharacter;

struct DamageInfo
{
    DamageType type = DAMAGE_OTHER;
    float damage = 0.0f;
    float impulse = 0.0f;
    glm::dvec3 from_pos{};
    glm::dvec3 impact_pos{};
    glm::vec3 normal{};
    HumanCharacter* inflictor = nullptr;
    const btCollisionObject* hit_object = nullptr;
    bool direct_hit = true;
};

struct BulletInfo
{
    HumanCharacter* shooter;
    glm::dvec3 start;
    glm::dvec3 end;
    float damage;
    float impulse;
};

struct ExplosionInfo
{
    HumanCharacter* inflictor;
    glm::dvec3 center;
    float radius;
    float damage;
    float impulse;
    collision::ObjectCallback* direct_hit;
};

struct WorldInfo
{
    WorldType type = WORLD_TYPE_MAP;
    std::string mapname;
};

class World;

struct ProceduralWorldComponent
{
    std::shared_ptr<const mg::ResourceSet> res;
    mg::MapLayout map;
    mg::MapLayoutChunkizer chunkizer;
    std::vector<char> chunk_layout_buffer;
    ServerChunkManager chunk_manager;
    mg::TerrainHeightSampler terrain_sampler;
    std::vector<std::tuple<glm::dvec3, float>> requested_areas;
    assets::Graph graph;

    ProceduralWorldComponent(std::shared_ptr<const mg::ResourceSet> res, mg::MapLayout&& map, World& world);
};

class World : public collision::DynamicsWorld, public net::MsgProducer, public net::LocalMsgProducer, public Scheduler
{
public:
    World(const collision::DynamicsWorldInfo& col_info, const WorldInfo& world_info);
    DELETE_COPY_MOVE(World)

    void SendInitData(Player& player, net::OutMessage& msg);

    // spawn entity of type T
    template <std::derived_from<Entity> T, typename... TArgs>
    T& Spawn(TArgs&&... args)
    {
        auto ent = std::make_unique<T>(*this, std::forward<TArgs>(args)...);
        auto& ref = *ent;
        RegisterEntity(std::move(ent));
        return ref;
    }

    net::EntNum GetNewEntnum();
    void RegisterEntity(std::unique_ptr<Entity> ent);

    virtual void Update(int64_t delta_time);
    void FinishFrame();

    virtual void DestructibleDestroyed(net::ObjNum num, std::unique_ptr<MapObjectCollision> col);

    Entity* GetEntity(net::EntNum entnum);

    bool IsObjDestroyed(net::ObjNum objnum) const { return destroyed_objs_.contains(objnum); }
    void RespawnObj(net::ObjNum objnum);

    const UseTarget* GetBestUseTarget(PlayerCharacter& character, UseTargetQueryResult& res);

    const assets::Map* GetMap() const { return map_ ? &map_->GetMap() : nullptr; }
    const std::string* GetMapName() const { return map_ ? &map_->GetName() : nullptr; }
    const assets::Graph* GetRoadGraph() const;
    const std::span<const FarTransform> GetLocations(const std::string& name) const;
    const assets::MapNavMeshSet* GetNavMeshSet() const { return map_ ? &map_->GetNavMeshSet() : nullptr; }
    const std::map<net::EntNum, std::unique_ptr<Entity>>& GetEntities() const { return ents_; }
    const int64_t& GetTime() const { return time_ms_; }
    float GetDayTime() const { return daytime_; }
    void SetDayTime(float daytime) { daytime_ = glm::mod(daytime, 24.0f); }

    bool TraceBullet(const glm::dvec3& start, const glm::dvec3& end, HumanCharacter* shooter, glm::dvec3& out_hit_pos,
                     collision::ObjectCallback** out_hit_obj_cb = nullptr);
    void FireBullet(const BulletInfo& bullet);

    void MakeExplosion(const ExplosionInfo& explo);

    void Beam(const glm::dvec3& start, const glm::dvec3& end, uint32_t color, float time);
    void BeamBox(const glm::dvec3& min, const glm::dvec3& max, uint32_t color, float time);

    void Effect(const std::string& name, const glm::dvec3& pos, const glm::vec3& dir);

    void SendChat(const std::string& text);

    void CreateItemPickup(const glm::dvec3& position, std::shared_ptr<ItemInstance> item, int64_t despawn_time,
                          int64_t respawn_time, size_t ammo_count);

    void CreateCashPickup(const glm::dvec3& position, int64_t amount, int64_t despawn_time, int64_t respawn_time);

    void RequestChunkArea(const glm::dvec3& center, float radius);
    
    float GetTerrainHeight(const glm::dvec3& pos);
    glm::dvec3 GetTerrainPos(const glm::dvec3& pos);

    bool IsProcedural() const { return proc_.has_value(); }
    const mg::MapConfig& GetMapConfig() const { return proc_->map.cfg; }
    const mg::MapLayoutChunk* GetChunkLayout(const glm::ivec2 coord) const;

    void GetChunkParams(mg::ChunkParams& out_params);

    void PregenerateAllChunks();

    virtual ~World() = default;

protected:
    virtual void QueryChunkGenCenters(std::vector<glm::dvec3>& out_centers) {}

private:
    void InitProcComponent(const WorldInfo& world_info);

    void HandleContacts();

    void DestroyObject(net::ObjNum objnum, const MapObjectBreakInfo& info);

    void SendObjDestroyedMsg(net::ObjNum objnum);
    void SendObjRespawnedMsg(net::ObjNum objnum);

    const btCollisionObject* TraceBulletInternal(const glm::dvec3& start, const glm::dvec3& end,
                                                 game::HumanCharacter* shooter, glm::dvec3& out_hit_pos,
                                                 glm::vec3* out_hit_normal = nullptr,
                                                 collision::Material* out_hit_material = nullptr);

    glm::dvec3 GetGroundPosition(const glm::dvec3& pos);

    void UpdateChunks();

    void DrawRoadGraphBeams();

private:
    WorldType type_;

    // map type
    std::optional<MapInstance> map_;
    std::set<net::ObjNum> destroyed_objs_;

    // procedural type
    std::optional<ProceduralWorldComponent> proc_;

    // common
    std::map<std::string, std::vector<FarTransform>> locations_;
    
    // entities
    std::map<net::EntNum, std::unique_ptr<Entity>> ents_;
    net::EntNum last_entnum_ = 0;

    // time
    int64_t time_ms_ = 0;
    float daytime_ = 12.0f;

};

} // namespace game