#pragma once

#include <any>

#include "assets/map.hpp"
#include "draw_args.hpp"
#include "net/defs.hpp"
#include "net/inmessage.hpp"
#include "collision/dynamicsworld.hpp"
#include "entityview.hpp"
#include "mapinstanceview.hpp"
#include "worldenv.hpp"
#include "particle_emitter.hpp"
#include "game/world_info.hpp"
#include "chunk_manager_client.hpp"
#include "mapgen/resources.hpp"
#include "mapgen/map_layout_chunkizer.hpp"

namespace game::view
{

class ClientSession;

struct BeamView
{
    float expiration;
    glm::dvec3 start;
    glm::dvec3 end;
    float width;
    uint32_t color;
};

class WorldView;

class WorldViewChunkManager : public ClientChunkManager
{
public:
    WorldViewChunkManager(std::shared_ptr<const mg::ResourceSet> res, const mg::MapConfig& map_cfg, WorldView& world)
        : ClientChunkManager(std::move(res), map_cfg), world_(world)
    {
    }
    
protected:
    virtual void GetChunkParams(mg::ChunkParams& out_params) override;

private:
    WorldView& world_;
};

class WorldView : public collision::DynamicsWorld
{
public:
    WorldView(ClientSession& session, net::InMessage& msg);

    bool ProcessMsg(net::MessageType type, net::InMessage& msg);

    void Update(const UpdateInfo& info);
    void Draw(const DrawArgs& args);

    gfx::Environment GetEnv() const;
    float GetMapChunkSize() const;

    EntityView* GetEntity(net::EntNum entnum);

    float GetTime() const { return time_; }
    audio::Master& GetAudioMaster() const { return audiomaster_; }
    ParticleEmitter& GetEmitter() { return emitter_; }

    bool IsLoaded() const;

    void GetChunkParams(mg::ChunkParams& out_params);

    ClientSession& GetSession() const { return session_; }

private:
    void UpdateEnv();
    void DrawEnv(const DrawArgs& args) const;

    // msg handlers
    bool ProcessEnvMsg(net::InMessage& msg);
    bool ProcessEntSpawnMsg(net::InMessage& msg);
    bool ProcessEntMsgMsg(net::InMessage& msg);
    bool ProcessUpdateEntsMsg(net::InMessage& msg);
    bool ProcessEntDestroyMsg(net::InMessage& msg);
    bool ProcessObjDestroyOrRespawnMsg(net::InMessage& msg, bool enable);
    bool ProcessBeamMsg(net::InMessage& msg);
    bool ProcessFxMsg(net::InMessage& msg);
    bool ProcessChunkLayoutMsg(net::InMessage& msg);
    bool ProcessChunkForgetMsg(net::InMessage& msg);

    void UpdateBeams();
    void DrawBeams(const DrawArgs& args) const;

    void UpdateChunks();

    void SetObjDestroyed(net::ObjNum objnum, bool destroyed);

private:
    ClientSession& session_;
    
    WorldType type_;

    // map type
    std::unique_ptr<MapInstanceView> map_;

    // procedural type
    std::shared_ptr<const mg::ResourceSet> mg_res_;
    mg::MapConfig map_cfg_;
    std::optional<WorldViewChunkManager> chunk_manager_;
    std::unordered_map<glm::ivec2, mg::MapLayoutChunk> chunk_layouts_;
    int64_t chunk_time_ = 0;

    std::map<net::EntNum, std::unique_ptr<EntityView>> ents_;
    std::unique_ptr<WorldEnv> env_;

    float time_ = 0.0f;
    float fade_in_ = 1.0f;
    
    float daytime0_ = 0.0f;
    float daytime1_ = 0.0f;
    float daytime_ = 0.0f;
    float env_msg_time_ = 0.0f;

    audio::Master& audiomaster_;
    audio::Player audioplayer_; // for non-entity sounds

    std::vector<BeamView> beams_;

    ParticleEmitter emitter_;

};

} // namespace game::view