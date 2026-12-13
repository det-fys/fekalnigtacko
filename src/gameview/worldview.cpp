#include "worldview.hpp"

#include <array>

#include "assets/asset_manager.hpp"

#include "simple_entity_view.hpp"
#include "characterview.hpp"
#include "vehicleview.hpp"
#include "markerview.hpp"
#include "client_session.hpp"
#include "draw_args.hpp"
#include "net/utils.hpp"
#include "gui/loading_screen.hpp"
#include "utils/cvars.hpp"
#include "mapgen/map_layout_sync.hpp"
#include "gui/misc.hpp"

CVAR_CL(uint8_t, wv_chunk_distance, CV_SAVE, 5, 0, 8);

game::view::WorldView::WorldView(ClientSession& session, net::InMessage& msg) : 
    session_(session), audiomaster_(session_.GetAudioMaster()), audioplayer_(audiomaster_), emitter_(&audioplayer_)
{
    if (!msg.Read(type_))
        throw EntityInitError();

    if (type_ == WORLD_TYPE_MAP)
    {
        net::MapName mapname;
        if (!msg.Read(mapname))
            throw EntityInitError();

        map_ = std::make_unique<MapInstanceView>(*this, std::string(mapname));
    }
    else if (type_ == WORLD_TYPE_PROCEDURAL)
    {
        if (!msg.Read(map_cfg_.seed) || !msg.Read(map_cfg_.chunks))
            throw EntityInitError();

        mg_res_ = assets::AssetManager::GetInstance().Get<mg::ResourceSet>("resources");
        chunk_manager_.emplace(mg_res_, map_cfg_, *this);
    }
    else
    {
        throw EntityInitError();
    }


    // init destroyed objs
    net::ObjCount objcount;
    if (!msg.Read(objcount))
        throw EntityInitError();

    for (net::ObjCount i = 0; i < objcount; ++i)
    {
        net::ObjNum objnum;
        if (!msg.Read(objnum))
            throw EntityInitError();

        SetObjDestroyed(objnum, true);
    }

    env_ = std::make_unique<WorldEnv>();
    env_->SetDayTime(12.0f);
}

bool game::view::WorldView::ProcessMsg(net::MessageType type, net::InMessage& msg)
{
    switch (type)
    {
    case net::MSG_ENV:
        return ProcessEnvMsg(msg);

    case net::MSG_ENTSPAWN:
        return ProcessEntSpawnMsg(msg);

    case net::MSG_ENTMSG:
        return ProcessEntMsgMsg(msg);
        
    case net::MSG_UPDATEENTS:
        return ProcessUpdateEntsMsg(msg);

    case net::MSG_ENTDESTROY:
        return ProcessEntDestroyMsg(msg);

    case net::MSG_OBJDESTROY:
        return ProcessObjDestroyOrRespawnMsg(msg, false);

    case net::MSG_OBJRESPAWN:
        return ProcessObjDestroyOrRespawnMsg(msg, true);

    case net::MSG_BEAM:
        return ProcessBeamMsg(msg);

    case net::MSG_FX:
        return ProcessFxMsg(msg);

    case net::MSG_CHUNKLAYOUT:
        return ProcessChunkLayoutMsg(msg);

    case net::MSG_CHUNKFORGET:
        return ProcessChunkForgetMsg(msg);

    default:
        return false;
    }
}

void game::view::WorldView::Update(const UpdateInfo& info)
{
    time_ = info.time;

    daytime_ = glm::mix(daytime0_, daytime1_, glm::clamp(GetTime() - env_msg_time_, 0.0f, 1.0f));

    if (map_)
    {
        if (!map_->IsLoaded())
        {
            map_->LoadNext();
        }
        else
        {
            map_->SetDayTime(daytime_);
            map_->Update();
        }
    }

    UpdateChunks();

    for (const auto& [entnum, ent] : ents_)
    {
        ent->TryUpdate(info);
    }

    UpdateEnv();
    UpdateBeams();
    audioplayer_.Update();
    emitter_.Update(info.delta_time);

    if (fade_in_ > 0.0f)
    {
        fade_in_ -= info.delta_time;
    }
}

void game::view::WorldView::Draw(const DrawArgs& args)
{
    if (fade_in_ > 0.0f)
    {
        constexpr float fade_duration = 0.5f;
        gui::DrawFade(args.gui, glm::clamp(fade_in_ / fade_duration, 0.0f, 1.0f));
    }

    if (map_ && !map_->IsLoaded())
    {
        gui::DrawLoadingScreen(args.gui, map_->GetLoadingPercent());
        return;
    }

    DrawEnv(args);

    if (map_)
        map_->Draw(args.ctx);

    if (chunk_manager_)
        chunk_manager_->Draw(args.ctx);

    const auto& frustum = args.ctx.frustum;

    for (const auto& [entnum, ent] : ents_)
    {
        if (!ent->IsVisible())
            continue;

        if (!frustum.IsSphereVisible(ent->GetBoundingSphere()))
            continue;    
        
        ent->Draw(args);
    }

    DrawBeams(args);
    emitter_.Draw(args);
}

gfx::Environment game::view::WorldView::GetEnv() const
{
    if (env_)
    {
        return env_->GetEnv();
    }

    gfx::Environment env{};
    env.clear_color = glm::vec3(0.1f, 0.15f, 0.3f);
    env.ambient_light = glm::vec3(0.4f, 0.4f, 0.4f);
    env.sun_color = glm::vec3(0.5f, 0.8f, 1.0f) * 0.4f;
    env.sun_direction = glm::normalize(glm::vec3(1.0f, 1.0f, -1.0f));
    return env;
}

float game::view::WorldView::GetMapChunkSize() const
{
    return map_ ? map_->GetChunkSize() : 1.0f;
}

game::view::EntityView* game::view::WorldView::GetEntity(net::EntNum entnum)
{
    auto it = ents_.find(entnum);
    if (it != ents_.end())
        return it->second.get();

    return nullptr;
}

bool game::view::WorldView::IsLoaded() const
{
    return !map_ || map_->IsLoaded();
}

void game::view::WorldView::GetChunkParams(mg::ChunkParams& out_params)
{
    auto it = chunk_layouts_.find(out_params.coord);

    if (it != chunk_layouts_.end())
    {
        out_params.layout = it->second;
        return;
    }
}

void game::view::WorldView::UpdateEnv()
{
    if (!env_)
        return;

    env_->SetDayTime(daytime_);
}

void game::view::WorldView::DrawEnv(const DrawArgs& args) const
{
    if (env_)
    {
        env_->Draw(args.ctx);
    }
}

bool game::view::WorldView::ProcessEnvMsg(net::InMessage& msg)
{
    float new_daytime;

    if (!msg.Read<net::DayTimeQ>(new_daytime))
        return false;

    if (!env_)
        return true;

    env_msg_time_ = GetTime();
    daytime0_ = env_->GetDayTime();
    daytime1_ = new_daytime;

    if (daytime1_ < daytime0_)
        daytime0_ -= 24.0f;

    // limit to avoid weird transition
    constexpr float max_interp_time = 0.5f;
    if (daytime1_ - daytime0_ > max_interp_time)
    {
        daytime0_ = daytime1_;
    }

    return true;
}

bool game::view::WorldView::ProcessEntSpawnMsg(net::InMessage& msg)
{
    net::EntNum entnum;
    net::EntType type;

    if (!msg.Read(entnum) || !msg.Read(type))
        return false;

    auto& entslot = ents_[entnum];
    if (entslot)
        entslot.reset();

    try
    {
        switch (type)
        {
        case net::ET_SIMPLE:
            entslot = std::make_unique<SimpleEntityView>(*this, msg);
            break;

        case net::ET_CHARACTER:
            entslot = std::make_unique<CharacterView>(*this, msg);
            break;
    
        case net::ET_VEHICLE:
            entslot = std::make_unique<VehicleView>(*this, msg);
            break;

        case net::ET_MARKER:
            entslot = std::make_unique<MarkerView>(*this, msg);
            break;

        default:
            ents_.erase(entnum);
            return false; // unknown type
        }

        entslot->SetEntNum(entnum);
        return true;

    } catch (const EntityInitError& e) // failed
    {
        ents_.erase(entnum);
        return false;
    }
}

bool game::view::WorldView::ProcessEntMsgMsg(net::InMessage& msg)
{
    net::EntNum entnum;
    net::EntMsgType type;

    if (!msg.Read(entnum) || !msg.Read(type))
        return false;

    auto ent_it = ents_.find(entnum);

    if (ent_it == ents_.end())
        return false;

    return ent_it->second->ProcessMsg(type, msg);
}

bool game::view::WorldView::ProcessUpdateEntsMsg(net::InMessage& msg)
{
    net::EntCount count;
    if (!msg.Read(count))
        return false;

    if (count > ents_.size())
        return false; // wanna update more than we have

    net::EntNum current = 0;
    auto it = ents_.begin();

    for (net::EntNum i = 0; i < count; ++i)
    {
        int64_t diff;
        if (!msg.ReadVarInt(diff))
            return false;
        
        current += static_cast<net::EntNum>(diff);

        while (it->first < current)
        {
            it->second->ProcessUpdateMsg(nullptr); // blank update
            ++it;
            if (it == ents_.end())
                return false;
        }

        if (it->first != current)
        {
            return false; // exact num wasnt found and it overrun 
        }

        if (!it->second->ProcessUpdateMsg(&msg))
            return false;
    }

    // process remaining
    for (; it != ents_.end(); ++it)
    {
        it->second->ProcessUpdateMsg(nullptr);
    }

    return true;
}

bool game::view::WorldView::ProcessEntDestroyMsg(net::InMessage& msg)
{
    net::EntNum entnum;
    if (!msg.Read(entnum))
        return false;

    ents_.erase(entnum);
    return true;
}

bool game::view::WorldView::ProcessObjDestroyOrRespawnMsg(net::InMessage& msg, bool enable)
{
    net::ObjNum objnum;
    if (!msg.Read(objnum))
        return false;

    SetObjDestroyed(objnum, !enable);

    return true;
}

bool game::view::WorldView::ProcessBeamMsg(net::InMessage& msg)
{
    BeamView beam;
    if (!net::ReadFarPosition(msg, beam.start) || !net::ReadFarPosition(msg, beam.end) ||
        !net::ReadRGB(msg, beam.color) || !msg.Read<net::BeamTimeQ>(beam.expiration))
        return false;
    
    beam.expiration += GetTime();
    beam.width = 0.02f;
    
    beams_.emplace_back(beam);

    return true;
}

bool game::view::WorldView::ProcessFxMsg(net::InMessage& msg)
{
    net::ModelName name;
    glm::dvec3 pos;
    glm::vec3 dir;

    if (!msg.Read(name) || !net::ReadFarPosition(msg, pos) || !msg.Read<net::DirQ>(dir.x) ||
        !msg.Read<net::DirQ>(dir.y) || !msg.Read<net::DirQ>(dir.z))
        return false;

    if (glm::length2(dir) < 0.3f)
        return true;// weird

    emitter_.Emit(assets::AssetManager::GetInstance().Get<assets::Effect>(std::string(name)), pos,
                  glm::normalize(dir));
    return true;

}

static inline bool ReadChunkCoord(net::InMessage& msg, glm::ivec2& coord)
{
    int64_t x, y;
    if (!msg.ReadVarInt(x) || !msg.ReadVarInt(y))
        return false;

    coord.x = static_cast<int>(x);
    coord.y = static_cast<int>(y);
    return true;
}

bool game::view::WorldView::ProcessChunkLayoutMsg(net::InMessage& msg)
{
    if (!chunk_manager_)
        return false; // not procedural world

    glm::ivec2 coord;
    if (!ReadChunkCoord(msg, coord))
        return false;

    mg::MapLayoutChunk chunk_layout;
    if (!mg::ReadMapLayoutChunk(msg, chunk_layout, *mg_res_))
        return false;

    chunk_layouts_[coord] = std::move(chunk_layout);
    chunk_manager_->InvalidateChunk(coord);
    return true;
}

bool game::view::WorldView::ProcessChunkForgetMsg(net::InMessage& msg)
{
    if (!chunk_manager_)
        return false; // not procedural world

    glm::ivec2 coord;
    if (!ReadChunkCoord(msg, coord))
        return false;
    
    chunk_layouts_.erase(coord);
    return true;
}

void game::view::WorldView::UpdateBeams()
{
    beams_.erase(std::remove_if(beams_.begin(), beams_.end(),
                                [this](const BeamView& beam) { return beam.expiration <= GetTime(); }),
                 beams_.end());
}

void game::view::WorldView::DrawBeams(const DrawArgs& args) const
{
    auto& dlist = args.ctx.dlist;

    for (const auto& beam : beams_)
    {
        dlist.AddBeam(beam.start, beam.end, beam.color | 0xFF000000, beam.width);
    }
}

void game::view::WorldView::UpdateChunks()
{
    if (!chunk_manager_)
        return;

    const auto& cam_pos = session_.GetCameraParams().eye;

    constexpr static std::array<double, 1> lod_distances0 = {0.0};
    constexpr static std::array<double, 3> lod_distances1 = {0.0, 0.0, 500.0};
    constexpr static std::array<double, 3> lod_distances2 = {0.0, 200.0, 500.0};
    constexpr static std::array<double, 3> lod_distances3 = {0.0, 400.0, 800.0};
    constexpr static std::array<double, 3> lod_distances4 = {250.0, 500.0, 1000.0};
    constexpr static std::array<double, 4> lod_distances5 = {250.0, 500.0, 750.0, 1500.0};
    constexpr static std::array<double, 4> lod_distances6 = {250.0, 500.0, 1000.0, 2000.0};
    constexpr static std::array<double, 4> lod_distances7 = {250.0, 500.0, 1000.0, 3000.0};
    constexpr static std::array<double, 4> lod_distances8 = {250.0, 500.0, 1000.0, 5000.0};

    constexpr static std::array<std::span<const double>, 9> lod_distances_arr = {
        std::span<const double>(lod_distances0),
        std::span<const double>(lod_distances1),
        std::span<const double>(lod_distances2),
        std::span<const double>(lod_distances3),
        std::span<const double>(lod_distances4),
        std::span<const double>(lod_distances5),
        std::span<const double>(lod_distances6),
        std::span<const double>(lod_distances7),
        std::span<const double>(lod_distances8),
    };

    const auto& lod_distances = lod_distances_arr[wv_chunk_distance.Get()];

    chunk_manager_->BeginFrame(++chunk_time_);
    chunk_manager_->RequestArea(cam_pos, lod_distances);
    chunk_manager_->EndFrame();
}

void game::view::WorldView::SetObjDestroyed(net::ObjNum objnum, bool destroyed)
{
    if (map_)
        map_->EnableObj(objnum, !destroyed);
    else if (chunk_manager_)
        chunk_manager_->SetObjDestroyed(objnum, destroyed);
}

void game::view::WorldViewChunkManager::GetChunkParams(mg::ChunkParams& out_params)
{
    world_.GetChunkParams(out_params);
}
